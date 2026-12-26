// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

/*
 * L420X Display Buffer Bridge -- a single bounded component.
 *
 * Unifies allocator, PrivHandle, FD, Fence and HDI routing for OH display
 * buffers on the stock UOS 5.10.97 kernel (no dma_heap, no HDF, no HVGR).
 *
 * Strategy: wrap the stock vendor display-buffer VDI with an explicit
 * BridgeVdiObject struct and an explicit 18-slot vtable matching the
 * OpenHarmony IDisplayBufferVdi Itanium C++ ABI layout (14 guaranteed base
 * V1_0 slots plus 4 optional V1_2/extension slots):
 *
 *   slot  0: ~IDisplayBufferVdi() complete-object dtor (D1)   [safe no-op]
 *   slot  1: ~IDisplayBufferVdi() deleting dtor (D0)          [safe no-op]
 *   slot  2: AllocMem(const AllocInfo&, BufferHandle*&) const [bridge]
 *   slot  3: FreeMem(const BufferHandle&) const               [bridge, void]
 *   slot  4: Mmap(const BufferHandle&) const                  [bridge, void *]
 *   slot  5: Unmap(const BufferHandle&) const                 [bridge]
 *   slot  6: FlushCache(const BufferHandle&) const            [forward -> stock_obj]
 *   slot  7: InvalidateCache(const BufferHandle&) const       [forward -> stock_obj]
 *   slot  8: IsSupportedAlloc(const vec&, vec&) const         [forward -> stock_obj]
 *   slot  9: RegisterBuffer(const BufferHandle&)              [bridge]
 *   slot 10: SetMetadata(const BH&, u32, const vec&)          [forward -> stock_obj]
 *   slot 11: GetMetadata(const BH&, u32, vec&)                [forward -> stock_obj]
 *   slot 12: ListMetadataKeys(const BH&, vec&)                [forward -> stock_obj]
 *   slot 13: EraseMetadataKey(const BH&, u32)                 [forward -> stock_obj]
 *
 * Optional extension slots (never read blindly from stock_vtable; forwarded
 * only when resolved via dlsym):
 *   slot 14: GetImageLayout(const BH&, ImageLayout&) const    [optional forward]
 *   slot 15: IsSupportAllocPassthrough(const AllocInfo&) const[optional forward]
 *   slot 16: ReAllocMem(const AllocInfo&, const BH&, BH*&) const [optional forward]
 *   slot 17: CloneDmaBufferHandle(const BH&, BH*&) const      [bridge: -5]
 *
 * Every forwarding trampoline redirects `this` from BridgeVdiObject to
 * obj->stock_obj so the stock C++ methods never dereference our wrapper as
 * their own object instance. Destructor slots (0 and 1) never call the stock
 * destructor or operator delete on BridgeVdiObject.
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
#include <unistd.h>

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

#define BRIDGE_VTABLE_PREFIX_SLOTS 2U /* Itanium ABI: [-2] offset-to-top, [-1] typeinfo */
#define BRIDGE_VTABLE_BASE_SLOTS   14U /* Guaranteed by IDisplayBufferVdi V1_0 */
#define BRIDGE_VTABLE_SLOTS        18U /* Base + 4 optional V1_2/ext slots */

typedef struct {
    void **vptr;
    void *stock_obj;
    void **stock_vtable;
    void *stock_slots[BRIDGE_VTABLE_SLOTS];
    size_t base_slot_count;
} BridgeVdiObject;

typedef void (*DestroyVdiFunc)(void *);

static pthread_mutex_t g_bridge_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_drm_mutex = PTHREAD_MUTEX_INITIALIZER;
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

