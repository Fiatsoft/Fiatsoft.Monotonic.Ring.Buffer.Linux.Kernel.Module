// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <errno.h>
#include <time.h>
#include <limits.h>
#include <getopt.h>

#define LOG_PREFIX "spin_policy"

#include "helpers.h"
#include "ringbuf_abi.h"

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  %s --dev PATH\n", prog);
    printf("\n");
    printf("Required:\n");
    printf("  --dev PATH          ring device (name, dev-name or full-path)\n");
    printf("\n");
    printf("Examples:\n");
    printf("  %s --dev /dev/ringbuf_device0\n", prog);
    printf("  %s --dev ringbuf_device1\n", prog);
    printf("  %s --dev device2\n", prog);
} 

int main(int argc, char **argv)
{
    char dev_path[PATH_MAX];
    const char *dev = NULL;
    int policy;
    char buf[16];
    uint64_t t0, t1;

    static struct option opts[] = {
        {"dev",  required_argument, 0, 'd'},
        {"help", no_argument,       0, 'h'},
        {0,0,0,0}
    };

    int c;
    while ((c = getopt_long(argc, argv, "d:h", opts, NULL)) != -1) {
        switch (c) {
            case 'd': dev = optarg; break;
            case 'h': usage(argv[0]); return 0;
            default:
                fprintf(stderr,
                    "usage: %s --dev-name PATH [--duration SEC] [--verbose]\n"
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

    int fd = open(dev_path, O_RDONLY);
    if (fd < 0) {
        handle_failed_ringbuf_dev_open(dev_path, errno);
        DIE_EC("open", errno, 1);
    }
    
    if (ioctl(fd, RBUF_IOC_CLAIM) != 0) {
        DIE("CLAIM");
    }

    /* -------- BUSY -------- */
    policy = RBUF_SPIN_BUSY;
    ioctl(fd, RBUF_IOC_SPIN_POLICY, &policy);

    t0 = now_ns();
    read(fd, buf, sizeof(buf));   /* empty ring */
    t1 = now_ns();

    LOG("BUSY latency: %llu ns\n",
           (unsigned long long)(t1 - t0));

    /* -------- SLEEP -------- */
    policy = RBUF_SPIN_SLEEP;
    ioctl(fd, RBUF_IOC_SPIN_POLICY, &policy);

    t0 = now_ns();
    read(fd, buf, sizeof(buf));   /* empty ring */
    t1 = now_ns();

    LOG("SLEEP latency: %llu ns\n",
           (unsigned long long)(t1 - t0));

    ioctl(fd, RBUF_IOC_RELEASE);
    close(fd);

    return 0;
}