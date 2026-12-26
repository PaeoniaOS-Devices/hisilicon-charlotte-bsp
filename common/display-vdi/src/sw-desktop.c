// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

/*
 * sw-desktop -- minimal CPU-only software rendered desktop.
 *
 * Pure CPU rasterisation into DRM dumb buffers (CREATE_DUMB + PRIME), then
 * page flip through the already-proven drm-present API.  No GPU, no HVGR,
 * no SAME_VA, no sw_sync, no dma_heap, no HDF, no PrivHandle.
 *
 * The scene is a genuine layered desktop: gradient wallpaper, top panel,
 * two overlapping windows with title bars/content, a bottom taskbar with
 * animated 3x5 digits, and a moving cursor.  Consecutive frames differ so
 * live composition (not a static splash) is demonstrated.
 *
 * Frame 0 and the final frame are dumped as raw XRGB8888 for pixel checks.
 */
#include "drm-present.h"

/* DRM_FORMAT_XRGB8888 = fourcc_code('X','R','2','4'); avoids UAPI headers. */
#define DRM_FORMAT_XRGB8888 0x34325258U

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;

static void on_signal(int signo)
{
    (void)signo;
    stop_requested = 1;
}

static inline uint32_t rgb(uint32_t r, uint32_t g, uint32_t b)
{
    /* uint32 XRGB8888 value: 0x00RRGGBB (low byte = B in LE memory). */
    return (r << 16) | (g << 8) | b;
}

static void fill_row(struct drm_present_buffer *buf, uint32_t y,
                     uint32_t x0, uint32_t x1, uint32_t color)
{
    if (y >= buf->height || x0 >= x1) return;
    if (x1 > buf->width) x1 = buf->width;
    uint32_t *row = (uint32_t *)(buf->map + (size_t)y * buf->pitch);
    for (uint32_t x = x0; x < x1; x++) row[x] = color;
}

static void fill_rect(struct drm_present_buffer *buf,
                      uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                      uint32_t color)
{
    if (x >= buf->width || y >= buf->height || w == 0 || h == 0) return;
    uint32_t x1 = (w > buf->width - x) ? buf->width : x + w;
    uint32_t y1 = (h > buf->height - y) ? buf->height : y + h;
    for (uint32_t yy = y; yy < y1; yy++) fill_row(buf, yy, x, x1, color);
}

/* 3x5 bitmap font for digits 0-9. */
static const unsigned char digit_font[10][5] = {
    { 0x7, 0x5, 0x5, 0x5, 0x7 }, /* 0 */
    { 0x2, 0x6, 0x2, 0x2, 0x7 }, /* 1 */
    { 0x7, 0x1, 0x7, 0x4, 0x7 }, /* 2 */
    { 0x7, 0x1, 0x7, 0x1, 0x7 }, /* 3 */
    { 0x5, 0x5, 0x7, 0x1, 0x1 }, /* 4 */
    { 0x7, 0x4, 0x7, 0x1, 0x7 }, /* 5 */
    { 0x7, 0x4, 0x7, 0x5, 0x7 }, /* 6 */
    { 0x7, 0x1, 0x2, 0x2, 0x2 }, /* 7 */
    { 0x7, 0x5, 0x7, 0x5, 0x7 }, /* 8 */
    { 0x7, 0x5, 0x7, 0x1, 0x7 }, /* 9 */
};

static void draw_digit(struct drm_present_buffer *buf,
                       uint32_t x, uint32_t y, uint32_t scale,
                       unsigned digit, uint32_t color)
{
    digit %= 10;
    for (uint32_t row = 0; row < 5; row++) {
        unsigned char bits = digit_font[digit][row];
        for (uint32_t col = 0; col < 3; col++) {
            if (bits & (1U << (2U - col)))
                fill_rect(buf, x + col * scale, y + row * scale,
                          scale, scale, color);
        }
    }
}

