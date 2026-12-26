// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

/*
 * L420X Display Buffer Bridge -- a single bounded component.
 *
 * Unifies allocator, PrivHandle, FD, Fence and HDI routing for OH display
 * buffers on the stock UOS 5.10.97 kernel (no dma_heap, no HDF, no HVGR).
 *
 * Strategy: wrap the stock vendor display-buffer VDI with an explicit
 * BridgeVdiObject struct and an explicit 32-slot vtable matching the
 * OpenHarmony IDisplayBufferVdi Itanium C++ ABI layout (V1_0 core slots 0..8,
 * optional V1_0/V1_1 metadata slots 9..13, 4 optional V1_2/ext slots 14..17,
 * plus safe -5 stubs for slots 18..31):
 *
 *   slot  0: ~IDisplayBufferVdi() complete-object dtor (D1)   [safe no-op]
 *   slot  1: ~IDisplayBufferVdi() deleting dtor (D0)          [safe no-op]
 *   slot  2: AllocMem(const AllocInfo&, BufferHandle*&) const [bridge/fwd non-32bpp]
 *   slot  3: FreeMem(const BufferHandle&) const               [bridge/fwd non-bridge]
 *   slot  4: Mmap(const BufferHandle&) const                  [bridge/fwd non-bridge]
 *   slot  5: Unmap(const BufferHandle&) const                 [bridge/fwd non-bridge]
 *   slot  6: FlushCache(const BufferHandle&) const            [verified fwd]
 *   slot  7: InvalidateCache(const BufferHandle&) const       [verified fwd]
 *   slot  8: IsSupportedAlloc(const vec&, vec&) const         [verified fwd]
 *   slot  9: RegisterBuffer(const BufferHandle&)              [bridge]
 *   slot 10: SetMetadata(const BH&, u32, const vec&)          [verified fwd]
 *   slot 11: GetMetadata(const BH&, u32, vec&)                [verified fwd]
 *   slot 12: ListMetadataKeys(const BH&, vec&)                [verified fwd]
 *   slot 13: EraseMetadataKey(const BH&, u32)                 [verified fwd]
 *
 * Optional extension slots (never read blindly from stock_vtable; forwarded
 * only when resolved via dlsym and matching stock_vtable[slot]):
 *   slot 14: GetImageLayout(const BH&, ImageLayout&) const    [verified opt fwd]
 *   slot 15: IsSupportAllocPassthrough(const AllocInfo&) const[verified opt fwd]
 *   slot 16: ReAllocMem(const AllocInfo&, const BH&, BH*&) const [bridge -5 / opt fwd]
 *   slot 17: CloneDmaBufferHandle(const BH&, BH*&) const      [bridge: -5]
 *   slots 18..31: reserved defensive slots                    [safe stub: -5]
 *
 * Every forwarding trampoline redirects `this` from BridgeVdiObject to
 * obj->stock_obj so the stock C++ methods never dereference our wrapper as
 * their own object instance. Before loading the stock library, open(O_NOFOLLOW)
 * + fstat() rejects non-regular, group/world-writable, and untrusted-owner
 * files, then dlopen() loads "/proc/self/fd/N" to eliminate stat-to-dlopen
 * TOCTOU races. Root processes strictly require st_uid == 0; non-root test
 * processes allow st_uid == 0 || st_uid == geteuid() unless
 * PAEONIA_BRIDGE_REQUIRE_ROOT_OWNER=1 is set. Every base slot symbol found via
 * dlsym must match stock_vtable[slot] (fail-closed); extension slots 14..16
 * must likewise match stock_vtable[slot] or stay unverified (returning -5).
 * Missing symbols in the core V1_0 set (slots 2..8) fail-closed unless opt-in
 * via PAEONIA_BRIDGE_ALLOW_UNVERIFIED_VTABLE=1. Optional slots 9..16 are never
 * dereferenced in stock_vtable unless dlsym confirms the symbol exists, so
 * shorter OH 4.0 vtables (9 slots: 0..8) never trigger out-of-bounds reads.
 * FreeMem/Mmap/Unmap dispatch via a mutex-protected pointer registry of
 * bridge-allocated handles (the emulated stock layout/magic is still written
 * for downstream compatibility, but ownership is never guessed from it), so
 * colliding or non-bridge handles created by stock AllocMem are never freed by
 * bridge free(). ReAllocMem returns -5 (DISPLAY_NOT_SUPPORT) for registered
 * bridge handles. Destructor slots (0 and 1) never call the stock destructor or
 * operator delete on BridgeVdiObject.
 *
 * Boundaries: no kernel change, no HVGR, no baseline change. Loaded only via
 * private mount namespace bind over the vendor VDI path.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "oh-buffer-handle.h"

#ifndef BRIDGE_STOCK_LIB_PATH
#define BRIDGE_STOCK_LIB_PATH "/data/libstock_display_buffer_vdi.z.so"
#endif

/* ---- minimal DRM UAPI (no external headers) ---- */
#define DRM_IOC_TYPE 'd'
#define IOC_NRBITS 8
#define IOC_TYPEBITS 8
#define IOC_SIZEBITS 14
#define IOC_NRSHIFT 0
#define IOC_TYPESHIFT (IOC_NRSHIFT + IOC_NRBITS)
#define IOC_SIZESHIFT (IOC_TYPESHIFT + IOC_TYPEBITS)
#define IOC_DIRSHIFT (IOC_SIZESHIFT + IOC_SIZEBITS)
#define IOC_NONE 0U
#define IOC_WRITE 1U
#define IOC_READ 2U
#define DRM_IOC(dir, type, nr, size) \
    (((dir) << IOC_DIRSHIFT) | ((type) << IOC_TYPESHIFT) | \
     ((nr) << IOC_NRSHIFT) | ((size) << IOC_SIZESHIFT))
