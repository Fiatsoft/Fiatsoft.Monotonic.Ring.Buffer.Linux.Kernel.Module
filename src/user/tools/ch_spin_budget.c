// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#define LOG_PREFIX "ch_spin_budget"

#include "helpers.h"
#include "ringbuf_abi.h"

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  %s --dev PATH BUDGET\n", prog);
    printf("  echo BUDGET | %s --dev PATH\n", prog);
    printf("\n");
    printf("Examples:\n");
    printf("  %s --dev /dev/ringbuf_device0 12345\n", prog);
    printf("  echo 12345 | %s --dev device1\n", prog);
}

static bool parse_budget(const char *s, uint32_t *out)
{
    char *end = NULL;
    unsigned long long value;

    if (!s || !*s || !out)
        return false;

    errno = 0;
    value = strtoull(s, &end, 10);

    if (errno != 0 ||
        !end ||
        *end != '\0' ||
        value > UINT32_MAX) {
        return false;
    }

    *out = (uint32_t)value;
    return true;
}

int main(int argc, char **argv)
{
    char dev_path[PATH_MAX];
    const char *dev = NULL;
    const char *budget_arg = NULL;

    uint32_t budget;
    int fd = -1;
    int ret = 0;

    static struct option opts[] = {
        {"dev",  required_argument, 0, 'd'},
        {"help", no_argument,       0, 'h'},
        {0, 0, 0, 0}
    };

    int c;

    while ((c = getopt_long(argc, argv, "d:h", opts, NULL)) != -1) {
        switch (c) {
        case 'd':
            dev = optarg;
            break;

        case 'h':
            usage(argv[0]);
            return 0;

        default:
            usage(argv[0]);
            return 2;
        }
    }

    if (!dev) {
        usage(argv[0]);
        return 2;
    }

    if (optind < argc)
        budget_arg = argv[optind];

    if (!budget_arg || !*budget_arg) {
        static char stdin_buf[64];
        ssize_t n;

        n = read(STDIN_FILENO, stdin_buf, sizeof(stdin_buf) - 1);

        if (n < 0) {
            perror("stdin read");
            return 1;
        }

        if (n == 0) {
            fprintf(stderr, "no spin budget provided\n");
            return 2;
        }

        stdin_buf[n] = '\0';
        trim_ws_inplace(stdin_buf);
        budget_arg = stdin_buf;
    }

    if (!normalize_dev(dev_path, sizeof(dev_path), dev)) {
        fprintf(stderr, "invalid dev: %s\n", dev);
        return 2;
    }

    if (!parse_budget(budget_arg, &budget)) {
        fprintf(stderr, "invalid spin budget: %s\n", budget_arg);
        return 2;
    }

    if (budget == 0) {
        fprintf(stderr, "invalid spin budget: zero is not permitted\n");
        return 2;
    }

    fd = open(dev_path, O_RDONLY);
    if (fd < 0) {
        handle_failed_ringbuf_dev_open(dev_path, errno);
        die_ec("open", errno, 1);
    }

    if (ioctl(fd, RBUF_IOC_CLAIM) != 0) {
        perror("ioctl(CLAIM)");
        close(fd);
        return 1;
    }

    if (ioctl(fd, RBUF_IOC_SPIN_BUDGET, &budget) != 0) {
        perror("ioctl(SPIN_BUDGET)");
        (void)ioctl(fd, RBUF_IOC_RELEASE);
        close(fd);
        return 1;
    }

    if (ioctl(fd, RBUF_IOC_RELEASE) != 0) {
        perror("ioctl(RELEASE)");
        ret = 1;
    }

    close(fd);
    return ret;
}