static void draw_window(struct drm_present_buffer *buf,
                        uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                        uint32_t accent, unsigned frame, int front)
{
    if (x >= buf->width || y >= buf->height || w < 80 || h < 100) return;
    if (w > buf->width - x) w = buf->width - x;
    if (h > buf->height - y) h = buf->height - y;
    /* Re-check after clipping to avoid unsigned underflow and divide-by-zero. */
    if (w < 80 || h < 100) return;

    uint32_t border = rgb(0x90, 0x98, 0xA8);
    uint32_t title = front ? rgb(0x2A, 0x55, 0x8A) : rgb(0x40, 0x48, 0x58);
    uint32_t content = front ? rgb(0xEC, 0xF0, 0xF6) : rgb(0xC8, 0xCE, 0xD8);

    fill_rect(buf, x, y, w, h, border);                       /* frame */
    fill_rect(buf, x + 3, y + 3, w - 6, h - 6, content);      /* content */
    fill_rect(buf, x + 3, y + 3, w - 6, 46, title);           /* title bar */
    fill_rect(buf, x + w - 54, y + 12, 14, 14, rgb(0xE0, 0x60, 0x50));
    fill_rect(buf, x + w - 34, y + 12, 14, 14, rgb(0xE0, 0xC0, 0x50));
    fill_rect(buf, x + w - 14, y + 12, 10, 14, rgb(0x60, 0xC0, 0x70));

    /* Fake title text: a few horizontal bars. */
    for (uint32_t i = 0; i < 5; i++)
        fill_rect(buf, x + 16 + i * 34, y + 17, 22, 8, rgb(0xD8, 0xE4, 0xF2));

    /* Content: image block + text lines; block colour shifts per frame. */
    uint32_t ix = x + 24, iy = y + 70;
    uint32_t iw = (w - 48) / 3, ih = (h - 100) / 2;
    uint32_t shade = 0x40 + ((frame * 9U) & 0x3fU);
    fill_rect(buf, ix, iy, iw, ih, rgb(0x20, shade, 0xA0));
    fill_rect(buf, ix + iw / 3, iy + ih / 4, iw / 3, ih / 2,
              rgb(0xE0, 0x40, 0x60));
    for (uint32_t i = 0; i < 6; i++) {
        uint32_t ly = iy + ih + 20 + i * 26;
        if (ly + 10 >= y + h) break;
        uint32_t max_lw = w - 60;
        uint32_t span = max_lw > 1 ? max_lw / 2 : 1;
        uint32_t lw = max_lw - ((i * 37U + frame * 11U) % span);
        fill_rect(buf, ix, ly, lw, 10, rgb(0x50, 0x58, 0x68));
    }
}

static void draw_frame(struct drm_present_buffer *buf, uint32_t frame)
{
    if (!buf || !buf->map || buf->width == 0 || buf->height == 0) return;
    uint32_t width = buf->width;
    uint32_t height = buf->height;

    /* Gradient wallpaper, one constant colour per row (cheap + real pixels). */
    for (uint32_t y = 0; y < height; y++) {
        uint32_t t = (uint32_t)(((uint64_t)y * 255U) / height);
        uint32_t r = 0x0C + (t >> 3);
        uint32_t g = 0x18 + (t >> 2);
        uint32_t b = 0x38 + (t >> 1);
        fill_row(buf, y, 0, width, rgb(r, g, b));
    }

    /* Decorative vertical bands. */
    if (height > 200) {
        for (uint32_t x = 0; x < width; x += 360)
            fill_rect(buf, x, 80, 2, height - 200, rgb(0x1C, 0x30, 0x58));
    }

    /* Top panel. */
    uint32_t panel_h = height > 72 ? 72 : height;
    fill_rect(buf, 0, 0, width, panel_h, rgb(0x14, 0x16, 0x1E));
    fill_rect(buf, 24, 12, 220, 48, rgb(0x2A, 0x58, 0x96));
    for (uint32_t i = 0; i < 6; i++)
        fill_rect(buf, 300 + i * 120, 22, 88, 28, rgb(0x30, 0x38, 0x48));
    if (width > 220) {
        uint32_t panel_ind = 0x40 + ((frame * 7U) & 0x3fU);
        fill_rect(buf, width - 220, 20, 180, 32, rgb(0x20, panel_ind, 0x30));
    }

    /* Windows: second one moves to prove live re-composition. */
    uint32_t shift = (frame * 7U) % 220U;
    draw_window(buf, 180, 150, 1380, 900, rgb(0x2A, 0x55, 0x8A), frame, 0);
    draw_window(buf, 1180 + shift, 330, 1420, 880, rgb(0x40, 0x70, 0xB0), frame, 1);

    /* Bottom taskbar with app icons + animated 3x5 clock digits. */
    uint32_t bar_h = height > 96 ? 96 : height;
    uint32_t bar_y = height - bar_h;
    fill_rect(buf, 0, bar_y, width, bar_h, rgb(0x18, 0x1A, 0x24));
    for (uint32_t i = 0; i < 5; i++)
        fill_rect(buf, 40 + i * 96, bar_y + 18, 64, 60,
                  rgb(0x30 + i * 20, 0x60, 0xA0 - i * 12));
    if (width > 400) {
        uint32_t clock = (frame / 30U) % 10000U;
        uint32_t cx = width - 400;
        draw_digit(buf, cx, bar_y + 24, 10, clock / 1000U, rgb(0xE0, 0xEC, 0xF8));
        draw_digit(buf, cx + 44, bar_y + 24, 10, (clock / 100U) % 10U, rgb(0xE0, 0xEC, 0xF8));
        fill_rect(buf, cx + 86, bar_y + 58, 8, 8, rgb(0xE0, 0xEC, 0xF8));
        draw_digit(buf, cx + 104, bar_y + 24, 10, (clock / 10U) % 10U, rgb(0xE0, 0xEC, 0xF8));
        draw_digit(buf, cx + 148, bar_y + 24, 10, clock % 10U, rgb(0xE0, 0xEC, 0xF8));
    }

    /* Moving cursor with safe positive modulo bounds for small modes. */
    uint32_t cx_base = width > 600 ? 300 : (width / 4);
    uint32_t cx_range = width > 600 ? (width - 600) : 1;
    uint32_t cy_base = height > 900 ? 400 : (height / 4);
    uint32_t cy_range = height > 900 ? (height - 900) : 1;
    uint32_t cursor_x = cx_base + ((frame * 23U) % cx_range);
    uint32_t cursor_y = cy_base + ((frame * 13U) % cy_range);
    fill_rect(buf, cursor_x, cursor_y, 10, 34, rgb(0xF8, 0xF8, 0xF8));
    fill_rect(buf, cursor_x, cursor_y, 26, 8, rgb(0xF8, 0xF8, 0xF8));

    __sync_synchronize();
}