#define DRM_IOWR(nr, s) DRM_IOC(IOC_READ | IOC_WRITE, DRM_IOC_TYPE, nr, sizeof(s))
#define DRM_IOW(nr, s) DRM_IOC(IOC_WRITE, DRM_IOC_TYPE, nr, sizeof(s))
#define DRM_IO(nr) DRM_IOC(IOC_NONE, DRM_IOC_TYPE, nr, 0)

struct drm_mode_create_dumb {
    uint32_t height, width, bpp, flags;
    uint32_t handle, pitch;
    uint64_t size;
};
struct drm_mode_destroy_dumb { uint32_t handle; };
struct drm_mode_map_dumb { uint32_t handle, pad; uint64_t offset; };
struct drm_prime_handle { uint32_t handle, flags; int32_t fd; };
struct drm_gem_close { uint32_t handle, pad; };

#define DRM_IOCTL_MODE_CREATE_DUMB DRM_IOWR(0xB2, struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB    DRM_IOWR(0xB3, struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_DESTROY_DUMB DRM_IOWR(0xB4, struct drm_mode_destroy_dumb)
#define DRM_IOCTL_PRIME_HANDLE_TO_FD DRM_IOWR(0x2D, struct drm_prime_handle)
#define DRM_IOCTL_GEM_CLOSE DRM_IOW(0x09, struct drm_gem_close)
#define DRM_IOCTL_SET_MASTER DRM_IO(0x1E)
#define DRM_CLOEXEC 0x80000U   /* O_CLOEXEC (02000000 octal) */
#define DRM_RDWR   0x2U        /* O_RDWR */

/* BufferHandle 56B prefix (OH HDI ABI). */
typedef struct {
    int32_t fd;
    int32_t width;
    int32_t stride;
    int32_t height;
    int32_t size;
    int32_t format;
    uint64_t usage;
    void *virAddr;
    uint64_t phyAddr;
    uint32_t reserveFds;
    uint32_t reserveInts;
    int32_t reserve[];
} BridgeBufferHandle;

/* AllocInfo: width@0, height@4, usage@8 (u64), format@16. */
typedef struct {
    int32_t width, height;
    uint64_t usage;
    int32_t format;
} BridgeAllocInfo;

#define BRIDGE_PRIV_INTS 66          /* 56 + 4*66 = 320B PrivHandle */
#define BRIDGE_PRIV_MAGIC 0x03141592U
#define BRIDGE_MAGIC_SLOT 19         /* reserve[19] @ +132 */
#define BRIDGE_MAX_RESERVE_FDS 16U

#define BRIDGE_ERR_PARAM (-3)
#define BRIDGE_NOT_SUPPORT (-5)      /* DISPLAY_NOT_SUPPORT */

/* OpenHarmony IDisplayBufferVdi vtable slot indices (Itanium C++ ABI). */
enum {
    VSLOT_DTOR_COMPLETE = 0,
    VSLOT_DTOR_DELETING = 1,
    VSLOT_ALLOC_MEM = 2,
    VSLOT_FREE_MEM = 3,
    VSLOT_MMAP = 4,
    VSLOT_UNMAP = 5,
    VSLOT_FLUSH_CACHE = 6,
    VSLOT_INVALIDATE_CACHE = 7,
    VSLOT_IS_SUPPORTED_ALLOC = 8,
    VSLOT_REGISTER_BUFFER = 9,
    VSLOT_SET_METADATA = 10,
    VSLOT_GET_METADATA = 11,
    VSLOT_LIST_METADATA_KEYS = 12,
    VSLOT_ERASE_METADATA_KEY = 13,
    VSLOT_GET_IMAGE_LAYOUT = 14,
    VSLOT_IS_SUPPORT_ALLOC_PASSTHROUGH = 15,
    VSLOT_REALLOC_MEM = 16,
    VSLOT_CLONE_DMA_BUFFER_HANDLE = 17,
};

#define BRIDGE_VTABLE_PREFIX_SLOTS 2U  /* Itanium ABI: [-2] offset-to-top, [-1] typeinfo */
#define BRIDGE_VTABLE_MIN_SLOTS    9U  /* OH 4.0 IDisplayBufferVdi V1_0 core slots (0..8) */
#define BRIDGE_VTABLE_KNOWN_SLOTS  18U /* Base/metadata (0..13) + 4 optional ext slots */
#define BRIDGE_VTABLE_SLOTS        32U /* Defensive vtable size; 18..31 use safe -5 stub */

typedef struct {
    void **vptr;
    void *stock_obj;
    void **stock_vtable;
    void *stock_slots[BRIDGE_VTABLE_SLOTS];
    uint8_t stock_slot_verified[BRIDGE_VTABLE_SLOTS];
    size_t base_slot_count; /* Highest verified base slot index + 1 */
} BridgeVdiObject;

typedef struct {
    size_t slot;
    const char *label;
    int required; /* 1: V1_0 core (slots 2..8); 0: optional metadata (9..13) */
    int forward;  /* 1: record verified pointer in stock_slots[slot] */
    const char *syms[4];
} BridgeSlotSpec;

