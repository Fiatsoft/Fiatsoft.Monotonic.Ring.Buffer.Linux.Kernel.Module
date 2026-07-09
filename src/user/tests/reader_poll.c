// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/poll.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <getopt.h>
#include <sys/ioctl.h>
#include <sys/wait.h>

#define LOG_PREFIX "reader_poll"

#include "helpers.h"
#include "ringbuf_abi.h"

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  %s --dev PATH [options]\n", prog);
    printf("\n");
    printf("Required:\n");
    printf("  --dev PATH          ring device (name, dev-name or full-path)\n");
    printf("\n");
    printf("Options:\n");
    printf("  --duration SECONDS  test duration (default 5)\n");
    printf("\n");
    printf("Examples:\n");
    printf("  %s --dev /dev/ringbuf_device0\n", prog);
    printf("  %s --dev ringbuf_device1\n", prog);
    printf("  %s --dev device2\n", prog);
} 

int main(int argc, char **argv) {
    int duration = -1;
    char dev_path[PATH_MAX];
    const char *dev = NULL;
    static struct option opts[] = {
        {"dev",      required_argument, 0, 'd'},
        {"duration", required_argument, 0, 's'},
        {"help",     no_argument,       0, 'v'},
        {0,0,0,0}
    };

    int c;
    while ((c = getopt_long(argc, argv, "d:s:h", opts, NULL)) != -1) {
        switch (c) {
            case 'd': dev = optarg; break;
            case 's': duration = atoi(optarg); break;
            case 'h': usage(argv[0]); return 0;
            default:
                fprintf(stderr, 
                    "usage: %s --dev PATH\n"
                    "       %s --help\n",
                    argv[0], argv[0]);
                return 2;
        }
    }
    if (!dev) {
        usage(argv[0]);
        DIE_EC("--dev required", EINVAL, 2);
    }

    if(!normalize_dev(dev_path, sizeof(dev_path), dev)) {
        ERR("--dev '%s' not found\n", dev);
        DIE_EC("invalid --dev parameter", EINVAL, 2);
    }

    int fd = open(dev_path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        handle_failed_ringbuf_dev_open(dev_path, errno);
        DIE_EC("open", errno, 1);
    }

    if (ioctl(fd, RBUF_IOC_CLAIM) != 0) {
        close(fd);
        DIE("ioctl(CLAIM)");
    }

    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = POLLIN;

    LOG("Polling /dev/ringbuf (non-blocking open, poll will block)...\n");

    if (duration > 0) 
        alarm(duration);

    while (1) {
        int ret;
        do {
            ret = poll(&pfd, 1, -1);
        } while (ret < 0 && errno == EINTR);

        if (ret < 0) {
            close(fd);
            DIE("poll");
        }

        if (pfd.revents & POLLERR) {
            ERR("device removed (POLLERR)\n");
            break;
        }

        if (pfd.revents & (POLLHUP | POLLNVAL)) {
            ERR("poll: revents=0x%x\n", pfd.revents);
            break;
        }

        if (pfd.revents & POLLIN) {
            char buf[256];
            ssize_t n;

            do {
                n = read(fd, buf, sizeof(buf)-1);
            } while (n < 0 && errno == EINTR);

            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    /* nothing now — continue polling */
                    continue;
                }
                perror("read");
                break;
            } else if (n == 0) {
                /* EOF on device (unlikely) */
                ERR("read returned 0 (EOF)\n");
                break;
            }

            buf[n] = '\0';
            fwrite(buf, 1, n, stdout);
            fflush(stdout);
        }
    }

    close(fd);
    return 0;
}