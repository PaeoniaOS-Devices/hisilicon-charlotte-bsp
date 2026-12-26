// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#ifndef L420X_DRM_PRESENT_PROTOCOL_H
#define L420X_DRM_PRESENT_PROTOCOL_H

#include <stdint.h>

#define L420X_DRM_PRESENT_MAGIC 0x4452504dU /* "DRPM" */
#define L420X_DRM_PRESENT_VERSION 1U
#define L420X_DRM_PRESENT_SOCKET "/data/l420x-drm-composer.sock"

struct drm_present_request {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t fourcc;
};

struct drm_present_response {
    int32_t status;
    uint32_t fb_id;
    uint32_t reserved;
};

#endif