typedef void (*DestroyVdiFunc)(void *);

static pthread_mutex_t g_bridge_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_drm_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_handle_mutex = PTHREAD_MUTEX_INITIALIZER;
static const BridgeBufferHandle **g_bridge_handles;
static size_t g_bridge_handle_count;
static size_t g_bridge_handle_cap;
static void *g_stock_lib;
static DestroyVdiFunc g_stock_destroy;
static void *g_stock_obj;
static void **g_stock_vtable;
static void **g_bridge_vtable_alloc;
static void **g_bridge_vtable;
static BridgeVdiObject *g_bridge_obj;
static int g_drm_fd = -1;
static int g_ready;

static void bridge_log(const char *msg, int a, int b)
{
    fprintf(stderr, "L420X_BRIDGE %s a=%d b=%d errno=%d\n", msg, a, b, errno);
}

static int xioctl(int fd, unsigned long request, void *arg)
{
    int rc;
    do {
        rc = ioctl(fd, request, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static int bridge_is_supported_32bpp_format(int32_t format)
{
    switch (format) {
    case OH_PIXEL_FMT_RGBX_8888: /* 11 */
    case OH_PIXEL_FMT_RGBA_8888: /* 12 */
    case OH_PIXEL_FMT_BGRX_8888: /* 19 */
    case OH_PIXEL_FMT_BGRA_8888: /* 20 */
        return 1;
    default:
        return 0;
    }
}

static int bridge_handle_register(const BridgeBufferHandle *h)
{
    if (!h) return -1;
    pthread_mutex_lock(&g_handle_mutex);
    for (size_t i = 0; i < g_bridge_handle_count; i++) {
        if (g_bridge_handles[i] == h) {
            pthread_mutex_unlock(&g_handle_mutex);
            return 0;
        }
    }
    if (g_bridge_handle_count == g_bridge_handle_cap) {
        size_t new_cap = (g_bridge_handle_cap == 0U) ? 64U : g_bridge_handle_cap * 2U;
        if (new_cap < g_bridge_handle_cap ||
            new_cap > SIZE_MAX / sizeof(*g_bridge_handles)) {
            pthread_mutex_unlock(&g_handle_mutex);
            return -1;
        }
        const BridgeBufferHandle **grown = (const BridgeBufferHandle **)realloc(
            g_bridge_handles, new_cap * sizeof(*g_bridge_handles));
        if (!grown) {
            pthread_mutex_unlock(&g_handle_mutex);
            return -1;
        }
        g_bridge_handles = grown;
        g_bridge_handle_cap = new_cap;
    }
    g_bridge_handles[g_bridge_handle_count++] = h;
    pthread_mutex_unlock(&g_handle_mutex);
    return 0;
}

static int is_bridge_handle(const BridgeBufferHandle *h)
{
    if (!h) return 0;
    int found = 0;
    pthread_mutex_lock(&g_handle_mutex);
    for (size_t i = 0; i < g_bridge_handle_count; i++) {
        if (g_bridge_handles[i] == h) {
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_handle_mutex);
    return found;
}

static int bridge_handle_unregister(const BridgeBufferHandle *h)
{
    if (!h) return 0;
    int found = 0;
    pthread_mutex_lock(&g_handle_mutex);
    for (size_t i = 0; i < g_bridge_handle_count; i++) {
        if (g_bridge_handles[i] == h) {
            g_bridge_handles[i] = g_bridge_handles[--g_bridge_handle_count];
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_handle_mutex);
    return found;
}

static void *verified_stock_slot(BridgeVdiObject *obj, size_t slot);

static int bridge_drm_fd(void)
{
    int fd;
    pthread_mutex_lock(&g_drm_mutex);
    if (g_drm_fd < 0) {
        g_drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if (g_drm_fd >= 0) {
            /* M5-proven sequence requires DRM master for PRIME export here. */
            (void)xioctl(g_drm_fd, DRM_IOCTL_SET_MASTER, NULL);
        }
    }
    fd = g_drm_fd;
    pthread_mutex_unlock(&g_drm_mutex);
    return fd;
}

/* ---- destructor slots (never pass BridgeVdiObject to stock C++ dtor) ---- */
static void bridge_dtor_complete(void *self)
{
    (void)self;
    /* Keep wrapper and stock objects alive for process lifetime. */
}

static void bridge_dtor_deleting(void *self)
{
    (void)self;
    /* Never invoke stock deleting dtor or operator delete on BridgeVdiObject. */
}

/* ---- overridden VDI slots ---- */
static int32_t bridge_AllocMem(void *self, const BridgeAllocInfo *info,
                               BridgeBufferHandle **out)
{
    if (!info || !out || info->width <= 0 || info->height <= 0) {
        bridge_log("ALLOC_PARAM", info ? info->width : -1, info ? info->height : -1);
        return BRIDGE_ERR_PARAM;
    }
    if (!bridge_is_supported_32bpp_format(info->format)) {
        BridgeVdiObject *obj = (BridgeVdiObject *)self;
        if (obj && obj->stock_obj &&
            obj->stock_slot_verified[VSLOT_ALLOC_MEM] &&
            obj->stock_slots[VSLOT_ALLOC_MEM]) {
            typedef int32_t (*alloc_fn_t)(void *, const BridgeAllocInfo *,
                                          BridgeBufferHandle **);
            alloc_fn_t fn = (alloc_fn_t)obj->stock_slots[VSLOT_ALLOC_MEM];
            return fn(obj->stock_obj, info, out);
        }
        bridge_log("ALLOC_UNSUP_FMT", info->format, 0);
        return BRIDGE_NOT_SUPPORT;
    }
    int fd = bridge_drm_fd();
    if (fd < 0) { bridge_log("ALLOC_OPEN", 0, 0); return -1; }
    struct drm_mode_create_dumb dumb;
    memset(&dumb, 0, sizeof(dumb));
    dumb.width = (uint32_t)info->width;
    dumb.height = (uint32_t)info->height;
    dumb.bpp = 32;
    if (xioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb) < 0) {
        bridge_log("ALLOC_DUMB", (int)info->width, (int)info->height);
        return -1;
    }
    if (dumb.pitch > INT32_MAX || dumb.size > INT32_MAX || dumb.size == 0) {
        bridge_log("ALLOC_OVERFLOW", (int)info->width, (int)info->height);
        struct drm_mode_destroy_dumb del = { .handle = (uint32_t)dumb.handle };
        (void)xioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &del);
        return -1;
    }
    /* Linux DRM dumb buffers are zero-initialized by the kernel on allocation,
     * so callers receive clean memory without wiping data in bridge_Mmap(). */

    /* M5-proven order: MAP_DUMB before PRIME on this vendor driver. */
    struct drm_mode_map_dumb map;
    memset(&map, 0, sizeof(map));
    map.handle = dumb.handle;
    if (xioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
        bridge_log("ALLOC_MAP_DUMB", (int)dumb.handle, 0);
    }
    struct drm_prime_handle prime;
    memset(&prime, 0, sizeof(prime));
    prime.handle = (uint32_t)dumb.handle;
    prime.flags = DRM_CLOEXEC | DRM_RDWR;
    prime.fd = -1;
    if (xioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime) < 0) {
        bridge_log("ALLOC_PRIME", (int)dumb.handle, 0);
        struct drm_mode_destroy_dumb del = { .handle = (uint32_t)dumb.handle };
        (void)xioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &del);
        return -1;
    }
    size_t bytes = sizeof(BridgeBufferHandle) + 4U * BRIDGE_PRIV_INTS;
    BridgeBufferHandle *h = (BridgeBufferHandle *)calloc(1, bytes);
    if (!h) {
        close(prime.fd);
        struct drm_mode_destroy_dumb del = { .handle = (uint32_t)dumb.handle };
        (void)xioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &del);
        bridge_log("ALLOC_MALLOC", 0, 0);
        return -1;
    }
    h->fd = prime.fd;
    h->width = (int32_t)info->width;
    h->height = (int32_t)info->height;
    h->stride = (int32_t)dumb.pitch;
    h->size = (int32_t)dumb.size;
    h->format = info->format;
    h->usage = info->usage;
    h->virAddr = NULL;
    h->phyAddr = 0;
    h->reserveFds = 0;
    h->reserveInts = BRIDGE_PRIV_INTS;
    for (int i = 0; i < BRIDGE_PRIV_INTS; i++) h->reserve[i] = -1;
    h->reserve[BRIDGE_MAGIC_SLOT] = (int32_t)BRIDGE_PRIV_MAGIC;
    if (bridge_handle_register(h) != 0) {
        close(prime.fd);
        struct drm_mode_destroy_dumb del = { .handle = (uint32_t)dumb.handle };
        (void)xioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &del);
        free(h);
        bridge_log("ALLOC_REGISTER", 0, 0);
        return -1;
    }
    struct drm_gem_close close_req = { .handle = (uint32_t)dumb.handle, .pad = 0 };
    (void)xioctl(fd, DRM_IOCTL_GEM_CLOSE, &close_req);
    *out = h;
    fprintf(stderr, "L420X_BRIDGE ALLOC fd=%d %dx%d stride=%d size=%d fmt=%d usage=%llx\n",
            h->fd, h->width, h->height, h->stride, h->size, h->format,
            (unsigned long long)h->usage);
    return 0;
}

