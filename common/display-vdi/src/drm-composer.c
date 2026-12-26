// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 PaeoniaOS Contributors

#include "drm-present.h"
#include "drm-present-protocol.h"

#include <drm/drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;
static int g_listen_fd = -1;
static struct drm_present_buffer *g_current;

static void on_signal(int signo)
{
    (void)signo;
    stop_requested = 1;
}

static int send_all(int fd, const void *data, size_t size)
{
    const unsigned char *p = data;
    while (size > 0) {
        ssize_t sent = send(fd, p, size, MSG_NOSIGNAL);
        if (sent < 0 && errno == EINTR) continue;
        if (sent <= 0) return -1;
        p += sent;
        size -= (size_t)sent;
    }
    return 0;
}

static int receive_request(int fd, struct drm_present_request *request)
{
    struct iovec iov = {
        .iov_base = request,
        .iov_len = sizeof(*request),
    };
    /* Space for multiple fds so overflow attempts are detected and closed cleanly. */
    char control[CMSG_SPACE(sizeof(int) * 8)];
    memset(control, 0, sizeof(control));
    struct msghdr message;
    memset(&message, 0, sizeof(message));
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);

    ssize_t got;
    do {
        got = recvmsg(fd, &message, MSG_CMSG_CLOEXEC);
    } while (got < 0 && errno == EINTR && !stop_requested);
    if (got < 0) return -1;

    int received_fd = -1;
    int error = (got != (ssize_t)sizeof(*request)) ||
                ((message.msg_flags & MSG_CTRUNC) != 0);
    for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(&message);
         cmsg != NULL;
         cmsg = CMSG_NXTHDR(&message, cmsg)) {
        if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS) {
            continue;
        }
        if (cmsg->cmsg_len < CMSG_LEN(0)) {
            error = 1;
            continue;
        }
        size_t payload = cmsg->cmsg_len - CMSG_LEN(0);
        if ((payload % sizeof(int)) != 0) {
            error = 1;
        }
        size_t nfds = payload / sizeof(int);
        const unsigned char *data = CMSG_DATA(cmsg);
        for (size_t i = 0; i < nfds; i++) {
            int candidate = -1;
            memcpy(&candidate, data + i * sizeof(int), sizeof(candidate));
            if (candidate < 0) {
                error = 1;
                continue;
            }
            if (received_fd >= 0 || error) {
                close(candidate);
                error = 1;
            } else {
                received_fd = candidate;
            }
        }
    }
    if (error || received_fd < 0) {
        if (received_fd >= 0) close(received_fd);
        return -1;
    }
    return received_fd;
}

static void handle_client(struct drm_present *present, int client_fd)
{
    while (!stop_requested) {
        struct drm_present_request request;
        memset(&request, 0, sizeof(request));
        int input_fd = receive_request(client_fd, &request);
        if (input_fd < 0) return;

        struct drm_present_response response;
        memset(&response, 0, sizeof(response));
        if (request.magic != L420X_DRM_PRESENT_MAGIC ||
            request.version != L420X_DRM_PRESENT_VERSION ||
            request.width == 0 || request.height == 0 || request.pitch == 0 ||
            request.fourcc != DRM_FORMAT_XRGB8888) {
            close(input_fd);
            response.status = -22;
            (void)send_all(client_fd, &response, sizeof(response));
            continue;
        }

        struct drm_present_buffer *buffer = NULL;
        int import_rc = drm_present_import_fd(present, input_fd,
                                              request.width, request.height,
                                              request.pitch, request.fourcc,
                                              &buffer);
        close(input_fd);
        if (import_rc < 0 || buffer == NULL) {
            response.status = -1;
            (void)send_all(client_fd, &response, sizeof(response));
            continue;
        }

        if (drm_present_submit(present, buffer) < 0) {
            response.status = -1;
            (void)drm_present_release(present, buffer);
            (void)send_all(client_fd, &response, sizeof(response));
            continue;
        }

        response.status = 0;
        response.fb_id = buffer->fb;
        if (g_current != NULL && g_current != buffer) {
            if (drm_present_release(present, g_current) < 0)
                fprintf(stderr, "DRM_COMPOSER_RELEASE_WARN current=%p\n", (void *)g_current);
        }
        g_current = buffer;
        printf("DRM_COMPOSER_PRESENT width=%u height=%u pitch=%u fb=%u buffers=%zu\n",
               request.width, request.height, request.pitch, buffer->fb,
               drm_present_buffer_count(present));
        fflush(stdout);
        if (send_all(client_fd, &response, sizeof(response)) < 0) return;
    }
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    struct drm_present *present = NULL;
    if (drm_present_open(&present, "/dev/dri/card0") < 0) {
        fprintf(stderr, "DRM_COMPOSER_OPEN_FAIL errno=%d err=%s\n", errno, strerror(errno));
        return 1;
    }

    g_listen_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (g_listen_fd < 0) {
        perror("socket");
        drm_present_close(present);
        return 1;
    }
    struct sockaddr_un address;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    snprintf(address.sun_path, sizeof(address.sun_path), "%s", L420X_DRM_PRESENT_SOCKET);
    unlink(address.sun_path);
    if (bind(g_listen_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind");
        close(g_listen_fd);
        g_listen_fd = -1;
        drm_present_close(present);
        return 1;
    }
    chmod(address.sun_path, 0660);
    if (listen(g_listen_fd, 8) < 0) {
        perror("listen");
        close(g_listen_fd);
        g_listen_fd = -1;
        unlink(address.sun_path);
        drm_present_close(present);
        return 1;
    }
    printf("DRM_COMPOSER_READY socket=%s %ux%u\n", address.sun_path,
           drm_present_width(present), drm_present_height(present));
    fflush(stdout);

    while (!stop_requested) {
        int client_fd = accept(g_listen_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            if (stop_requested) break;
            perror("accept");
            continue;
        }
        handle_client(present, client_fd);
        close(client_fd);
    }
    if (g_listen_fd >= 0) close(g_listen_fd);
    g_listen_fd = -1;
    unlink(address.sun_path);
    drm_present_close(present);
    puts("DRM_COMPOSER_END");
    return 0;
}
