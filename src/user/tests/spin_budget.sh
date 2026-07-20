#!/usr/bin/env bash
# Copyright (c) 2026 fiatsoft.com.
# SPDX-License-Identifier: GPL-2.0-only

set -euo pipefail

SCRIPT_BASE="$(basename "$0")"
SCRIPT_BASE="${SCRIPT_BASE%.*}"
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel 2>/dev/null || cd "$SCRIPT_DIR/../../.." && pwd)"

CLASS_SPIN="/sys/class/ringbuf/spin_budget"
DEV_A="ringbuf_${SCRIPT_BASE}_a_$$"
DEV_B="ringbuf_${SCRIPT_BASE}_b_$$"
DEV_A_ATTR="/sys/class/ringbuf/$DEV_A/spin_budget"
DEV_B_ATTR="/sys/class/ringbuf/$DEV_B/spin_budget"

orig_class_budget="$(cat "$CLASS_SPIN")"
cleanup() {
    printf '%s\n' "$orig_class_budget" | sudo tee "$CLASS_SPIN" >/dev/null 2>&1 || true
    sudo sh -c "echo ${DEV_A#ringbuf_} > /sys/class/ringbuf/remove_device" >/dev/null 2>&1 || true
    sudo sh -c "echo ${DEV_B#ringbuf_} > /sys/class/ringbuf/remove_device" >/dev/null 2>&1 || true
}
trap cleanup EXIT

echo "[spin_budget] original class default: $orig_class_budget"

echo 123 | sudo tee "$CLASS_SPIN" >/dev/null
echo "[spin_budget] class default set to 123"

sudo sh -c "echo ${DEV_A#ringbuf_} | sudo tee /sys/class/ringbuf/add_device" >/dev/null
test "$(cat "$DEV_A_ATTR")" = "123"

echo 777 | sudo tee "$DEV_A_ATTR" >/dev/null
test "$(cat "$DEV_A_ATTR")" = "777"

sudo sh -c "echo ${DEV_B#ringbuf_} | sudo tee /sys/class/ringbuf/add_device" >/dev/null
test "$(cat "$DEV_B_ATTR")" = "123"

echo "[spin_budget] PASS"