static void *bridge_Mmap(void *self, const BridgeBufferHandle *h)
{
    if (!h) return NULL;
    if (!is_bridge_handle(h)) {
        BridgeVdiObject *obj = (BridgeVdiObject *)self;
        if (obj && obj->stock_obj) {
            typedef void *(*fn_t)(void *, const BridgeBufferHandle *);
            fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_MMAP);
            if (fn) return fn(obj->stock_obj, h);
        }
        return NULL;
    }
    if (h->fd < 0 || h->size <= 0) return NULL;
    if (h->virAddr != NULL) return h->virAddr;
    void *p = mmap(NULL, (size_t)h->size, PROT_READ | PROT_WRITE,
                   MAP_SHARED, h->fd, 0);
    if (p == MAP_FAILED) {
        bridge_log("MMAP_FAIL", h->fd, h->size);
        return NULL;
    }
    /* Write back virAddr; consumers rely on it. Do not memset here so
     * existing rendered pixels are preserved across Mmap() calls. */
    ((BridgeBufferHandle *)h)->virAddr = p;
    fprintf(stderr, "L420X_BRIDGE MMAP fd=%d size=%d vir=%p\n",
            h->fd, h->size, p);
    return p;
}

static int32_t bridge_Unmap(void *self, const BridgeBufferHandle *h)
{
    if (!h) return BRIDGE_ERR_PARAM;
    if (!is_bridge_handle(h)) {
        BridgeVdiObject *obj = (BridgeVdiObject *)self;
        if (obj && obj->stock_obj) {
            typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *);
            fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_UNMAP);
            if (fn) return fn(obj->stock_obj, h);
        }
        return BRIDGE_NOT_SUPPORT;
    }
    if (!h->virAddr || h->size <= 0) return BRIDGE_ERR_PARAM;
    munmap(h->virAddr, (size_t)h->size);
    ((BridgeBufferHandle *)h)->virAddr = NULL;
    return 0;
}

