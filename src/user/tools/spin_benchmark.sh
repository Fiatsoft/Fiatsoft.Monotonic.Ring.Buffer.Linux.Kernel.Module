#!/usr/bin/env bash
# Copyright (c) 2026 fiatsoft.com.
# SPDX-License-Identifier: GPL-2.0-only

set -euo pipefail

SCRIPT_BASE="$(basename "$0")"
SCRIPT_BASE="${SCRIPT_BASE%.*}"
TEST_NAME="${TEST_NAME:-ringbuf_test_${SCRIPT_BASE}_$$}"
: "${DEV:=$TEST_NAME}"
DEV_PATH="/dev/$DEV"
: "${DURATION:=5}"

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if ROOT="$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel 2>/dev/null)"; then
    :
else
    ROOT="$SCRIPT_DIR/../../.."
    ROOT="$(cd "$ROOT" && pwd)"
fi

CH_SPIN_POLICY="$ROOT/build/user/tools/ch_spin_policy"
CH_SPIN_BUDGET="$ROOT/build/user/tools/ch_spin_budget"
THROUGHPUT="$ROOT/build/user/tools/throughput_benchmark"
LATENCY="$ROOT/build/user/tools/latency_benchmark"

echo "== Ringbuf Hot Spin-Budget Benchmark =="
echo "== setup =="

INSERTED_MOD=0
CREATED_DEV=0

if ! lsmod | grep -q '^ringbuf'; then
    echo "[$SCRIPT_BASE] loading module"
    sudo insmod "$ROOT/build/kernel/ringbuf.ko"
    INSERTED_MOD=1
fi

if [[ ! -c "$DEV_PATH" ]]; then
    echo "[$SCRIPT_BASE] creating device $DEV"
    echo "name=${DEV#ringbuf_} size=4194304 writer_policy=overwrite reader_policy=full" \
        | sudo tee /sys/class/ringbuf/add_device >/dev/null
    CREATED_DEV=1
    sleep 0.2
fi

echo "[$SCRIPT_BASE] using device: $DEV_PATH"
echo

run_test() {
    local mode="$1"
    local budget="$2"

    echo "---- mode=$mode initial-budget=$budget ----"

    sudo "$CH_SPIN_POLICY" --dev "$DEV_PATH" "$mode"
    sudo "$CH_SPIN_BUDGET" --dev "$DEV_PATH" "$budget"

    sleep 0.2

    echo "[throughput]"
    "$THROUGHPUT" --dev "$DEV" --duration "$DURATION"

    echo
    echo "[latency]"
    "$LATENCY" --dev "$DEV" --duration "$DURATION"

    echo
}

run_hot_budget_test() {
    local mode="$1"
    local initial_budget="$2"
    shift 2

    local budgets=("$@")

    echo "---- hot mutation: mode=$mode initial-budget=$initial_budget ----"

    sudo "$CH_SPIN_POLICY" --dev "$DEV_PATH" "$mode"
    sudo "$CH_SPIN_BUDGET" --dev "$DEV_PATH" "$initial_budget"

    echo "[hot budget mutation] sequence: ${budgets[*]}"

    local benchmark_pid
    local budget_pid

    "$THROUGHPUT" --dev "$DEV" --duration "$DURATION" &
    benchmark_pid=$!

    (
        local budget
        for budget in "${budgets[@]}"; do
            sleep 1

            if ! kill -0 "$benchmark_pid" 2>/dev/null; then
                break
            fi

            sudo "$CH_SPIN_BUDGET" \
                --dev "$DEV_PATH" \
                "$budget"

            echo "[hot budget mutation] spin_budget=$budget"
        done
    ) &
    budget_pid=$!

    wait "$benchmark_pid"
    wait "$budget_pid" || true

    echo
}

run_test busy 1
run_test adaptive 1024
run_test adaptive 4096
run_test sleep 1

echo "== hot mutation demonstration =="

run_hot_budget_test adaptive 1024 \
    4096 \
    256 \
    4096 \
    64 \
    2048 \
    128

echo "== latency after hot mutation =="

sudo "$CH_SPIN_POLICY" --dev "$DEV_PATH" adaptive
sudo "$CH_SPIN_BUDGET" --dev "$DEV_PATH" 1024

"$LATENCY" --dev "$DEV" --duration "$DURATION"

echo
echo "== cleanup =="

if [[ "$CREATED_DEV" -eq 1 ]]; then
    echo "[$SCRIPT_BASE] removing device"
    echo "${DEV#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null
fi

if [[ "$INSERTED_MOD" -eq 1 ]]; then
    echo "[$SCRIPT_BASE] unloading module"
    sudo rmmod ringbuf
fi

echo "== done =="