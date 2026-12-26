// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#ifndef L420X_OH_BUFFER_HANDLE_H
#define L420X_OH_BUFFER_HANDLE_H

#include <stddef.h>
#include <stdint.h>

#define OH_PIXEL_FMT_RGBX_8888 11
#define OH_PIXEL_FMT_RGBA_8888 12
#define OH_PIXEL_FMT_BGRX_8888 19
#define OH_PIXEL_FMT_BGRA_8888 20

typedef struct BufferHandle {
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
} BufferHandle;

_Static_assert(sizeof(BufferHandle) == 56, "BufferHandle prefix must be 56 bytes");
_Static_assert(offsetof(BufferHandle, fd) == 0, "fd offset");
_Static_assert(offsetof(BufferHandle, width) == 4, "width offset");
_Static_assert(offsetof(BufferHandle, stride) == 8, "stride offset");
_Static_assert(offsetof(BufferHandle, height) == 12, "height offset");
_Static_assert(offsetof(BufferHandle, size) == 16, "size offset");
_Static_assert(offsetof(BufferHandle, format) == 20, "format offset");
_Static_assert(offsetof(BufferHandle, usage) == 24, "usage offset");
_Static_assert(offsetof(BufferHandle, virAddr) == 32, "virAddr offset");
_Static_assert(offsetof(BufferHandle, phyAddr) == 40, "phyAddr offset");
_Static_assert(offsetof(BufferHandle, reserveFds) == 48, "reserveFds offset");
_Static_assert(offsetof(BufferHandle, reserveInts) == 52, "reserveInts offset");
_Static_assert(offsetof(BufferHandle, reserve) == 56, "reserve offset");

#endif