static int bridge_drm_fd(void)
{
    int fd;
    pthread_mutex_lock(&g_drm_mutex);
    if (g_drm_fd < 0) {
        g_drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if (g_drm_fd >= 0) {
            /* M5-proven sequence requires DRM master for PRIME export here. */
            (void)ioctl(g_drm_fd, DRM_IOCTL_SET_MASTER, NULL);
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
    (void)self;
    int fd = bridge_drm_fd();
    if (fd < 0) { bridge_log("ALLOC_OPEN", 0, 0); return -1; }
    if (!info || !out || info->width <= 0 || info->height <= 0) {
        bridge_log("ALLOC_PARAM", info ? info->width : -1, info ? info->height : -1);
        return BRIDGE_ERR_PARAM;
    }
    struct drm_mode_create_dumb dumb;
    memset(&dumb, 0, sizeof(dumb));
    dumb.width = (uint32_t)info->width;
    dumb.height = (uint32_t)info->height;
    dumb.bpp = 32;
    if (ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb) < 0) {
        bridge_log("ALLOC_DUMB", (int)info->width, (int)info->height);
        return -1;
    }
    if (dumb.pitch > INT32_MAX || dumb.size > INT32_MAX || dumb.size == 0) {
        bridge_log("ALLOC_OVERFLOW", (int)info->width, (int)info->height);
        struct drm_mode_destroy_dumb del = { .handle = (uint32_t)dumb.handle };
        (void)ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &del);
        return -1;
    }
    /* Linux DRM dumb buffers are zero-initialized by the kernel on allocation,
     * so callers receive clean memory without wiping data in bridge_Mmap(). */

    /* M5-proven order: MAP_DUMB before PRIME on this vendor driver. */
    struct drm_mode_map_dumb map;
    memset(&map, 0, sizeof(map));
    map.handle = dumb.handle;
    if (ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
        bridge_log("ALLOC_MAP_DUMB", (int)dumb.handle, 0);
    }
    struct drm_prime_handle prime;
    memset(&prime, 0, sizeof(prime));
    prime.handle = (uint32_t)dumb.handle;
    prime.flags = DRM_CLOEXEC | DRM_RDWR;
    prime.fd = -1;
    if (ioctl(fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &prime) < 0) {
        bridge_log("ALLOC_PRIME", (int)dumb.handle, 0);
        struct drm_mode_destroy_dumb del = { .handle = (uint32_t)dumb.handle };
        (void)ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &del);
        return -1;
    }
    struct drm_gem_close close_req = { .handle = (uint32_t)dumb.handle, .pad = 0 };
    (void)ioctl(fd, DRM_IOCTL_GEM_CLOSE, &close_req);

    size_t bytes = sizeof(BridgeBufferHandle) + 4U * BRIDGE_PRIV_INTS;
    BridgeBufferHandle *h = (BridgeBufferHandle *)calloc(1, bytes);
    if (!h) { close(prime.fd); bridge_log("ALLOC_MALLOC", 0, 0); return -1; }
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
    *out = h;
    fprintf(stderr, "L420X_BRIDGE ALLOC fd=%d %dx%d stride=%d size=%d fmt=%d usage=%llx\n",
            h->fd, h->width, h->height, h->stride, h->size, h->format,
            (unsigned long long)h->usage);
    return 0;
}

static void *bridge_Mmap(void *self, const BridgeBufferHandle *h)
{
    (void)self;
    if (!h || h->fd < 0 || h->size <= 0) return NULL;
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
    (void)self;
    if (!h || !h->virAddr || h->size <= 0) return BRIDGE_ERR_PARAM;
    munmap(h->virAddr, (size_t)h->size);
    ((BridgeBufferHandle *)h)->virAddr = NULL;
    return 0;
}

static void bridge_FreeMem(void *self, const BridgeBufferHandle *h)
{
    (void)self;
    if (!h) return;
    if (h->virAddr && h->size > 0) munmap(h->virAddr, (size_t)h->size);
    if (h->fd >= 0) close(h->fd);
    free((void *)h);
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

/* ---- explicit forwarding trampolines (redirect `this` to stock_obj) ---- */
static int32_t bridge_FlushCache(void *self, const BridgeBufferHandle *h)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_FLUSH_CACHE];
    return fn ? fn(obj->stock_obj, h) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_InvalidateCache(void *self, const BridgeBufferHandle *h)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_INVALIDATE_CACHE];
    return fn ? fn(obj->stock_obj, h) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_IsSupportedAlloc(void *self, const void *infos,
                                       void *supporteds)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const void *, void *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_IS_SUPPORTED_ALLOC];
    return fn ? fn(obj->stock_obj, infos, supporteds) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_SetMetadata(void *self, const BridgeBufferHandle *h,
                                  uint32_t key, const void *value)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, uint32_t, const void *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_SET_METADATA];
    return fn ? fn(obj->stock_obj, h, key, value) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_GetMetadata(void *self, const BridgeBufferHandle *h,
                                  uint32_t key, void *value)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, uint32_t, void *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_GET_METADATA];
    return fn ? fn(obj->stock_obj, h, key, value) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_ListMetadataKeys(void *self, const BridgeBufferHandle *h,
                                       void *keys)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, void *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_LIST_METADATA_KEYS];
    return fn ? fn(obj->stock_obj, h, keys) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_EraseMetadataKey(void *self, const BridgeBufferHandle *h,
                                       uint32_t key)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, uint32_t);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_ERASE_METADATA_KEY];
    return fn ? fn(obj->stock_obj, h, key) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_GetImageLayout(void *self, const BridgeBufferHandle *h,
                                     void *layout)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeBufferHandle *, void *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_GET_IMAGE_LAYOUT];
    return fn ? fn(obj->stock_obj, h, layout) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_IsSupportAllocPassthrough(void *self,
                                                const BridgeAllocInfo *info)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeAllocInfo *);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_IS_SUPPORT_ALLOC_PASSTHROUGH];
    return fn ? fn(obj->stock_obj, info) : BRIDGE_NOT_SUPPORT;
}