static void bridge_FreeMem(void *self, const BridgeBufferHandle *h)
{
    if (!h) return;
    if (!bridge_handle_unregister(h)) {
        BridgeVdiObject *obj = (BridgeVdiObject *)self;
        if (obj && obj->stock_obj) {
            typedef void (*fn_t)(void *, const BridgeBufferHandle *);
            fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_FREE_MEM);
            if (fn) fn(obj->stock_obj, h);
        }
        return;
    }
    BridgeBufferHandle *mh = (BridgeBufferHandle *)h;
    if (mh->virAddr && mh->size > 0) {
        munmap(mh->virAddr, (size_t)mh->size);
        mh->virAddr = NULL;
    }
    if (mh->fd >= 0) {
        close(mh->fd);
        mh->fd = -1;
    }
    if (mh->reserveFds > 0 && mh->reserveFds <= BRIDGE_MAX_RESERVE_FDS) {
        for (uint32_t i = 0; i < mh->reserveFds; i++) {
            if (mh->reserve[i] >= 0) {
                close(mh->reserve[i]);
                mh->reserve[i] = -1;
            }
        }
    } else if (mh->reserveFds > BRIDGE_MAX_RESERVE_FDS) {
        bridge_log("FREE_BAD_RESERVE_FDS", (int)mh->reserveFds, 0);
    }
    free(mh);
}

static int32_t bridge_RegisterBuffer(void *self, const BridgeBufferHandle *h)
{
    (void)self;
    return h ? 0 : BRIDGE_ERR_PARAM;
}

static int32_t bridge_CloneDma(void *self, const BridgeBufferHandle *src,
                               BridgeBufferHandle **dst)
{
    (void)self; (void)src; (void)dst;
    return BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_unsupported_stub(void)
{
    return BRIDGE_NOT_SUPPORT;
}

/* ---- explicit forwarding trampolines (redirect `this` to stock_obj) ---- */
static void *verified_stock_slot(BridgeVdiObject *obj, size_t slot)
{
    if (slot >= BRIDGE_VTABLE_SLOTS || !obj->stock_slot_verified[slot]) {
        return NULL;
    }
    return obj->stock_slots[slot];
}

static int32_t bridge_FlushCache(void *self, const BridgeBufferHandle *h)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_FLUSH_CACHE);
    return fn ? fn(obj->stock_obj, h) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_InvalidateCache(void *self, const BridgeBufferHandle *h)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_INVALIDATE_CACHE);
    return fn ? fn(obj->stock_obj, h) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_IsSupportedAlloc(void *self, const void *infos,
                                       void *supporteds)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const void *, void *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_IS_SUPPORTED_ALLOC);
    return fn ? fn(obj->stock_obj, infos, supporteds) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_SetMetadata(void *self, const BridgeBufferHandle *h,
                                  uint32_t key, const void *value)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, uint32_t, const void *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_SET_METADATA);
    return fn ? fn(obj->stock_obj, h, key, value) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_GetMetadata(void *self, const BridgeBufferHandle *h,
                                  uint32_t key, void *value)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, uint32_t, void *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_GET_METADATA);
    return fn ? fn(obj->stock_obj, h, key, value) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_ListMetadataKeys(void *self, const BridgeBufferHandle *h,
                                       void *keys)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, void *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_LIST_METADATA_KEYS);
    return fn ? fn(obj->stock_obj, h, keys) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_EraseMetadataKey(void *self, const BridgeBufferHandle *h,
                                       uint32_t key)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, uint32_t);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_ERASE_METADATA_KEY);
    return fn ? fn(obj->stock_obj, h, key) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_GetImageLayout(void *self, const BridgeBufferHandle *h,
                                     void *layout)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, void *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_GET_IMAGE_LAYOUT);
    return fn ? fn(obj->stock_obj, h, layout) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_IsSupportAllocPassthrough(void *self,
                                                const BridgeAllocInfo *info)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeAllocInfo *);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_IS_SUPPORT_ALLOC_PASSTHROUGH);
    return fn ? fn(obj->stock_obj, info) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_ReAllocMem(void *self, const BridgeAllocInfo *info,
                                 const BridgeBufferHandle *in_handle,
                                 BridgeBufferHandle **out_handle)
{
    if (is_bridge_handle(in_handle)) {
        return BRIDGE_NOT_SUPPORT;
    }
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeAllocInfo *,
                            const BridgeBufferHandle *, BridgeBufferHandle **);
    fn_t fn = (fn_t)verified_stock_slot(obj, VSLOT_REALLOC_MEM);
    return fn ? fn(obj->stock_obj, info, in_handle, out_handle) : BRIDGE_NOT_SUPPORT;
}

static void *dlsym_any(void *lib, const char *const *syms, const char **matched)
{
    for (size_t i = 0; syms[i] != NULL; i++) {
        void *sym = dlsym(lib, syms[i]);
        if (sym != NULL) {
            if (matched) *matched = syms[i];
            return sym;
        }
    }
    return NULL;
}

