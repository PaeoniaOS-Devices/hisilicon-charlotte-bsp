// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#include "drm-present.h"

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#ifndef DRM_MODE_CONNECTED
#define DRM_MODE_CONNECTED 1
#endif

#define DRM_PRESENT_MAX_BUFFERS 16U
#define DRM_PRESENT_MAX_PENDING 16U
#define DRM_QUERY_MAX_RETRIES 5

struct drm_present_pending {
    uint64_t sequence;
    uint32_t fb;
    int active;
};

struct drm_present {
    int fd;
    int master;
    int changed;
    uint32_t crtc;
    uint32_t original_fb;
    uint32_t original_x;
    uint32_t original_y;
    struct drm_mode_modeinfo original_mode;
    uint32_t *connectors;
    uint32_t connector_count;
    uint32_t current_fb;
    uint64_t sequence;
    struct drm_present_pending pending[DRM_PRESENT_MAX_PENDING];
    struct drm_present_buffer buffers[DRM_PRESENT_MAX_BUFFERS];
    size_t buffer_count;
};

struct drm_event_local {
    uint32_t type;
    uint32_t length;
    uint64_t sequence;
};

static int xioctl(int fd, unsigned long request, void *arg)
{
    int rc;
    do {
        rc = ioctl(fd, request, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static void free_resources(struct drm_mode_card_res *res);
static void free_connector(struct drm_mode_get_connector *conn);

static struct drm_mode_card_res get_resources(int fd)
{
    struct drm_mode_card_res res;
    for (int attempt = 0; attempt < DRM_QUERY_MAX_RETRIES; attempt++) {
        memset(&res, 0, sizeof(res));
        if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0 &&
            errno != EFAULT && errno != ENOSPC) {
            memset(&res, 0, sizeof(res));
            return res;
        }
        uint32_t alloc_fbs = res.count_fbs;
        uint32_t alloc_crtcs = res.count_crtcs;
        uint32_t alloc_connectors = res.count_connectors;
        uint32_t alloc_encoders = res.count_encoders;
        if (alloc_fbs) res.fb_id_ptr = (uint64_t)(uintptr_t)calloc(alloc_fbs, sizeof(uint32_t));
        if (alloc_crtcs) res.crtc_id_ptr = (uint64_t)(uintptr_t)calloc(alloc_crtcs, sizeof(uint32_t));
        if (alloc_connectors) res.connector_id_ptr = (uint64_t)(uintptr_t)calloc(alloc_connectors, sizeof(uint32_t));
        if (alloc_encoders) res.encoder_id_ptr = (uint64_t)(uintptr_t)calloc(alloc_encoders, sizeof(uint32_t));
        if ((alloc_fbs && !res.fb_id_ptr) || (alloc_crtcs && !res.crtc_id_ptr) ||
            (alloc_connectors && !res.connector_id_ptr) || (alloc_encoders && !res.encoder_id_ptr)) {
            free_resources(&res);
            return res;
        }
        if (xioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
            free_resources(&res);
            if (errno == EFAULT || errno == ENOSPC) continue;
            return res;
        }
        if (res.count_fbs <= alloc_fbs &&
            res.count_crtcs <= alloc_crtcs &&
            res.count_connectors <= alloc_connectors &&
            res.count_encoders <= alloc_encoders) {
            return res;
        }
        free_resources(&res);
    }
    memset(&res, 0, sizeof(res));
    errno = EAGAIN;
    return res;
}

static void free_resources(struct drm_mode_card_res *res)
{
    free((void *)(uintptr_t)res->fb_id_ptr);
    free((void *)(uintptr_t)res->crtc_id_ptr);
    free((void *)(uintptr_t)res->connector_id_ptr);
    free((void *)(uintptr_t)res->encoder_id_ptr);
    memset(res, 0, sizeof(*res));
}

static struct drm_mode_get_connector get_connector(int fd, uint32_t id)
{
    struct drm_mode_get_connector conn;
    for (int attempt = 0; attempt < DRM_QUERY_MAX_RETRIES; attempt++) {
        memset(&conn, 0, sizeof(conn));
        conn.connector_id = id;
        if (xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0 &&
            errno != EFAULT && errno != ENOSPC) {
            memset(&conn, 0, sizeof(conn));
            return conn;
        }
        uint32_t alloc_modes = conn.count_modes;
        uint32_t alloc_props = conn.count_props;
        uint32_t alloc_encoders = conn.count_encoders;
        if (alloc_modes) conn.modes_ptr = (uint64_t)(uintptr_t)calloc(alloc_modes, sizeof(struct drm_mode_modeinfo));
        if (alloc_props) {
            conn.props_ptr = (uint64_t)(uintptr_t)calloc(alloc_props, sizeof(uint32_t));
            conn.prop_values_ptr = (uint64_t)(uintptr_t)calloc(alloc_props, sizeof(uint64_t));
        }
        if (alloc_encoders) conn.encoders_ptr = (uint64_t)(uintptr_t)calloc(alloc_encoders, sizeof(uint32_t));
        if ((alloc_modes && !conn.modes_ptr) ||
            (alloc_props && (!conn.props_ptr || !conn.prop_values_ptr)) ||
            (alloc_encoders && !conn.encoders_ptr)) {
            free_connector(&conn);
            return conn;
        }
        if (xioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) {
            free_connector(&conn);
            if (errno == EFAULT || errno == ENOSPC) continue;
            return conn;
        }
        if (conn.count_modes <= alloc_modes &&
            conn.count_props <= alloc_props &&
            conn.count_encoders <= alloc_encoders) {
            return conn;
        }
        free_connector(&conn);
    }
    memset(&conn, 0, sizeof(conn));
    errno = EAGAIN;
    return conn;
}

static void free_connector(struct drm_mode_get_connector *conn)
{
    free((void *)(uintptr_t)conn->modes_ptr);
    free((void *)(uintptr_t)conn->props_ptr);
    free((void *)(uintptr_t)conn->prop_values_ptr);
    free((void *)(uintptr_t)conn->encoders_ptr);
    memset(conn, 0, sizeof(*conn));
}

static int find_active(struct drm_present *present)
{
    struct drm_mode_card_res res = get_resources(present->fd);
    if (!res.connector_id_ptr || res.count_connectors == 0) {
        free_resources(&res);
        return -1;
    }
    present->connectors = calloc(res.count_connectors, sizeof(uint32_t));
    if (!present->connectors) {
        free_resources(&res);
        return -1;
    }
    uint32_t *ids = (uint32_t *)(uintptr_t)res.connector_id_ptr;
    int found = -1;
    for (uint32_t i = 0; i < res.count_connectors; i++) {
        struct drm_mode_get_connector conn = get_connector(present->fd, ids[i]);
        if (!conn.modes_ptr || conn.connection != DRM_MODE_CONNECTED || !conn.encoder_id) {
            free_connector(&conn);
            continue;
        }
        struct drm_mode_get_encoder enc;
        memset(&enc, 0, sizeof(enc));
        enc.encoder_id = conn.encoder_id;
        if (xioctl(present->fd, DRM_IOCTL_MODE_GETENCODER, &enc) < 0 || !enc.crtc_id) {
            free_connector(&conn);
            continue;
        }
        struct drm_mode_crtc crtc;
        memset(&crtc, 0, sizeof(crtc));
        crtc.crtc_id = enc.crtc_id;
        if (xioctl(present->fd, DRM_IOCTL_MODE_GETCRTC, &crtc) < 0 || !crtc.mode_valid) {
            free_connector(&conn);
            continue;
        }
        present->crtc = crtc.crtc_id;
        present->original_fb = crtc.fb_id;
        present->original_x = crtc.x;
        present->original_y = crtc.y;
        present->original_mode = crtc.mode;
        present->connectors[present->connector_count++] = ids[i];
        found = 0;
        free_connector(&conn);
        break;
    }
    free_resources(&res);
    return found;
}

static int set_crtc(struct drm_present *present, uint32_t fb)
{
    struct drm_mode_crtc crtc;
    memset(&crtc, 0, sizeof(crtc));
    crtc.set_connectors_ptr = (uint64_t)(uintptr_t)present->connectors;
    crtc.count_connectors = present->connector_count;
    crtc.crtc_id = present->crtc;
    crtc.fb_id = fb;
    crtc.x = present->original_x;
    crtc.y = present->original_y;
    crtc.mode_valid = 1;
    crtc.mode = present->original_mode;
    return xioctl(present->fd, DRM_IOCTL_MODE_SETCRTC, &crtc);
}

static int64_t monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) return -1;
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int pending_has_any(const struct drm_present *present)
{
    for (size_t i = 0; i < DRM_PRESENT_MAX_PENDING; i++) {
        if (present->pending[i].active) return 1;
    }
    return 0;
}

static int pending_contains_fb(const struct drm_present *present, uint32_t fb)
{
    if (fb == 0) return 0;
    for (size_t i = 0; i < DRM_PRESENT_MAX_PENDING; i++) {
        if (present->pending[i].active && present->pending[i].fb == fb) return 1;
    }
    return 0;
}

static int is_buffer_protected(const struct drm_present *present, uint32_t fb)
{
    if (fb == 0) return 0;
    if (present->current_fb == fb) return 1;
    return pending_contains_fb(present, fb);
}

static int pending_add(struct drm_present *present, uint64_t seq, uint32_t fb)
{
    for (size_t i = 0; i < DRM_PRESENT_MAX_PENDING; i++) {
        if (!present->pending[i].active) {
            present->pending[i].sequence = seq;
            present->pending[i].fb = fb;
            present->pending[i].active = 1;
            return (int)i;
        }
    }
    return -1;
}

static void pending_clear_slot(struct drm_present *present, int slot)
{
    if (slot >= 0 && (size_t)slot < DRM_PRESENT_MAX_PENDING) {
        memset(&present->pending[slot], 0, sizeof(present->pending[slot]));
    }
}

static void pending_clear_all(struct drm_present *present)
{
    memset(present->pending, 0, sizeof(present->pending));
}

static int pending_complete(struct drm_present *present, uint64_t event_seq)
{
    int matched = 0;
    for (size_t i = 0; i < DRM_PRESENT_MAX_PENDING; i++) {
        if (present->pending[i].active && present->pending[i].sequence == event_seq) {
            present->current_fb = present->pending[i].fb;
            memset(&present->pending[i], 0, sizeof(present->pending[i]));
            matched = 1;
            break;
        }
    }
    if (matched) {
        /* Retire any older pending entries superseded by event_seq. */
        for (size_t i = 0; i < DRM_PRESENT_MAX_PENDING; i++) {
            if (present->pending[i].active && present->pending[i].sequence < event_seq) {
                memset(&present->pending[i], 0, sizeof(present->pending[i]));
            }
        }
    }
    return matched;
}

static int process_drm_events(struct drm_present *present, const unsigned char *data,
                              size_t total, int has_target, uint64_t target_seq)
{
    size_t offset = 0;
    int hit_target = 0;
    while (offset < total) {
        size_t remaining = total - offset;
        if (remaining < sizeof(struct drm_event_local)) return -1;
        struct drm_event_local event;
        memcpy(&event, data + offset, sizeof(event));
        if (event.length < sizeof(struct drm_event_local) ||
            event.length > remaining) {
            return -1;
        }
        if (event.type == DRM_EVENT_FLIP_COMPLETE) {
            (void)pending_complete(present, event.sequence);
            if (has_target && event.sequence == target_seq) {
                hit_target = 1;
            }
        }
        offset += event.length;
    }
    return hit_target;
}

static void drain_flip_events(struct drm_present *present)
{
    if (present == NULL || present->fd < 0 || !pending_has_any(present)) return;
    for (size_t i = 0; i < DRM_PRESENT_MAX_PENDING; i++) {
        struct pollfd pfd = { .fd = present->fd, .events = POLLIN };
        int rc = poll(&pfd, 1, 0);
        if (rc <= 0) break;
        unsigned char data[256];
        ssize_t got;
        do {
            got = read(present->fd, data, sizeof(data));
        } while (got < 0 && errno == EINTR);
        if (got < (ssize_t)sizeof(struct drm_event_local)) break;
        if (process_drm_events(present, data, (size_t)got, 0, 0) < 0) break;
    }
}

static int wait_flip(struct drm_present *present, uint64_t sequence)
{
    int64_t now = monotonic_ms();
    int64_t deadline = (now >= 0) ? (now + 3000) : -1;
    for (;;) {
        int timeout_ms = 3000;
        if (deadline >= 0) {
            now = monotonic_ms();
            if (now < 0 || now >= deadline) return -1;
            timeout_ms = (int)(deadline - now);
        }
        struct pollfd pfd = { .fd = present->fd, .events = POLLIN };
        int rc = poll(&pfd, 1, timeout_ms);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (rc == 0) return -1;

        unsigned char data[256];
        ssize_t got;
        do {
            got = read(present->fd, data, sizeof(data));
        } while (got < 0 && errno == EINTR);
        if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (got < (ssize_t)sizeof(struct drm_event_local)) return -1;

        int hit = process_drm_events(present, data, (size_t)got, 1, sequence);
        if (hit < 0) return -1;
        if (hit > 0) return 0;
        if (deadline < 0) return -1;
    }
}

static int ensure_fb(struct drm_present *present, struct drm_present_buffer *buffer)
{
    if (buffer->fb) return 0;
    struct drm_mode_fb_cmd2 fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = buffer->width;
    fb.height = buffer->height;
    fb.pixel_format = buffer->fourcc;
    fb.handles[0] = buffer->gem;
    fb.pitches[0] = buffer->pitch;
    if (xioctl(present->fd, DRM_IOCTL_MODE_ADDFB2, &fb) < 0) return -1;
    buffer->fb = fb.fb_id;
    return 0;
}

int drm_present_open(struct drm_present **out, const char *device)
{
    if (out == NULL) return -1;
    *out = NULL;
    struct drm_present *present = calloc(1, sizeof(*present));
    if (!present) return -1;
    present->fd = open(device != NULL ? device : "/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (present->fd < 0) goto fail;
    if (find_active(present) < 0) goto fail;
    if (xioctl(present->fd, DRM_IOCTL_SET_MASTER, NULL) < 0) goto fail;
    present->master = 1;
    *out = present;
    return 0;

fail:
    drm_present_close(present);
    return -1;
}

static struct drm_present_buffer *alloc_slot(struct drm_present *present)
{
    for (size_t i = 0; i < present->buffer_count; i++) {
        if (!present->buffers[i].used) return &present->buffers[i];
    }
    if (present->buffer_count >= DRM_PRESENT_MAX_BUFFERS) return NULL;
    return &present->buffers[present->buffer_count++];
}

int drm_present_alloc(struct drm_present *present, uint32_t width, uint32_t height,
                      uint32_t fourcc, struct drm_present_buffer **out)
{
    if (present == NULL || out == NULL) return -1;
    *out = NULL;
    struct drm_present_buffer *buffer = alloc_slot(present);
    if (buffer == NULL) return -1;
    if (width == 0) width = present->original_mode.hdisplay;
    if (height == 0) height = present->original_mode.vdisplay;
    if (fourcc == 0) fourcc = DRM_FORMAT_XRGB8888;
    memset(buffer, 0, sizeof(*buffer));
    buffer->dma_fd = -1;
    buffer->width = width;
    buffer->height = height;
    buffer->fourcc = fourcc;

    struct drm_mode_create_dumb dumb;
    memset(&dumb, 0, sizeof(dumb));
    dumb.width = width;
    dumb.height = height;
    dumb.bpp = 32;
    if (xioctl(present->fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb) < 0) return -1;
    buffer->gem = dumb.handle;
    buffer->pitch = dumb.pitch;
    buffer->size = dumb.size;

    struct drm_mode_map_dumb map;
    memset(&map, 0, sizeof(map));
    map.handle = dumb.handle;
    if (xioctl(present->fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) goto fail;
    buffer->map = mmap(NULL, buffer->size, PROT_READ | PROT_WRITE, MAP_SHARED,
                       present->fd, (off_t)map.offset);
    if (buffer->map == MAP_FAILED) {
        buffer->map = NULL;
        goto fail;
    }

    struct drm_prime_handle request = {
        .handle = dumb.handle,
        .flags = DRM_CLOEXEC | DRM_RDWR,
        .fd = -1,
    };
    if (xioctl(present->fd, DRM_IOCTL_PRIME_HANDLE_TO_FD, &request) < 0) goto fail;
    buffer->dma_fd = request.fd;
    buffer->used = 1;
    *out = buffer;
    return 0;

fail:
    if (buffer->dma_fd >= 0) close(buffer->dma_fd);
    if (buffer->map) munmap(buffer->map, buffer->size);
    if (buffer->gem) {
        struct drm_mode_destroy_dumb release = { .handle = buffer->gem };
        (void)xioctl(present->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &release);
    }
    memset(buffer, 0, sizeof(*buffer));
    buffer->dma_fd = -1;
    return -1;
}

int drm_present_import_fd(struct drm_present *present, int fd,
                          uint32_t width, uint32_t height,
                          uint32_t pitch, uint32_t fourcc,
                          struct drm_present_buffer **out)
{
    if (present == NULL || out == NULL || fd < 0) return -1;
    *out = NULL;
    struct drm_present_buffer *buffer = alloc_slot(present);
    if (buffer == NULL) return -1;
    if (fourcc == 0) fourcc = DRM_FORMAT_XRGB8888;
    memset(buffer, 0, sizeof(*buffer));
    buffer->dma_fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (buffer->dma_fd < 0) return -1;
    buffer->width = width;
    buffer->height = height;
    buffer->pitch = pitch;
    buffer->fourcc = fourcc;
    buffer->imported = 1;

    struct drm_prime_handle request = {
        .fd = fd,
        .flags = 0,
        .handle = 0,
    };
    if (xioctl(present->fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &request) < 0) goto fail;
    buffer->gem = request.handle;
    buffer->used = 1;
    *out = buffer;
    return 0;

fail:
    if (buffer->dma_fd >= 0) close(buffer->dma_fd);
    memset(buffer, 0, sizeof(*buffer));
    buffer->dma_fd = -1;
    return -1;
}

int drm_present_submit(struct drm_present *present, struct drm_present_buffer *buffer)
{
    if (present == NULL || buffer == NULL || buffer->gem == 0) return -1;
    drain_flip_events(present);
    if (present->current_fb == buffer->fb && buffer->fb != 0 && !pending_has_any(present)) return 0;
    if (ensure_fb(present, buffer) < 0) return -1;
    if (present->current_fb == 0 && !pending_has_any(present)) {
        if (set_crtc(present, buffer->fb) < 0) return -1;
        present->changed = 1;
        present->current_fb = buffer->fb;
        pending_clear_all(present);
        return 0;
    }
    int slot = pending_add(present, present->sequence + 1U, buffer->fb);
    if (slot < 0) {
        return -EBUSY;
    }
    present->sequence++;
    uint64_t flip_seq = present->sequence;
    struct drm_mode_crtc_page_flip flip;
    memset(&flip, 0, sizeof(flip));
    flip.crtc_id = present->crtc;
    flip.fb_id = buffer->fb;
    flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
    flip.user_data = flip_seq;
    if (xioctl(present->fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip) < 0) {
        pending_clear_slot(present, slot);
        return -1;
    }
    if (wait_flip(present, flip_seq) < 0) {
        /* PAGE_FLIP was accepted by the kernel; keep buffer tracked until CRTC moves on. */
        return -1;
    }
    return 0;
}

int drm_present_fd(const struct drm_present *present)
{
    return present != NULL ? present->fd : -1;
}

uint32_t drm_present_width(const struct drm_present *present)
{
    return present != NULL ? present->original_mode.hdisplay : 0;
}

uint32_t drm_present_height(const struct drm_present *present)
{
    return present != NULL ? present->original_mode.vdisplay : 0;
}

static void destroy_buffer(struct drm_present *present, struct drm_present_buffer *buffer)
{
    if (buffer->fb) {
        uint32_t fb = buffer->fb;
        (void)xioctl(present->fd, DRM_IOCTL_MODE_RMFB, &fb);
    }
    if (buffer->dma_fd >= 0) close(buffer->dma_fd);
    if (buffer->map) munmap(buffer->map, buffer->size);
    if (buffer->gem) {
        if (buffer->imported) {
            struct drm_gem_close release = { .handle = buffer->gem };
            (void)xioctl(present->fd, DRM_IOCTL_GEM_CLOSE, &release);
        } else {
            struct drm_mode_destroy_dumb release = { .handle = buffer->gem };
            (void)xioctl(present->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &release);
        }
    }
    memset(buffer, 0, sizeof(*buffer));
    buffer->dma_fd = -1;
}

int drm_present_release(struct drm_present *present, struct drm_present_buffer *buffer)
{
    if (present == NULL || buffer == NULL) return -EINVAL;
    uintptr_t base = (uintptr_t)present->buffers;
    uintptr_t end = base + present->buffer_count * sizeof(present->buffers[0]);
    uintptr_t ptr = (uintptr_t)buffer;
    if (ptr < base || ptr >= end || ((ptr - base) % sizeof(present->buffers[0])) != 0) {
        return -EINVAL;
    }
    if (!buffer->used) return -EINVAL;
    drain_flip_events(present);
    if (is_buffer_protected(present, buffer->fb)) return -EBUSY;
    destroy_buffer(present, buffer);
    return 0;
}

size_t drm_present_buffer_count(const struct drm_present *present)
{
    if (present == NULL) return 0;
    size_t count = 0;
    for (size_t i = 0; i < present->buffer_count; i++) {
        if (present->buffers[i].used) count++;
    }
    return count;
}

void drm_present_close(struct drm_present *present)
{
    if (present == NULL) return;
    if (present->changed) {
        if (set_crtc(present, present->original_fb) == 0) {
            present->changed = 0;
            present->current_fb = 0;
            pending_clear_all(present);
        } else {
            fprintf(stderr, "DRM_PRESENT_RESTORE_FAIL errno=%d err=%s\n",
                    errno, strerror(errno));
        }
    }
    for (size_t i = 0; i < present->buffer_count; i++) {
        if (!present->buffers[i].used) continue;
        if (present->changed && is_buffer_protected(present, present->buffers[i].fb)) {
            fprintf(stderr, "DRM_PRESENT_KEEP_CURRENT fb=%u\n",
                    present->buffers[i].fb);
            /* Still release process-local mapping and fd; skip RMFB/DESTROY_DUMB. */
            if (present->buffers[i].map) {
                munmap(present->buffers[i].map, present->buffers[i].size);
                present->buffers[i].map = NULL;
            }
            if (present->buffers[i].dma_fd >= 0) {
                close(present->buffers[i].dma_fd);
                present->buffers[i].dma_fd = -1;
            }
            continue;
        }
        destroy_buffer(present, &present->buffers[i]);
    }
    present->buffer_count = 0;
    if (present->master) {
        (void)xioctl(present->fd, DRM_IOCTL_DROP_MASTER, NULL);
        present->master = 0;
    }
    free(present->connectors);
    if (present->fd >= 0) close(present->fd);
    free(present);
}