static int32_t bridge_ReAllocMem(void *self, const BridgeAllocInfo *info,
                                 const BridgeBufferHandle *in_handle,
                                 BridgeBufferHandle **out_handle)
{
    BridgeVdiObject *obj = (BridgeVdiObject *)self;
    if (!obj || !obj->stock_obj) return BRIDGE_ERR_PARAM;
    typedef int32_t (*fn_t)(void *, const BridgeAllocInfo *,
                            const BridgeBufferHandle *, BridgeBufferHandle **);
    fn_t fn = (fn_t)obj->stock_slots[VSLOT_REALLOC_MEM];
    return fn ? fn(obj->stock_obj, info, in_handle, out_handle) : BRIDGE_NOT_SUPPORT;
}

static void check_base_slot_sym(void *stock_lib, void **stock_vtable,
                                size_t slot, const char *sym_name)
{
    void *sym = dlsym(stock_lib, sym_name);
    if (sym && stock_vtable[slot] != sym) {
        fprintf(stderr, "L420X_BRIDGE SLOT_MISMATCH slot=%zu sym=%s\n",
                slot, sym_name);
    }
}

static int bridge_init(void)
{
    pthread_mutex_lock(&g_bridge_mutex);
    if (g_ready) {
        pthread_mutex_unlock(&g_bridge_mutex);
        return 0;
    }

    void *stock_lib = NULL;
    DestroyVdiFunc stock_destroy = NULL;
    void *stock_obj = NULL;
    void **stock_vtable = NULL;
    void **bridge_vtable_alloc = NULL;
    void **bridge_vtable = NULL;
    BridgeVdiObject *bridge_obj = NULL;

    stock_lib = dlopen(BRIDGE_STOCK_LIB_PATH, RTLD_NOW | RTLD_LOCAL);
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

    /* Read only the 14 guaranteed base IDisplayBufferVdi V1_0 slots. */
    for (size_t i = 0; i < BRIDGE_VTABLE_BASE_SLOTS; i++) {
        bridge_obj->stock_slots[i] = stock_vtable[i];
    }
    bridge_obj->base_slot_count = BRIDGE_VTABLE_BASE_SLOTS;

    /* Warn if exported symbols disagree with the base V1_0 slot positions. */
    check_base_slot_sym(stock_lib, stock_vtable, VSLOT_ALLOC_MEM,
        "_ZNK7gralloc20DisplayBufferVdiImpl8AllocMemERKN4OHOS3HDI7Display6Buffer4V1_09AllocInfoERP12BufferHandle");
    check_base_slot_sym(stock_lib, stock_vtable, VSLOT_FREE_MEM,
        "_ZNK7gralloc20DisplayBufferVdiImpl7FreeMemERK12BufferHandle");
    check_base_slot_sym(stock_lib, stock_vtable, VSLOT_MMAP,
        "_ZNK7gralloc20DisplayBufferVdiImpl4MmapERK12BufferHandle");
    check_base_slot_sym(stock_lib, stock_vtable, VSLOT_UNMAP,
        "_ZNK7gralloc20DisplayBufferVdiImpl5UnmapERK12BufferHandle");
    check_base_slot_sym(stock_lib, stock_vtable, VSLOT_REGISTER_BUFFER,
        "_ZN7gralloc20DisplayBufferVdiImpl14RegisterBufferERK12BufferHandle");

    /* Resolve optional extension slots strictly via dlsym (never read past slot 13). */
    bridge_obj->stock_slots[VSLOT_GET_IMAGE_LAYOUT] = dlsym(stock_lib,
        "_ZNK7gralloc20DisplayBufferVdiImpl14GetImageLayoutERK12BufferHandleRN4OHOS3HDI7Display6Buffer4V1_211ImageLayoutE");
    bridge_obj->stock_slots[VSLOT_IS_SUPPORT_ALLOC_PASSTHROUGH] = dlsym(stock_lib,
        "_ZNK7gralloc20DisplayBufferVdiImpl25IsSupportAllocPassthroughERKN4OHOS3HDI7Display6Buffer4V1_09AllocInfoE");
    bridge_obj->stock_slots[VSLOT_REALLOC_MEM] = dlsym(stock_lib,
        "_ZNK7gralloc20DisplayBufferVdiImpl10ReAllocMemERKN4OHOS3HDI7Display6Buffer4V1_09AllocInfoERK12BufferHandleRPS9_");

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