static const BridgeSlotSpec g_base_slot_specs[] = {
    {
        VSLOT_ALLOC_MEM, "AllocMem", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl8AllocMemERKN4OHOS3HDI7Display6Buffer4V1_09AllocInfoERP12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_FREE_MEM, "FreeMem", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl7FreeMemERK12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_MMAP, "Mmap", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl4MmapERK12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_UNMAP, "Unmap", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl5UnmapERK12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_FLUSH_CACHE, "FlushCache", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl10FlushCacheERK12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_INVALIDATE_CACHE, "InvalidateCache", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl15InvalidateCacheERK12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_IS_SUPPORTED_ALLOC, "IsSupportedAlloc", 1, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl16IsSupportedAllocERKSt6vectorIN4OHOS3HDI7Display6Buffer4V1_015VerifyAllocInfoESaIS7_EERS1_IbSaIbEE",
            "_ZNK7gralloc20DisplayBufferVdiImpl16IsSupportedAllocERKNSt3__h6vectorIN4OHOS3HDI7Display6Buffer4V1_015VerifyAllocInfoENS1_9allocatorIS8_EEEERNS2_IbNS9_IbEEEE",
            "_ZNK7gralloc20DisplayBufferVdiImpl16IsSupportedAllocERKNSt3__16vectorIN4OHOS3HDI7Display6Buffer4V1_015VerifyAllocInfoENS1_9allocatorIS8_EEEERNS2_IbNS9_IbEEEE",
            NULL,
        },
    },
    {
        VSLOT_REGISTER_BUFFER, "RegisterBuffer", 0, 0,
        {
            "_ZN7gralloc20DisplayBufferVdiImpl14RegisterBufferERK12BufferHandle",
            NULL,
        },
    },
    {
        VSLOT_SET_METADATA, "SetMetadata", 0, 1,
        {
            "_ZN7gralloc20DisplayBufferVdiImpl11SetMetadataERK12BufferHandlejRKSt6vectorIhSaIhEE",
            "_ZN7gralloc20DisplayBufferVdiImpl11SetMetadataERK12BufferHandlejRKNSt3__h6vectorIhNS4_9allocatorIhEEEE",
            "_ZN7gralloc20DisplayBufferVdiImpl11SetMetadataERK12BufferHandlejRKNSt3__16vectorIhNS4_9allocatorIhEEEE",
            NULL,
        },
    },
    {
        VSLOT_GET_METADATA, "GetMetadata", 0, 1,
        {
            "_ZN7gralloc20DisplayBufferVdiImpl11GetMetadataERK12BufferHandlejRSt6vectorIhSaIhEE",
            "_ZN7gralloc20DisplayBufferVdiImpl11GetMetadataERK12BufferHandlejRNSt3__h6vectorIhNS4_9allocatorIhEEEE",
            "_ZN7gralloc20DisplayBufferVdiImpl11GetMetadataERK12BufferHandlejRNSt3__16vectorIhNS4_9allocatorIhEEEE",
            NULL,
        },
    },
    {
        VSLOT_LIST_METADATA_KEYS, "ListMetadataKeys", 0, 1,
        {
            "_ZN7gralloc20DisplayBufferVdiImpl16ListMetadataKeysERK12BufferHandleRSt6vectorIjSaIjEE",
            "_ZN7gralloc20DisplayBufferVdiImpl16ListMetadataKeysERK12BufferHandleRNSt3__h6vectorIjNS4_9allocatorIjEEEE",
            "_ZN7gralloc20DisplayBufferVdiImpl16ListMetadataKeysERK12BufferHandleRNSt3__16vectorIjNS4_9allocatorIjEEEE",
            NULL,
        },
    },
    {
        VSLOT_ERASE_METADATA_KEY, "EraseMetadataKey", 0, 1,
        {
            "_ZN7gralloc20DisplayBufferVdiImpl16EraseMetadataKeyERK12BufferHandlej",
            NULL,
        },
    },
};

static int verify_base_slots(void *stock_lib, void **stock_vtable,
                             BridgeVdiObject *bridge_obj, int allow_unverified)
{
    size_t count = sizeof(g_base_slot_specs) / sizeof(g_base_slot_specs[0]);
    for (size_t i = 0; i < count; i++) {
        const BridgeSlotSpec *spec = &g_base_slot_specs[i];
        const char *matched_sym = NULL;
        void *sym = dlsym_any(stock_lib, spec->syms, &matched_sym);
        if (sym != NULL) {
            /* Symbol exists: cross-check stock_vtable[slot] strictly fail-closed. */
            if (stock_vtable[spec->slot] != sym) {
                fprintf(stderr,
                        "L420X_BRIDGE SLOT_MISMATCH slot=%zu label=%s sym=%s\n",
                        spec->slot, spec->label, matched_sym);
                return -1;
            }
            if (spec->forward) {
                bridge_obj->stock_slots[spec->slot] = sym;
                bridge_obj->stock_slot_verified[spec->slot] = 1;
            }
            if (spec->slot + 1U > bridge_obj->base_slot_count) {
                bridge_obj->base_slot_count = spec->slot + 1U;
            }
        } else if (spec->required) {
            if (!allow_unverified) {
                fprintf(stderr,
                        "L420X_BRIDGE SLOT_UNVERIFIED slot=%zu label=%s\n",
                        spec->slot, spec->label);
                return -1;
            }
            if (spec->forward && spec->slot < BRIDGE_VTABLE_MIN_SLOTS) {
                /* Opt-in only trusts the OH 4.0 9-slot minimum layout (0..8). */
                bridge_obj->stock_slots[spec->slot] = stock_vtable[spec->slot];
                bridge_obj->stock_slot_verified[spec->slot] = 1;
                fprintf(stderr,
                        "L420X_BRIDGE UNVERIFIED_OPT_IN slot=%zu label=%s\n",
                        spec->slot, spec->label);
            }
            if (spec->slot + 1U > bridge_obj->base_slot_count) {
                bridge_obj->base_slot_count = spec->slot + 1U;
            }
        }
        /* Optional slots (9..13) with missing symbols are never read from stock_vtable. */
    }
    return 0;
}

