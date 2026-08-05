#!/usr/bin/env bash
# Copyright (c) 2026 fiatsoft.com.
# SPDX-License-Identifier: GPL-2.0-only

set -eu

SCRIPT_BASE="$(basename "$0")"
SCRIPT_BASE="${SCRIPT_BASE%.*}"

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if ROOT="$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel 2>/dev/null)"; then
    :
else
    ROOT="$SCRIPT_DIR/../../.."
    ROOT="$(cd "$ROOT" && pwd)"
fi

MODULE_PATH="$ROOT/build/kernel/ringbuf.ko"
LOADED_BY_US=0

banner() {
    printf '\n========================================================\n'
    printf '== %s\n' "$1"
    printf '========================================================\n\n'
}

cleanup() {
    set +e
    if [ "$LOADED_BY_US" -eq 1 ]; then
        sudo rmmod ringbuf >/dev/null 2>&1 || true
    fi
}

trap cleanup EXIT INT TERM

module_loaded() {
    lsmod | awk '$1 == "ringbuf" { found = 1 } END { exit !found }'
}

load_module_spec() {
    local spec="$1"
    local -a args=()

    if [ -n "$spec" ]; then
        # shellcheck disable=SC2206
        read -r -a args <<<"$spec"
    fi

    if module_loaded; then
        sudo rmmod ringbuf
    fi

    if [ "${#args[@]}" -gt 0 ]; then
        sudo insmod "$MODULE_PATH" "${args[@]}"
    else
        sudo insmod "$MODULE_PATH"
    fi

    LOADED_BY_US=1
}

device_count() {
    local count=0 path
    for path in /dev/ringbuf*; do
        [ -e "$path" ] || continue
        count=$((count + 1))
    done
    printf '%s\n' "$count"
}

expect_exact_devices() {
    local expected_count="$1"
    shift
    local dev
    local have

    have="$(device_count)"
    if [ "$have" -ne "$expected_count" ]; then
        echo "[${SCRIPT_BASE}] FAIL: expected $expected_count devices, saw $have"
        exit 1
    fi

    for dev in "$@"; do
        if [ ! -e "/dev/$dev" ]; then
            echo "[${SCRIPT_BASE}] FAIL: expected /dev/$dev"
            exit 1
        fi
    done
}

run_case() {
    local title="$1"
    local insmod_spec="$2"
    local expected_count="$3"
    shift 3

    banner "$title"
    load_module_spec "$insmod_spec"
    expect_exact_devices "$expected_count" "$@"
    echo "[${SCRIPT_BASE}] PASS: $title"
}

run_case \
    "numbered baseline" \
    "num_devices=3" \
    3 \
    ringbuf_ringbuf0 \
    ringbuf_ringbuf1 \
    ringbuf_ringbuf2

run_case \
    "one name plus numbered fallbacks" \
    "num_devices=10 device_names=msft" \
    10 \
    ringbuf_msft \
    ringbuf_ringbuf1 \
    ringbuf_ringbuf2 \
    ringbuf_ringbuf3 \
    ringbuf_ringbuf4 \
    ringbuf_ringbuf5 \
    ringbuf_ringbuf6 \
    ringbuf_ringbuf7 \
    ringbuf_ringbuf8 \
    ringbuf_ringbuf9

run_case \
    "names extend past num_devices" \
    "num_devices=2 device_names=msft,ibm,f,orcl,appl" \
    5 \
    ringbuf_msft \
    ringbuf_ibm \
    ringbuf_f \
    ringbuf_orcl \
    ringbuf_appl

banner "PASS"