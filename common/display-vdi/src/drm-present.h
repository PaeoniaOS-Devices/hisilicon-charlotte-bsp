// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#ifndef L420X_DRM_PRESENT_H
#define L420X_DRM_PRESENT_H

#include <stddef.h>
#include <stdint.h>

struct drm_present;
struct drm_present_buffer;

struct drm_present_buffer {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t fourcc;
    uint32_t gem;
    uint32_t fb;
    int dma_fd;
    void *map;
    size_t size;
    int imported;
    int used;
};

int drm_present_open(struct drm_present **present, const char *device);
int drm_present_alloc(struct drm_present *present, uint32_t width, uint32_t height,
                      uint32_t fourcc, struct drm_present_buffer **buffer);
int drm_present_import_fd(struct drm_present *present, int fd,
                          uint32_t width, uint32_t height,
                          uint32_t pitch, uint32_t fourcc,
                          struct drm_present_buffer **buffer);
int drm_present_submit(struct drm_present *present, struct drm_present_buffer *buffer);
/*
 * Releases a buffer and its DRM framebuffer/GEM objects.
 * Returns 0 on success, -EBUSY if the buffer is still protected as current_fb
 * or tracked in the in-flight page-flip pending table, or -EINVAL on invalid
 * arguments.
 */
int drm_present_release(struct drm_present *present, struct drm_present_buffer *buffer);
int drm_present_fd(const struct drm_present *present);
uint32_t drm_present_width(const struct drm_present *present);
uint32_t drm_present_height(const struct drm_present *present);
size_t drm_present_buffer_count(const struct drm_present *present);
void drm_present_close(struct drm_present *present);

#endif
