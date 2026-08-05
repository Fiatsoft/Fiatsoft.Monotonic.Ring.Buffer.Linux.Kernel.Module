#!/usr/bin/env bash
# Copyright (c) 2026 fiatsoft.com.
# SPDX-License-Identifier: GPL-2.0-only

set -eu

SCRIPT_BASE="$(basename "$0")"
SCRIPT_BASE="${SCRIPT_BASE%.*}"

RINGBUF_NAME="${RINGBUF_NAME:-test_${SCRIPT_BASE}_$$}"
TEST_NAME="ringbuf_${RINGBUF_NAME}"
DEV_NAME="${DEV_NAME:-$TEST_NAME}"
DEV_PATH="/dev/${DEV_NAME}"

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if ROOT="$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel 2>/dev/null)"; then
    :
else
    ROOT="$SCRIPT_DIR/../../.."
    ROOT="$(cd "$ROOT" && pwd)"
fi

ADD_DEVICE="/sys/class/ringbuf/add_device"
REMOVE_DEVICE="/sys/class/ringbuf/remove_device"
CLASS_MODE="/sys/class/ringbuf/major"

# Optional load-time module parameters (example):
#   INSMOD_ARGS='num_devices=8 dev_mode=660 dev_gid=0'
INSMOD_ARGS="${INSMOD_ARGS:-}"
EXPECTED_NUM_DEVICES="${EXPECTED_NUM_DEVICES:-}"
EXPECT_DEV_MODE="${EXPECT_DEV_MODE:-660}"

# If the module is already loaded, we can still run add_device tests.
# Load-time tests (num_devices, dev_mode, dev_gid) need a reload.
MOD_WAS_LOADED=0
MODULE_LOADED_BY_US=0
CREATED_DEVICES=""

banner() {
    printf '\n========================================================\n'
    printf '== %s\n' "$1"
    printf '========================================================\n\n'
}

have_device() {
    [ -e "/dev/$1" ]
}

add_device() {
    # sysfs expects either a bare name or key=value pairs.
    # Use sudo sh -c so failures propagate cleanly.
    # sudo sh -c "printf '%s\n' '$1' > '$ADD_DEVICE'"
    printf '%s\n' "$1" | sudo tee "$ADD_DEVICE"
}

remove_device_by_name() {
    local name="$1"
    sudo sh -c "printf '%s\n' '$name' > '$REMOVE_DEVICE'" >/dev/null 2>&1 || true
}

count_ringbuf_devices() {
    ls /sys/class/ringbuf 2>/dev/null | awk '/^ringbuf/ { c++ } END { print c+0 }'
}

get_mode() {
    stat -c '%a' "/dev/$1"
}

cleanup() {
    set +e

    for dev in $CREATED_DEVICES; do
        remove_device_by_name "$dev"
    done

    if [ "$MODULE_LOADED_BY_US" -eq 1 ]; then
        sudo rmmod ringbuf >/dev/null 2>&1 || true
    fi
}

trap cleanup EXIT INT TERM

if lsmod | awk '$1 == "ringbuf" { found = 1 } END { exit !found }'; then
    MOD_WAS_LOADED=1
fi

need_reload_tests=0
if [ -n "$INSMOD_ARGS" ] || [ -n "$EXPECTED_NUM_DEVICES" ] || [ -n "$EXPECT_DEV_MODE" ]; then
    need_reload_tests=1
fi

if [ "$MOD_WAS_LOADED" -eq 1 ] && [ "$need_reload_tests" -eq 1 ] && [ "${RELOAD_OK:-0}" != "1" ]; then
    echo "[${SCRIPT_BASE}] ringbuf is already loaded; set RELOAD_OK=1 to allow reload-dependent tests"
    echo "[${SCRIPT_BASE}] add_device tests can still run, but load-time tests will be skipped"
fi

