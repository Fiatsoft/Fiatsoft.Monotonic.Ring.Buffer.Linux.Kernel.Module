// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <time.h>

#define LOG_PREFIX "monotonic_stream_producer"

#include "helpers.h"
#include "ringbuf_abi.h" 

#define BUF_SZ 4096

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  %s --dev PATH [options]\n", prog);
    printf("\n");
    printf("Required:\n");
    printf("  --dev PATH          ring device (name, dev-name or full-path)\n");
    printf("\n");
    printf("Options:\n");
    printf("  --bytes N           total bytes to produce\n");
    printf("  --pattern           emit deterministic pattern\n");
    printf("\n");
    printf("Examples:\n");
    printf("  %s --dev /dev/ringbuf_device0 --bytes 1048576 --verify\n", prog);
    printf("  %s --dev ringbuf_device1\n", prog);
    printf("  %s --dev device2\n", prog);
}

int main(int argc, char **argv) {
    char dev_path[PATH_MAX];
    const char *dev = NULL;
    size_t total = 0;
    size_t limit = 0;
    // int pattern = 0;

    static struct option opts[] = {
        {"bytes",   required_argument, 0, 'b'},
        // {"pattern", no_argument,       0, 'p'},
        {"dev",     required_argument, 0, 'd'},
        {"help",    no_argument,       0, 'h'},
        {0,0,0,0}
    };

    int c;
    while ((c = getopt_long(argc, argv, "b:pd:", opts, NULL)) != -1) {
        switch (c) {
        case 'b': {
            limit = strtoull(optarg, NULL, 10); 
            if (limit % sizeof(uint64_t) != 0) {
                fprintf(stderr,
                    "--bytes must be multiple of %zu\n",
                    sizeof(uint64_t));
                return 2;
            }
            break;
        }
        // case 'p': pattern = 1; break;
        case 'd': dev = optarg; break;
        case 'h': usage(argv[0]); return 0;
        default:
            fprintf(stderr, 
                "usage: %s --dev PATH --bytes N [--verify]\n"
                "       %s --help\n",
                argv[0], argv[0]);
            return 2;
        }
    }
    if (!dev) {
        usage(argv[0]);
        DIE_EC("--dev required", EINVAL, 2);
    }
    
    if (!limit) {
        usage(argv[0]);
        DIE_EC("--bytes required", EINVAL, 2);
    }

    if(!normalize_dev(dev_path, sizeof(dev_path), dev)) {
        ERR("--dev '%s' not found\n", dev);
        DIE_EC("invalid --dev parameter", EINVAL, 2);
    }

    int fd = open(dev_path, O_WRONLY);
    if (fd < 0) { 
        handle_failed_ringbuf_dev_open(dev_path, errno);
        DIE_EC("open", errno, 1);
    }
    
    uint64_t buf[BUF_SZ / sizeof(uint64_t)];
    uint64_t seq = 0;

    while (total < limit) {

        size_t chunk = sizeof(buf);

        if (total + chunk > limit)
            chunk = limit - total;

        /*
        * enforce uint64_t framing
        */
        chunk -= (chunk % sizeof(uint64_t));

        if (chunk == 0)
            break;

        size_t count = chunk / sizeof(uint64_t);

        for (size_t i = 0; i < count; i++)
            buf[i] = seq++;

        ssize_t n = write(fd, buf, chunk);

        if (n < 0)
            DIE("write error");

        if (n == 0)
            DIE("write returned 0");

        total += n;

        struct timespec req = {
            .tv_sec = 0,
            .tv_nsec = 1,
        };

        nanosleep(&req, NULL);
    }

    close(fd);
    LOG("DONE (%zu bytes)\n", total);
    return 0;
}
