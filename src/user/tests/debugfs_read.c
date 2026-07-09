// Copyright (c) 2026 fiatsoft.com.
// SPDX-License-Identifier: GPL-2.0-only

#define _GNU_SOURCE
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <libgen.h>

#define LOG_PREFIX "debugfs_read"

#include "helpers.h"
#include "ringbuf_abi.h"

#define BUF_SIZ         65536
#define ADDING_DEFAULT  64

static int verbose = 0;

uint64_t get_avail(int dev_fd, struct rbuf_info *info_out)
{
    struct rbuf_info info;

    if (ioctl(dev_fd, RBUF_IOC_INFO, &info) < 0)
        return 0;

    if (info.head < info.tail)
        return 0;

    uint64_t avail = info.head - info.tail;

    if (avail > info.cap)
        avail = info.cap;

    if (info_out)
        *info_out = info;

    return avail;
}

static size_t min_size(size_t a, size_t b)
{
    return (a < b) ? a : b;
}

static void print_line(void)
{
    LOG("======================\n");
}

static ssize_t read_all(int fd, uint8_t *buf, size_t cap)
{
    size_t total = 0;

    while (total < cap) {
        ssize_t n = read(fd, buf + total, cap - total);
        if (n < 0)
            return -1;
        if (n == 0)
            break;
        total += (size_t)n;
    }

    return (ssize_t)total;
}

static void dump_hex(const char *label, const uint8_t *buf, size_t len)
{
    if (!verbose)
        return;

    LOG("=== %s (%zu bytes) ===\n", label, len);

    for (size_t i = 0; i < len; i += 16) {
        LOG("%04zx  ", i);

        for (size_t j = 0; j < 16; j++) {
            if (i + j < len)
                printf("%02x ", buf[i + j]);
            else
                printf("   ");
        }

        printf(" |");

        for (size_t j = 0; j < 16 && (i + j) < len; j++) {
            unsigned char c = buf[i + j];
            putchar(isprint(c) ? c : '.');
        }

        printf("|\n");
    }

    LOG("\n");
}

static void die_open_path(const char *what, const char *path)
{
    ERR("%s: open(%s) failed: ", what, path);
    perror("");
    exit(EXIT_FAILURE);
}

static int reopen_ro_fd(int old_fd, const char *path)
{
    if (old_fd >= 0)
        close(old_fd);

    int fd = open(path, O_RDONLY);
    if (fd < 0)
        die_open_path("reopen_ro_fd", path);

    return fd;
}

static void refresh_projections(int *tap_fd, int *dump_fd,
                                const char *tap_path,
                                const char *dump_path)
{
    if (tap_fd)
        *tap_fd = reopen_ro_fd(*tap_fd, tap_path);
    if (dump_fd)
        *dump_fd = reopen_ro_fd(*dump_fd, dump_path);
}

static void run_producer(const char *dev_path, size_t bytes, bool verbose_run)
{
    char bytes_str[32];
    snprintf(bytes_str, sizeof(bytes_str), "%zu", bytes);

    char *argv[] = {
        "./build/user/tests/monotonic_stream_producer",
        "--dev", (char *)dev_path,
        "--bytes", bytes_str,
        NULL
    };

    spawn_and_wait(argv, verbose_run);
}

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  sudo %s --dev-name PATH [options]\n", prog);
    printf("\n");
    printf("Required:\n");
    printf("  --dev-name NAME          ring device (name, device-name only), not full-path\n");
    printf("\n");
    printf("Options:\n");
    printf("  --verbose                print status and hex dumps\n");
    printf("\n");
    printf("Example:\n");
    printf("  %s --dev-name ringbuf_device0 --verbose\n", prog);
    printf("\n");
    printf("Remarks:\n");
    printf("  * Requires elevation.\n");
    printf("  * Assumes no concurrent writers (test is not synchronized).\n");
    printf("\n");
}

