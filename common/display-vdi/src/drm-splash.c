// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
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

static volatile sig_atomic_t stop_requested;
static int g_fd = -1;
static int g_master;
static int g_changed;
static uint32_t g_crtc;
static uint32_t g_original_fb;
static uint32_t g_original_x;
static uint32_t g_original_y;
static struct drm_mode_modeinfo g_original_mode;
static uint32_t *g_connectors;
static uint32_t g_connector_count;
static uint32_t g_dumb;
static uint32_t g_fb;
static unsigned char *g_map;
static size_t g_map_size;

static void on_signal(int signo)
{
    (void)signo;
    stop_requested = 1;
}

static int xioctl(int fd, unsigned long request, void *arg)
{
    int rc;
    do {
        rc = ioctl(fd, request, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

#define DRM_QUERY_MAX_RETRIES 5

static void free_resources(struct drm_mode_card_res *res);
static void free_connector(struct drm_mode_get_connector *conn);

static struct drm_mode_card_res get_resources(void)
{
    struct drm_mode_card_res res;
    for (int attempt = 0; attempt < DRM_QUERY_MAX_RETRIES; attempt++) {
        memset(&res, 0, sizeof(res));
        if (xioctl(g_fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0 &&
            errno != EFAULT && errno != ENOSPC) {
            fprintf(stderr, "GETRESOURCES counts: %s\n", strerror(errno));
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
            fprintf(stderr, "calloc resources failed\n");
            free_resources(&res);
            return res;
        }
        if (xioctl(g_fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
            free_resources(&res);
            if (errno == EFAULT || errno == ENOSPC) continue;
            fprintf(stderr, "GETRESOURCES ids: %s\n", strerror(errno));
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
    fprintf(stderr, "GETRESOURCES retry limit reached\n");
    memset(&res, 0, sizeof(res));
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

static struct drm_mode_get_connector get_connector(uint32_t id)
{
    struct drm_mode_get_connector conn;
    for (int attempt = 0; attempt < DRM_QUERY_MAX_RETRIES; attempt++) {
        memset(&conn, 0, sizeof(conn));
        conn.connector_id = id;
        if (xioctl(g_fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0 &&
            errno != EFAULT && errno != ENOSPC) {
            fprintf(stderr, "GETCONNECTOR counts: %s\n", strerror(errno));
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
            fprintf(stderr, "calloc connector failed\n");
            free_connector(&conn);
            return conn;
        }
        if (xioctl(g_fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) {
            free_connector(&conn);
            if (errno == EFAULT || errno == ENOSPC) continue;
            fprintf(stderr, "GETCONNECTOR data: %s\n", strerror(errno));
            return conn;
        }
        if (conn.count_modes <= alloc_modes &&
            conn.count_props <= alloc_props &&
            conn.count_encoders <= alloc_encoders) {
            return conn;
        }
        free_connector(&conn);
    }
    fprintf(stderr, "GETCONNECTOR retry limit reached\n");
    memset(&conn, 0, sizeof(conn));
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

static uint32_t find_active(uint32_t *primary)
{
    struct drm_mode_card_res res = get_resources();
    if (!res.connector_id_ptr || res.count_connectors == 0) {
        free_resources(&res);
        return 0;
    }
    uint32_t *ids = (uint32_t *)(uintptr_t)res.connector_id_ptr;
    uint32_t crtc_id = 0;
    g_connectors = calloc(res.count_connectors, sizeof(uint32_t));
    if (!g_connectors) {
        free_resources(&res);
        return 0;
    }
    for (uint32_t i = 0; i < res.count_connectors; i++) {
        struct drm_mode_get_connector conn = get_connector(ids[i]);
        if (conn.connection != DRM_MODE_CONNECTED || !conn.encoder_id) {
            free_connector(&conn);
            continue;
        }
        struct drm_mode_get_encoder enc;
        memset(&enc, 0, sizeof(enc));
        enc.encoder_id = conn.encoder_id;
        if (xioctl(g_fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0 && enc.crtc_id) {
            struct drm_mode_crtc crtc;
            memset(&crtc, 0, sizeof(crtc));
            crtc.crtc_id = enc.crtc_id;
            if (xioctl(g_fd, DRM_IOCTL_MODE_GETCRTC, &crtc) == 0 && crtc.mode_valid) {
                g_crtc = crtc.crtc_id;
                g_original_fb = crtc.fb_id;
                g_original_mode = crtc.mode;
                g_original_x = crtc.x;
                g_original_y = crtc.y;
                *primary = ids[i];
                crtc_id = g_crtc;
            }
        }
        if (crtc_id && enc.crtc_id == crtc_id) g_connectors[g_connector_count++] = ids[i];
        free_connector(&conn);
        if (crtc_id) break;
    }
    if (crtc_id && g_connector_count == 0) {
        g_connectors[0] = *primary;
        g_connector_count = 1;
    }
    free_resources(&res);
    return crtc_id;
}

static int set_crtc(uint32_t fb)
{
    struct drm_mode_crtc crtc;
    memset(&crtc, 0, sizeof(crtc));
    crtc.set_connectors_ptr = (uint64_t)(uintptr_t)g_connectors;
    crtc.count_connectors = g_connector_count;
    crtc.crtc_id = g_crtc;
    crtc.fb_id = fb;
    crtc.x = g_original_x;
    crtc.y = g_original_y;
    crtc.mode_valid = 1;
    crtc.mode = g_original_mode;
    return xioctl(g_fd, DRM_IOCTL_MODE_SETCRTC, &crtc);
}

static void cleanup(void)
{
    if (g_changed) {
        if (set_crtc(g_original_fb) == 0) {
            puts("DRM_SPLASH_RESTORED");
            g_changed = 0;
        } else {
            printf("DRM_SPLASH_RESTORE_FAIL=%s\n", strerror(errno));
        }
    }
    if (!g_changed && g_fb) {
        uint32_t fb = g_fb;
        if (xioctl(g_fd, DRM_IOCTL_MODE_RMFB, &fb) < 0)
            printf("DRM_SPLASH_RMFB_WARN=%s\n", strerror(errno));
        g_fb = 0;
    }
    if (g_map) {
        munmap(g_map, g_map_size);
        g_map = NULL;
    }
    if (!g_changed && g_dumb) {
        struct drm_mode_destroy_dumb dumb = { .handle = g_dumb };
        if (xioctl(g_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dumb) < 0)
            printf("DRM_SPLASH_DESTROY_DUMB_WARN=%s\n", strerror(errno));
        g_dumb = 0;
    }
    if (g_master) {
        if (xioctl(g_fd, DRM_IOCTL_DROP_MASTER, NULL) < 0)
            printf("DRM_SPLASH_DROP_MASTER_WARN=%s\n", strerror(errno));
        g_master = 0;
    }
    free(g_connectors);
    g_connectors = NULL;
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
}

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "/data/splash-2880x1920.xrgb";
    int hold_seconds = argc > 2 ? atoi(argv[2]) : 90;
    if (hold_seconds < 1 || hold_seconds > 600) hold_seconds = 90;

    g_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (g_fd < 0) {
        fprintf(stderr, "open card0: %s\n", strerror(errno));
        return 1;
    }
    uint32_t primary = 0;
    if (!find_active(&primary)) {
        fprintf(stderr, "no active connected CRTC\n");
        cleanup();
        return 1;
    }
    printf("DRM_SPLASH_BEGIN crtc=%u original_fb=%u mode=%s %ux%u@%d hold=%d\n",
           g_crtc, g_original_fb, g_original_mode.name,
           g_original_mode.hdisplay, g_original_mode.vdisplay,
           g_original_mode.vrefresh, hold_seconds);

    int input = open(path, O_RDONLY | O_CLOEXEC);
    if (input < 0) {
        fprintf(stderr, "open splash: %s\n", strerror(errno));
        cleanup();
        return 1;
    }
    struct drm_mode_create_dumb dumb;
    memset(&dumb, 0, sizeof(dumb));
    dumb.width = g_original_mode.hdisplay;
    dumb.height = g_original_mode.vdisplay;
    dumb.bpp = 32;
    if (xioctl(g_fd, DRM_IOCTL_MODE_CREATE_DUMB, &dumb) < 0) {
        fprintf(stderr, "CREATE_DUMB: %s\n", strerror(errno));
        close(input);
        cleanup();
        return 1;
    }
    g_dumb = dumb.handle;
    g_map_size = dumb.size;
    struct drm_mode_map_dumb map;
    memset(&map, 0, sizeof(map));
    map.handle = dumb.handle;
    if (xioctl(g_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
        fprintf(stderr, "MAP_DUMB: %s\n", strerror(errno));
        close(input);
        cleanup();
        return 1;
    }
    g_map = mmap(NULL, g_map_size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, (off_t)map.offset);
    if (g_map == MAP_FAILED) {
        g_map = NULL;
        fprintf(stderr, "mmap dumb: %s\n", strerror(errno));
        close(input);
        cleanup();
        return 1;
    }
    size_t need = (size_t)dumb.width * dumb.height * 4U;
    if (need > g_map_size || dumb.pitch != dumb.width * 4U) {
        fprintf(stderr, "unsupported splash geometry need=%zu map=%zu pitch=%u\n",
                need, g_map_size, dumb.pitch);
        close(input);
        cleanup();
        return 1;
    }
    size_t done = 0;
    while (done < need) {
        ssize_t got = read(input, g_map + done, need - done);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) {
            fprintf(stderr, "read splash at %zu: %s\n", done, got < 0 ? strerror(errno) : "short file");
            close(input);
            cleanup();
            return 1;
        }
        done += (size_t)got;
    }
    close(input);
    __sync_synchronize();

    struct drm_mode_fb_cmd2 fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = dumb.width;
    fb.height = dumb.height;
    fb.pixel_format = DRM_FORMAT_XRGB8888;
    fb.handles[0] = dumb.handle;
    fb.pitches[0] = dumb.pitch;
    if (xioctl(g_fd, DRM_IOCTL_MODE_ADDFB2, &fb) < 0) {
        fprintf(stderr, "ADDFB2: %s\n", strerror(errno));
        cleanup();
        return 1;
    }
    g_fb = fb.fb_id;

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    if (xioctl(g_fd, DRM_IOCTL_SET_MASTER, NULL) < 0) {
        fprintf(stderr, "SET_MASTER: %s\n", strerror(errno));
        cleanup();
        return 1;
    }
    g_master = 1;
    if (set_crtc(g_fb) < 0) {
        fprintf(stderr, "SETCRTC splash: %s\n", strerror(errno));
        cleanup();
        return 1;
    }
    g_changed = 1;
    printf("DRM_SPLASH_SHOWN fb=%u bytes=%zu hold=%d\n", g_fb, need, hold_seconds);
    fflush(stdout);

    struct timespec start;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (!stop_requested) {
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        int64_t elapsed = (int64_t)(now.tv_sec - start.tv_sec);
        if (elapsed >= hold_seconds) break;
        struct timespec delay = { .tv_sec = 1, .tv_nsec = 0 };
        nanosleep(&delay, NULL);
    }
    cleanup();
    puts("DRM_SPLASH_END");
    return 0;
}