static const BridgeSlotSpec g_ext_slot_specs[] = {
    {
        VSLOT_GET_IMAGE_LAYOUT, "GetImageLayout", 0, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl14GetImageLayoutERK12BufferHandleRN4OHOS3HDI7Display6Buffer4V1_211ImageLayoutE",
            NULL,
        },
    },
    {
        VSLOT_IS_SUPPORT_ALLOC_PASSTHROUGH, "IsSupportAllocPassthrough", 0, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl25IsSupportAllocPassthroughERKN4OHOS3HDI7Display6Buffer4V1_09AllocInfoE",
            NULL,
        },
    },
    {
        VSLOT_REALLOC_MEM, "ReAllocMem", 0, 1,
        {
            "_ZNK7gralloc20DisplayBufferVdiImpl10ReAllocMemERKN4OHOS3HDI7Display6Buffer4V1_09AllocInfoERK12BufferHandleRPS9_",
            NULL,
        },
    },
};

static void verify_ext_slots(void *stock_lib, void **stock_vtable,
                             BridgeVdiObject *bridge_obj)
{
    size_t count = sizeof(g_ext_slot_specs) / sizeof(g_ext_slot_specs[0]);
    for (size_t i = 0; i < count; i++) {
        const BridgeSlotSpec *spec = &g_ext_slot_specs[i];
        const char *matched_sym = NULL;
        void *ext_sym = dlsym_any(stock_lib, spec->syms, &matched_sym);
        if (ext_sym == NULL) {
            continue;
        }
        if (stock_vtable[spec->slot] != ext_sym) {
            fprintf(stderr,
                    "L420X_BRIDGE EXT_SLOT_MISMATCH slot=%zu label=%s sym=%s\n",
                    spec->slot, spec->label, matched_sym);
            continue;
        }
        bridge_obj->stock_slots[spec->slot] = ext_sym;
        bridge_obj->stock_slot_verified[spec->slot] = 1;
    }
}