int main(int argc, char **argv)
{
    char dev_path[PATH_MAX];
    char tap_path[PATH_MAX];
    char dump_path[PATH_MAX];

    const char *dev = NULL;
    const char *tap = NULL;
    const char *dump = NULL;

    static struct option opts[] = {
        {"dev-name", required_argument, 0, 'd'},
        {"verbose",  no_argument,       0, 'v'},
        {"help",     no_argument,       0, 'h'},
        {0, 0, 0, 0}
    };

    int c;
    while ((c = getopt_long(argc, argv, "d:vh", opts, NULL)) != -1) {
        switch (c) {
        case 'd':
            dev = optarg;
            tap = dump = dev;
            break;
        case 'v':
            verbose = 1;
            break;
        case 'h':
            usage(argv[0]);
            return 0;
        default:
            fprintf(stderr, 
                "usage: %s --dev-name PATH [--verbose]\n"
                "       %s --help\n",
                argv[0], argv[0]);
            return 2;
        }
    }

    if (!dev) {
        usage(argv[0]);
        DIE_C("--dev-name required", 2);
    }

    if(!normalize_dev(dev_path, sizeof(dev_path), dev)) {
        ERR("invalid --dev-name '%s'\n", dev);
        DIE_EC("normalize_dev", EINVAL, 2);
    }

    if(!normalize_tap(tap_path, sizeof(tap_path), tap)) {
        ERR("invalid --dev-name '%s'\n", tap);
        DIE_EC("normalize_tap", EINVAL, 2);
    }

    if(!normalize_dump(dump_path, sizeof(dump_path), dump)) {
        ERR("invalid --dev-name '%s'\n", dump);
        DIE_EC("normalize_dump", EINVAL, 2);
    }

    LOG("[SETUP] open files, form estimates, produce test data\n");
    LOG("-----------------------------------------------------\n");

    int dev_fd  = open(dev_path, O_RDONLY);
    int tap_fd  = open(tap_path, O_RDONLY);
    int dump_fd = open(dump_path, O_RDONLY);

    assert(dev_fd >= 0);
    assert(tap_fd >= 0);
    assert(dump_fd >= 0);
    
    if (ioctl(dev_fd, RBUF_IOC_CLAIM) != 0) {
        close(dev_fd);
        die_c("ioctl(CLAIM)",1);
    }

    struct rbuf_info info;
    uint64_t avail_u64 = get_avail(dev_fd, &info);
    size_t avail = (size_t)avail_u64;
    size_t adding = ADDING_DEFAULT;

    LOG("precondition: no concurrent writers (test is not synchronized)\n");
    LOG("state: head=%" PRIu64 " tail=%" PRIu64 " used=%" PRIu64 " cap=%" PRIu64 "\n",
           info.head, info.tail, avail_u64, info.cap);
    print_line();

    if (ioctl(dev_fd, RBUF_IOC_INFO, &info) != 0) {
        DIE("ioctl(INFO)");
    }

    uint8_t *buf1 = malloc(info.cap);
    uint8_t* buf2 = malloc(info.cap);
    if (!buf1 || !buf2) {
        DIE("malloc");
    }

    /*
     * TEST 1 —  view existing data
     */
    LOG("[TEST 1: view existing data] views gets expected size per ioctl-info\n");
    LOG("-----------------------------------------------------\n");
    LOG("expectation: tap should read %zu bytes\n", avail);
    ssize_t tap_n = read_all(tap_fd, buf1, info.cap);
    LOG("action: tap read %zd bytes\n", tap_n);
    assert(tap_n >= 0);
    assert((size_t)tap_n == avail);
    LOG("expectation: tap should read EOF (zero bytes)\n");
    ssize_t tap_n2 = read(tap_fd, buf1, info.cap);
    if (verbose)
        LOG("state: tap second read %zd\n", tap_n2);
    assert(tap_n2 == 0);

    size_t expected_dump = (size_t)min_size((size_t)info.head, (size_t)info.cap);
    LOG("expectation: dump should read %zu bytes\n", expected_dump);
    ssize_t dump_n = read_all(dump_fd, buf1, info.cap);
    LOG("action: dump read %zd bytes\n", dump_n);
    assert(dump_n >= 0);
    assert((size_t)dump_n == expected_dump);
    LOG("expectation: dump should read EOF (zero bytes)\n");
    ssize_t dump_n2 = read(dump_fd, buf1, info.cap);
    if (verbose)
        LOG("state: dump second read %zd\n", dump_n2);
    assert(dump_n2 == 0);

    LOG("RESULT: PASS\n");
    print_line();

    /*
     * TEST 2 — tap snapshot semantics
     */
    LOG("[TEST 2: snapshot semantics] tap won't see new writes\n");
    LOG("-----------------------------------------------------\n");
    LOG("setup: re-setting tap-read cursor.\n");
    lseek(tap_fd, 0, SEEK_SET);

    if (verbose)
        LOG("action: producing %zu bytes...\n", adding);

    run_producer(dev_path, adding, verbose);
    LOG("action: produced %zu bytes.\n", adding);

    LOG("expectation: tap should still read %zu bytes\n", avail);
    ssize_t tap_old_n = read(tap_fd, buf1, info.cap);
    LOG("state: tap read %zd bytes\n", tap_old_n);
    assert(tap_old_n >= 0);
    assert((size_t)tap_old_n == avail);

    LOG("action: re-open tap FD\n");
    tap_fd = reopen_ro_fd(tap_fd, tap_path);
    uint64_t avail_new_u64 = get_avail(dev_fd, &info);
    size_t avail_new = (size_t)avail_new_u64;

    LOG("state: head=%" PRIu64 " tail=%" PRIu64 " used=%" PRIu64 " cap=%" PRIu64 "\n",
           info.head, info.tail, avail_new_u64, info.cap);
    LOG("expectation: %s should have %zu unread bytes per ioctl, greater than older reading\n",
           dev_path, avail_new);
    LOG("state: avail_new > avail: %zu > %zu\n", avail_new, avail);
    assert(avail_new > avail);

    LOG("expectation: tap should read %zu bytes\n", avail_new);
    ssize_t tap_new_n = read(tap_fd, buf1, info.cap);
    LOG("state: tap read %zd bytes\n", tap_new_n);
    assert(tap_new_n > tap_old_n);
    assert((size_t)tap_new_n == avail_new);

    LOG("RESULT: PASS\n");
    print_line();
    
    /*
     * TEST 3 — tap idempotence
     */
    LOG("[TEST 3: idempotent reads] is /tap data stable across reads?\n");
    LOG("-----------------------------------------------------\n");
    avail = avail_new;

    LOG("setup: re-setting tap-read cursor.\n");
    lseek(tap_fd, 0, SEEK_SET);
    LOG("expectation: tap should read %zu bytes\n", avail);
    ssize_t t1 = read(tap_fd, buf1, info.cap);
    LOG("action: tap read %zd bytes\n", t1);

    LOG("setup: re-setting tap-read cursor.\n");
    lseek(tap_fd, 0, SEEK_SET);
    LOG("expectation: tap should read %zu bytes again\n", avail);
    ssize_t t2 = read(tap_fd, buf2, info.cap);
    LOG("action: tap read %zd bytes again\n", t2);

    if (verbose)
        LOG("state: length: read1=%zd, read2=%zd\n", t1, t2);

    assert(t1 == t2);
    assert(memcmp(buf1, buf2, (size_t)t1) == 0);
    LOG("state: both reads have the same contents, byte-wise\n");

    LOG("action: re-open tap FD, re-run test\n");
    tap_fd = reopen_ro_fd(tap_fd, tap_path);
    LOG("expectation: tap should read %zu bytes\n", avail);
    t1 = read(tap_fd, buf1, info.cap);
    LOG("action: tap read %zd bytes\n", t1);

    LOG("setup: re-setting tap-read cursor.\n");
    lseek(tap_fd, 0, SEEK_SET);
    LOG("expectation: tap should read %zu bytes again\n", avail);
    t2 = read(tap_fd, buf2, info.cap);
    LOG("action: tap read %zd bytes again\n", t2);

    if (verbose)
        LOG("state: length: read1=%zd, read2=%zd\n", t1, t2);

    assert(t1 == t2);
    assert(memcmp(buf1, buf2, (size_t)t1) == 0);
    LOG("state: both reads have the same contents, byte-wise\n");
    
    
    LOG("RESULT: PASS\n");
    print_line();

    /*
     * TEST 4 — dump contains tap window
     */
    LOG("[TEST 4: superset property] Is /dump a superset of (contains) /tap?\n");
    LOG("-----------------------------------------------------\n");
    LOG("setup: re-opening dump-reader, re-setting tap-read cursor.\n");
    dump_fd = reopen_ro_fd(dump_fd, tap_path);
    // lseek(dump_fd, 0, SEEK_SET);
    lseek(tap_fd, 0, SEEK_SET);

    avail_u64 = get_avail(dev_fd, &info);
    avail = (size_t)avail_u64;

    LOG("state: head=%" PRIu64 " tail=%" PRIu64 " avail=%" PRIu64 " cap=%" PRIu64 "\n",
           info.head, info.tail, avail_u64, info.cap);
    LOG("expectation: tap should read %zu bytes, dump %zu bytes\n",
           avail, (size_t)min_size((size_t)info.head, (size_t)info.cap));

    tap_n = read(tap_fd, buf2, info.cap);
    dump_n = read_all(dump_fd, buf1, info.cap);
    LOG("action: tap read %zd, dump read %zd\n", tap_n, dump_n);

    LOG("expectation: dump has the same contents as tap byte-wise, appended and possibly wrapped\n");
    if (verbose) {
        LOG("state: for visual validation\n");
        dump_hex(dump_path, buf1, (size_t)dump_n);
        dump_hex(tap_path, buf2, (size_t)tap_n);
    }
    
    bool found = false;
    for (size_t i = 0; i + (size_t)tap_n <= (size_t)dump_n; i++) {
        if (memcmp(buf1 + i, buf2, (size_t)tap_n) == 0) {
            found = true;
            break;
        }
    }
    if (!found)
        LOG("state: superset property: VIOLATED\n");
    assert(found);

    LOG("RESULT: PASS\n");
    print_line();

    /*
     * TEST 5 — writer interaction
     */
    LOG("[TEST 5: writer interaction] is added data visible?\n");
    LOG("-----------------------------------------------------\n");
    LOG("setup: re-setting tap-read cursor.\n");
    lseek(tap_fd, 0, SEEK_SET);

    if (verbose)
        LOG("action: producing %zu bytes...\n", adding);
    run_producer(dev_path, adding, verbose);
    LOG("action: produced %zu bytes.\n", adding);

    LOG("expectation: tap should read %zd bytes on old FD\n", tap_n);
    ssize_t tap_old_after_write = read(tap_fd, buf1, info.cap);
    LOG("tap read: %zd bytes\n", tap_old_after_write);
    assert(tap_old_after_write >= 0);
    assert(tap_old_after_write == tap_n);

    LOG("action: re-opening /tap FD\n");
    tap_fd = reopen_ro_fd(tap_fd, tap_path);

    LOG("expectation: tap should read %zd bytes on new FD\n", tap_n + (ssize_t)adding);
    ssize_t tap_new_after_write = read(tap_fd, buf1, info.cap);
    LOG("tap read: %zd bytes\n", tap_new_after_write);
    assert(tap_new_after_write == tap_n + (ssize_t)adding);

    LOG("RESULT: PASS\n");
    print_line();

    /*
     * TEST 6 — drain interaction
     */
    LOG("[TEST 6: drain interaction] do views function correctly post drain?\n");
    LOG("-----------------------------------------------------\n");
    if (verbose)
        LOG("setup: draining ringbuf-device...\n");

    // spawn_and_wait(reader_duration, verbose);
    if (ioctl(dev_fd, RBUF_IOC_FLUSH) != 0) {
        close(dev_fd);
        DIE_C("ioctl(FLUSH)", 1);
    }

    LOG("setup: drained ringbuf-device.\n");
    run_producer(dev_path, adding, verbose);
    LOG("setup: produced %zu bytes\n", adding);
    avail_u64 = get_avail(dev_fd, &info);
    avail = (size_t)avail_u64;
    LOG("state: head=%" PRIu64 " tail=%" PRIu64 " used=%" PRIu64 " cap=%" PRIu64 "\n",
           info.head, info.tail, avail_u64, info.cap);
           
    LOG("action: read tap\n");
    LOG("expectation: tap should read %zu bytes\n", adding);

    refresh_projections(&tap_fd, &dump_fd, tap_path, dump_path);
    tap_n = read_all(tap_fd, buf1, info.cap);
    LOG("tap read: %zd bytes\n", tap_n);
    assert(tap_n >= 0);
    assert(tap_n == (ssize_t)adding);
    expected_dump = (size_t)min_size((size_t)info.head, (size_t)info.cap);
    LOG("expectation: dump should read %zu bytes\n", expected_dump);
    dump_n = read_all(dump_fd, buf1, info.cap);
    LOG("dump read: %zd bytes\n", dump_n);
    assert(dump_n >= 0);
    assert(dump_n == (ssize_t)expected_dump);

    LOG("action: drain again, prove accumulation in /dump\n");
    // spawn_and_wait(reader_duration, verbose);
    if (ioctl(dev_fd, RBUF_IOC_FLUSH) != 0) {
        close(dev_fd);
        DIE_C("ioctl(FLUSH)", 1);
    }
    run_producer(dev_path, adding, verbose);
    refresh_projections(&tap_fd, &dump_fd, tap_path, dump_path);
    avail_u64 = get_avail(dev_fd, &info);
    avail = (size_t)avail_u64;
    expected_dump = (size_t)min_size((size_t)info.head, (size_t)info.cap);
    assert(avail == adding);
    LOG("action: read views\n");
    LOG("expectation: tap should read %zu bytes\n", adding);
    tap_n = read_all(tap_fd, buf1, info.cap);
    LOG("tap read: %zd bytes\n", tap_n);
    assert(tap_n >= 0);
    assert(tap_n == (ssize_t)adding);
    LOG("expectation: dump should read %zu bytes\n", expected_dump);
    dump_n = read_all(dump_fd, buf1, info.cap);
    LOG("dump read: %zd bytes\n", dump_n);
    assert(dump_n >= 0);
    assert(dump_n == (ssize_t) (expected_dump));

    LOG("RESULT: PASS\n");
    print_line();

    close(dev_fd);
    close(tap_fd);
    close(dump_fd);

    free(buf1);
    free(buf2);

    LOG("ALL DEBUGFS TESTS PASS\n");
    return 0;
}