if [ "$MOD_WAS_LOADED" -eq 0 ] || [ "${RELOAD_OK:-0}" = "1" ]; then
    if [ "$MOD_WAS_LOADED" -eq 1 ]; then
        sudo rmmod ringbuf
    fi

    if [ -n "$INSMOD_ARGS" ]; then
        echo "[$SCRIPT_BASE] loading module with args: $INSMOD_ARGS"
        # shellcheck disable=SC2086
        sudo insmod "$ROOT/build/kernel/ringbuf.ko" $INSMOD_ARGS
    else
        echo "[$SCRIPT_BASE] loading module"
        sudo insmod "$ROOT/build/kernel/ringbuf.ko"
    fi

    MODULE_LOADED_BY_US=1
fi

banner "setup"
echo "test name : $TEST_NAME"
echo "device    : $DEV_PATH"
echo "root      : $ROOT"
echo "class mode: $(cat "$CLASS_MODE" 2>/dev/null || echo '?')"

test_add_device_grammar() {
    banner "add_device grammar"

    local dev_a="${DEV_NAME}_a"
    local dev_b="${DEV_NAME}_b"
    local dev_c="${DEV_NAME}_c"

    add_device "$dev_a"
    CREATED_DEVICES="$CREATED_DEVICES $dev_a"
    if [ ! -e "/dev/${dev_a}" ]; then
        echo "[${SCRIPT_BASE}] FAIL: expected /dev/${dev_a}"
        exit 1
    fi

    add_device "name=${dev_b} size=4096 node=0"
    CREATED_DEVICES="$CREATED_DEVICES $dev_b"
    if [ ! -e "/dev/${dev_b}" ]; then
        echo "[${SCRIPT_BASE}] FAIL: expected /dev/${dev_b}"
        exit 1
    fi

    add_device "name=${dev_c} size=4096 node=0 reader_policy=full writer_policy=overwrite"
    CREATED_DEVICES="$CREATED_DEVICES $dev_c"
    if [ ! -e "/dev/${dev_c}" ]; then
        echo "[${SCRIPT_BASE}] FAIL: expected /dev/${dev_c}"
        exit 1
    fi

    echo "[${SCRIPT_BASE}] PASS: add_device grammar"
}

test_dev_mode() {
    [ -n "$EXPECT_DEV_MODE" ] || return 0

    banner "dev_mode"

    local dev_perm="${DEV_NAME}_perm"
    add_device "name=${dev_perm} size=4096 node=0"

    ls -1 /dev/ring*

    CREATED_DEVICES="$CREATED_DEVICES $dev_perm"

    local mode
    mode="$(get_mode "${dev_perm}")"
    if [ "$mode" != "$EXPECT_DEV_MODE" ]; then
        echo "[${SCRIPT_BASE}] FAIL: expected mode $EXPECT_DEV_MODE, got $mode"
        exit 1
    fi

    echo "[${SCRIPT_BASE}] PASS: dev_mode = $mode"
}

test_invalid_numa_node() {
    banner "invalid NUMA node"

    if [ ! -r /sys/devices/system/node/possible ]; then
        echo "[${SCRIPT_BASE}] skip: NUMA sysfs not present"
        return 0
    fi

    # A deliberately out-of-range node id; if NUMA is disabled or the
    # kernel ignores the field, this test may be skipped by checking the
    # observable result rather than assuming a specific configuration.
    local bad_dev="${DEV_NAME}_badnode"
    if add_device "name=${bad_dev} size=4096 node=999999"; then
        echo "[${SCRIPT_BASE}] FAIL: invalid NUMA node was accepted"
        exit 1
    fi

    if have_device "$bad_dev"; then
        echo "[${SCRIPT_BASE}] FAIL: invalid NUMA node created a device node"
        exit 1
    fi

    echo "[${SCRIPT_BASE}] PASS: invalid NUMA node rejected"
}

test_expected_num_devices() {
    [ -n "$EXPECTED_NUM_DEVICES" ] || return 0

    banner "num_devices"

    local have
    have="$(count_ringbuf_devices)"
    if [ "$have" != "$EXPECTED_NUM_DEVICES" ]; then
        echo "[${SCRIPT_BASE}] FAIL: expected $EXPECTED_NUM_DEVICES devices, saw $have"
        exit 1
    fi

    echo "[${SCRIPT_BASE}] PASS: num_devices = $have"
}

test_add_device_grammar

test_dev_mode

test_invalid_numa_node

test_expected_num_devices

banner "PASS"
