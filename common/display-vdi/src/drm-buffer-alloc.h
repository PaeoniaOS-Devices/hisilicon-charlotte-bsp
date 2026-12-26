// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#ifndef L420X_DRM_BUFFER_ALLOC_H
#define L420X_DRM_BUFFER_ALLOC_H

#include "oh-buffer-handle.h"

int drm_buffer_alloc(int drm_fd, uint32_t width, uint32_t height,
                     int32_t format, uint64_t usage, BufferHandle **buffer);
void drm_buffer_free(BufferHandle *buffer);

#endif