static int bridge_init(void)
{
    pthread_mutex_lock(&g_bridge_mutex);
    if (g_ready) {
        pthread_mutex_unlock(&g_bridge_mutex);
        return 0;
    }

    int stock_fd = -1;
    void *stock_lib = NULL;
    DestroyVdiFunc stock_destroy = NULL;
    void *stock_obj = NULL;
    void **stock_vtable = NULL;
    void **bridge_vtable_alloc = NULL;
    void **bridge_vtable = NULL;
    BridgeVdiObject *bridge_obj = NULL;

    const char *allow_env = getenv("PAEONIA_BRIDGE_ALLOW_UNVERIFIED_VTABLE");
    int allow_unverified = (allow_env != NULL && strcmp(allow_env, "1") == 0);
    const char *req_root_env = getenv("PAEONIA_BRIDGE_REQUIRE_ROOT_OWNER");
    int require_root_owner = (geteuid() == 0) ||
        (req_root_env != NULL && strcmp(req_root_env, "1") == 0);

    stock_fd = open(BRIDGE_STOCK_LIB_PATH, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (stock_fd < 0) {
        bridge_log("OPEN_STOCK", 0, 0);
        goto fail;
    }
    struct stat st;
    if (fstat(stock_fd, &st) < 0) {
        bridge_log("FSTAT_STOCK", 0, 0);
        goto fail;
    }
    if (!S_ISREG(st.st_mode)) {
        bridge_log("STOCK_NOT_REG", (int)st.st_mode, 0);
        goto fail;
    }
    if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        bridge_log("STOCK_WRITABLE", (int)(st.st_mode & 07777), 0);
        goto fail;
    }
    if (require_root_owner ? (st.st_uid != 0)
                           : (st.st_uid != 0 && st.st_uid != geteuid())) {
        bridge_log("STOCK_BAD_OWNER", (int)st.st_uid, (int)geteuid());
        goto fail;
    }

    char fd_path[64];
    int path_len = snprintf(fd_path, sizeof(fd_path), "/proc/self/fd/%d", stock_fd);
    if (path_len < 0 || (size_t)path_len >= sizeof(fd_path)) {
        bridge_log("FD_PATH_FMT", stock_fd, path_len);
        goto fail;
    }
    stock_lib = dlopen(fd_path, RTLD_NOW | RTLD_LOCAL);
    close(stock_fd);
    stock_fd = -1;
    if (!stock_lib) {
        bridge_log("DLOPEN_STOCK", 0, 0);
        fprintf(stderr, "L420X_BRIDGE dlerror=%s\n", dlerror());
        goto fail;
    }
    void *(*stock_create)(void) =
        (void *(*)(void))dlsym(stock_lib, "CreateDisplayBufferVdi");
    if (!stock_create) {
        bridge_log("DLSYM_CREATE", 0, 0);
        goto fail;
    }
    stock_destroy = (DestroyVdiFunc)dlsym(stock_lib, "DestroyDisplayBufferVdi");
    stock_obj = stock_create();
    if (!stock_obj) {
        bridge_log("STOCK_CREATE", 0, 0);
        goto fail;
    }
    stock_vtable = *(void ***)stock_obj;
    if (!stock_vtable) {
        bridge_log("STOCK_VTABLE", 0, 0);
        goto fail;
    }

    bridge_vtable_alloc = (void **)calloc(
        BRIDGE_VTABLE_PREFIX_SLOTS + BRIDGE_VTABLE_SLOTS, sizeof(void *));
    if (!bridge_vtable_alloc) {
        bridge_log("VTABLE_MALLOC", 0, 0);
        goto fail;
    }
    /* Leave [-2] offset-to-top = 0 and [-1] typeinfo = NULL per Itanium C++ ABI. */
    bridge_vtable = bridge_vtable_alloc + BRIDGE_VTABLE_PREFIX_SLOTS;
    bridge_obj = (BridgeVdiObject *)calloc(1, sizeof(*bridge_obj));
    if (!bridge_obj) {
        bridge_log("OBJ_MALLOC", 0, 0);
        goto fail;
    }

    /* Cross-check all base/forwarding slots strictly via dlsym before reading. */
    if (verify_base_slots(stock_lib, stock_vtable, bridge_obj, allow_unverified) != 0) {
        goto fail;
    }

    /* Resolve optional extension slots strictly via dlsym + vtable match. */
    verify_ext_slots(stock_lib, stock_vtable, bridge_obj);

    bridge_vtable[VSLOT_DTOR_COMPLETE] = (void *)bridge_dtor_complete;
    bridge_vtable[VSLOT_DTOR_DELETING] = (void *)bridge_dtor_deleting;
    bridge_vtable[VSLOT_ALLOC_MEM] = (void *)bridge_AllocMem;
    bridge_vtable[VSLOT_FREE_MEM] = (void *)bridge_FreeMem;
    bridge_vtable[VSLOT_MMAP] = (void *)bridge_Mmap;
    bridge_vtable[VSLOT_UNMAP] = (void *)bridge_Unmap;
    bridge_vtable[VSLOT_FLUSH_CACHE] = (void *)bridge_FlushCache;
    bridge_vtable[VSLOT_INVALIDATE_CACHE] = (void *)bridge_InvalidateCache;
    bridge_vtable[VSLOT_IS_SUPPORTED_ALLOC] = (void *)bridge_IsSupportedAlloc;
    bridge_vtable[VSLOT_REGISTER_BUFFER] = (void *)bridge_RegisterBuffer;
    bridge_vtable[VSLOT_SET_METADATA] = (void *)bridge_SetMetadata;
    bridge_vtable[VSLOT_GET_METADATA] = (void *)bridge_GetMetadata;
    bridge_vtable[VSLOT_LIST_METADATA_KEYS] = (void *)bridge_ListMetadataKeys;
    bridge_vtable[VSLOT_ERASE_METADATA_KEY] = (void *)bridge_EraseMetadataKey;
    bridge_vtable[VSLOT_GET_IMAGE_LAYOUT] = (void *)bridge_GetImageLayout;
    bridge_vtable[VSLOT_IS_SUPPORT_ALLOC_PASSTHROUGH] =
        (void *)bridge_IsSupportAllocPassthrough;
    bridge_vtable[VSLOT_REALLOC_MEM] = (void *)bridge_ReAllocMem;
    bridge_vtable[VSLOT_CLONE_DMA_BUFFER_HANDLE] = (void *)bridge_CloneDma;
    for (size_t s = BRIDGE_VTABLE_KNOWN_SLOTS; s < BRIDGE_VTABLE_SLOTS; s++) {
        bridge_vtable[s] = (void *)bridge_unsupported_stub;
    }

    bridge_obj->vptr = bridge_vtable;
    bridge_obj->stock_obj = stock_obj;
    bridge_obj->stock_vtable = stock_vtable;

    g_stock_lib = stock_lib;
    g_stock_destroy = stock_destroy;
    g_stock_obj = stock_obj;
    g_stock_vtable = stock_vtable;
    g_bridge_vtable_alloc = bridge_vtable_alloc;
    g_bridge_vtable = bridge_vtable;
    g_bridge_obj = bridge_obj;
    g_ready = 1;
    pthread_mutex_unlock(&g_bridge_mutex);
    fprintf(stderr, "L420X_BRIDGE READY stock=%p vtable=%p obj=%p\n",
            g_stock_obj, (void *)g_stock_vtable, (void *)g_bridge_obj);
    return 0;

fail:
    if (stock_fd >= 0) close(stock_fd);
    if (stock_obj && stock_destroy) stock_destroy(stock_obj);
    free(bridge_obj);
    free(bridge_vtable_alloc);
    if (stock_lib) dlclose(stock_lib);
    pthread_mutex_unlock(&g_bridge_mutex);
    return -1;
}

/* ---- exported VDI entry points ---- */
void *CreateDisplayBufferVdi(void)
{
    void *obj = NULL;
    if (bridge_init() != 0) return NULL;
    pthread_mutex_lock(&g_bridge_mutex);
    obj = g_bridge_obj;
    pthread_mutex_unlock(&g_bridge_mutex);
    return obj;
}

void DestroyDisplayBufferVdi(void *obj)
{
    (void)obj;
    /* Keep the wrapper and stock objects alive for the process lifetime;
     * the stock HDI service destroys its proxy, not our shared wrapper. */
}