static int dump_frame(struct drm_present_buffer *buf, const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    size_t bytes = (size_t)buf->pitch * buf->height;
    const unsigned char *p = buf->map;
    while (bytes > 0) {
        ssize_t wrote = write(fd, p, bytes);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) { close(fd); return -1; }
        p += wrote;
        bytes -= (size_t)wrote;
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 180;
    if (frames < 1 || frames > 3600) frames = 180;
    const char *dump_dir = argc > 2 ? argv[2] : "/tmp";
    char dump0[256], dumplast[256];
    snprintf(dump0, sizeof(dump0), "%s/sw-desktop-frame0.bgrx", dump_dir);
    snprintf(dumplast, sizeof(dumplast), "%s/sw-desktop-last.bgrx", dump_dir);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    struct drm_present *present = NULL;
    if (drm_present_open(&present, "/dev/dri/card0") < 0) {
        fprintf(stderr, "SW_DESKTOP_OPEN_FAIL errno=%d err=%s\n", errno, strerror(errno));
        return 1;
    }
    printf("SW_DESKTOP_OPEN %ux%u\n", drm_present_width(present), drm_present_height(present));

    struct drm_present_buffer *buffers[3] = { NULL, NULL, NULL };
    for (size_t i = 0; i < 3; i++) {
        if (drm_present_alloc(present, 0, 0, DRM_FORMAT_XRGB8888, &buffers[i]) < 0) {
            fprintf(stderr, "SW_DESKTOP_ALLOC_FAIL i=%zu errno=%d err=%s\n",
                    i, errno, strerror(errno));
            drm_present_close(present);
            return 1;
        }
    }
    printf("SW_DESKTOP_BEGIN %ux%u buffers=3 frames=%d\n",
           drm_present_width(present), drm_present_height(present), frames);
    fflush(stdout);

    int completed = 0;
    for (int frame = 0; frame < frames && !stop_requested; frame++) {
        struct drm_present_buffer *buf = buffers[(size_t)frame % 3U];
        draw_frame(buf, (uint32_t)frame);
        if (frame == 0 && dump_frame(buf, dump0) == 0)
            printf("SW_DESKTOP_DUMP frame=0 path=%s\n", dump0);
        if (drm_present_submit(present, buf) < 0) {
            fprintf(stderr, "SW_DESKTOP_SUBMIT_FAIL frame=%d errno=%d err=%s\n",
                    frame, errno, strerror(errno));
            drm_present_close(present);
            return 1;
        }
        completed++;
        if ((frame % 30) == 0) {
            printf("SW_DESKTOP_FRAME frame=%d completed=%d\n", frame, completed);
            fflush(stdout);
        }
    }

    if (completed > 1) {
        struct drm_present_buffer *last = buffers[(size_t)(completed - 1) % 3U];
        draw_frame(last, (uint32_t)(completed - 1));
        if (dump_frame(last, dumplast) == 0)
            printf("SW_DESKTOP_DUMP frame=%d path=%s\n", completed - 1, dumplast);
    }

    uint32_t restore_w = drm_present_width(present);
    uint32_t restore_h = drm_present_height(present);
    drm_present_close(present); /* restores original fb/mode */
    printf("SW_DESKTOP_%s completed=%d restore=%ux%u\n",
           stop_requested ? "INTERRUPTED" : "PASS", completed,
           restore_w, restore_h);
    fflush(stdout);
    return stop_requested ? 1 : 0;
}
