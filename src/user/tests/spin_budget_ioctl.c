// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

/*
 * user/tests/spin_budget_ioctl.c
 *
 * Validates:
 *   - claimed reader may mutate spin_budget
 *   - RBUF_IOC_INFO reflects the new value
 *   - invalid values are rejected
 *   - invalid writes do not change the current value
 *   - an unclaimed reader cannot mutate the value
 *   - a second reader cannot mutate the value while another reader owns claim
 */

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define LOG_PREFIX "spin_budget_ioctl"

#include "helpers.h"
#include "ringbuf_abi.h"

static int get_info(int fd, struct rbuf_info *info)
{
    memset(info, 0, sizeof(*info));

    if (ioctl(fd, RBUF_IOC_INFO, info) < 0)
        return -1;

    return 0;
}

static int set_budget(int fd, uint32_t value)
{
    return ioctl(fd, RBUF_IOC_SPIN_BUDGET, &value);
}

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

    struct rbuf_info info;
    uint32_t original;
    uint32_t new_budget = 12345;
    uint32_t invalid = UINT32_MAX;

    int fd_owner = -1;
    int fd_other = -1;
    int ret = 1;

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
        DIE_EC("--dev required", EINVAL, 2);
    }

    if (!normalize_dev(dev_path, sizeof(dev_path), dev)) {
        ERR("--dev '%s' not found\n", dev);
        DIE_EC("invalid --dev parameter", EINVAL, 2);
    }

    /*
     * Owner FD.
     */
    fd_owner = open(dev_path, O_RDONLY);
    if (fd_owner < 0) {
        handle_failed_ringbuf_dev_open(dev_path, errno);
        DIE_EC("open owner fd", errno, 1);
    }

    /*
     * The device must initially be unclaimed.
     */
    if (ioctl(fd_owner, RBUF_IOC_CLAIM) < 0) {
        ERR("FAIL: RBUF_IOC_CLAIM: %s\n", strerror(errno));
        goto out;
    }

    if (get_info(fd_owner, &info) < 0) {
        ERR("FAIL: initial RBUF_IOC_INFO: %s\n", strerror(errno));
        goto release_owner;
    }

    original = info.spin_budget;

    LOG("initial spin_budget=%u\n", original);

    /*
     * Valid mutation by the claimed reader.
     */
    if (set_budget(fd_owner, new_budget) < 0) {
        ERR("FAIL: valid RBUF_IOC_SPIN_BUDGET: %s\n",
            strerror(errno));
        goto release_owner;
    }

    if (get_info(fd_owner, &info) < 0) {
        ERR("FAIL: RBUF_IOC_INFO after mutation: %s\n",
            strerror(errno));
        goto release_owner;
    }

    if (info.spin_budget != new_budget) {
        ERR("FAIL: expected spin_budget=%u, got %u\n",
            new_budget,
            info.spin_budget);
        goto release_owner;
    }

    LOG("valid mutation: PASS\n");

    /*
     * Invalid zero.
     */
    errno = 0;

    if (set_budget(fd_owner, 0) == 0) {
        ERR("FAIL: zero budget was accepted\n");
        goto release_owner;
    }

    if (errno != EINVAL && errno != ERANGE) {
        ERR("FAIL: zero budget returned unexpected errno=%d\n",
            errno);
        goto release_owner;
    }

    if (get_info(fd_owner, &info) < 0) {
        ERR("FAIL: RBUF_IOC_INFO after zero rejection: %s\n",
            strerror(errno));
        goto release_owner;
    }

    if (info.spin_budget != new_budget) {
        ERR("FAIL: rejected zero changed budget to %u\n",
            info.spin_budget);
        goto release_owner;
    }

    LOG("zero rejection: PASS\n");

    /*
     * Invalid over-limit value.
     *
     * This assumes UINT32_MAX exceeds the kernel's configured
     * public maximum.
     */
    errno = 0;

    if (set_budget(fd_owner, invalid) == 0) {
        ERR("FAIL: UINT32_MAX budget was accepted\n");
        goto release_owner;
    }

    if (errno != EINVAL && errno != ERANGE) {
        ERR("FAIL: UINT32_MAX returned unexpected errno=%d\n",
            errno);
        goto release_owner;
    }

    if (get_info(fd_owner, &info) < 0) {
        ERR("FAIL: RBUF_IOC_INFO after maximum rejection: %s\n",
            strerror(errno));
        goto release_owner;
    }

    if (info.spin_budget != new_budget) {
        ERR("FAIL: rejected UINT32_MAX changed budget to %u\n",
            info.spin_budget);
        goto release_owner;
    }

    LOG("maximum rejection: PASS\n");

    /*
     * Authorization test.
     *
     * Open a second reader FD. It is not the claimed reader.
     * It must not be able to mutate the device-wide budget.
     */
    fd_other = open(dev_path, O_RDONLY);
    if (fd_other < 0) {
        ERR("FAIL: open second reader fd: %s\n",
            strerror(errno));
        goto release_owner;
    }

    errno = 0;

    if (set_budget(fd_other, new_budget + 1) == 0) {
        ERR("FAIL: unclaimed second reader mutated spin_budget\n");
        goto out;
    }

    if (errno != EPERM) {
        ERR("FAIL: unauthorized mutation returned errno=%d, expected EPERM\n",
            errno);
        goto out;
    }

    if (get_info(fd_owner, &info) < 0) {
        ERR("FAIL: RBUF_IOC_INFO after authorization rejection: %s\n",
            strerror(errno));
        goto out;
    }

    if (info.spin_budget != new_budget) {
        ERR("FAIL: unauthorized mutation changed budget to %u\n",
            info.spin_budget);
        goto out;
    }

    LOG("authorization rejection: PASS\n");

    ret = 0;

out:
    if (fd_other >= 0)
        close(fd_other);

release_owner:
    if (fd_owner >= 0) {
        if (ioctl(fd_owner, RBUF_IOC_RELEASE) < 0 &&
            errno != EPERM) {
            ERR("RBUF_IOC_RELEASE: %s\n", strerror(errno));
            ret = 1;
        }

        close(fd_owner);
    }

    if (ret == 0)
        LOG("PASS\n");

    return ret;
}
