#!/usr/bin/env bash
# Copyright (c) 2026 fiatsoft.com.
# SPDX-License-Identifier: GPL-2.0-only

set -eu

SCRIPT_BASE="$(basename "$0")"
SCRIPT_BASE="${SCRIPT_BASE%.*}"

RINGBUF_NAME="${RINGBUF_NAME:-test_${SCRIPT_BASE}_$$}"
TEST_NAME="ringbuf_${RINGBUF_NAME}"
BYTES="${BYTES:-$((1024 * 1024))}"

DEV_NAME="${DEV_NAME:-$TEST_NAME}"
DEV_PATH="/dev/${DEV_NAME}"

DURATION="${DURATION:-3}"
SAMPLES="${SAMPLES:-3333}"
WRITER_CPU="${WRITER_CPU:-0}"
READER_CPU="${READER_CPU:-1}"

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if ROOT="$(git -C "$SCRIPT_DIR" rev-parse --show-toplevel 2>/dev/null)"; then
:
else
ROOT="$SCRIPT_DIR/../../.."
ROOT="$(cd "$ROOT" && pwd)"
fi

CH_SPIN_POLICY="$ROOT/build/user/tools/ch_spin_policy"
LATENCY_BENCHMARK="$ROOT/build/user/tools/latency_benchmark"
PRESSURE_BENCHMARK="$ROOT/build/user/tests/pressure_benchmark"

INSERTED_MOD=0
CREATED_DEV=0

banner() {
printf '\n========================================================\n'
printf '== %s\n' "$1"
printf '========================================================\n\n'
}

cleanup() {
set +e

```
if [ "$CREATED_DEV" -eq 1 ]; then
    echo "${DEV_NAME#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null 2>&1
fi

if [ "$INSERTED_MOD" -eq 1 ]; then
    sudo rmmod ringbuf >/dev/null 2>&1
fi
```

}

trap cleanup EXIT INT TERM

if ! lsmod | grep -q '^ringbuf'; then
echo "[$SCRIPT_BASE] loading module"
sudo insmod "$ROOT/build/kernel/ringbuf.ko"
INSERTED_MOD=1
fi

if [ ! -c "$DEV_PATH" ]; then
echo "[$SCRIPT_BASE] creating device $DEV_NAME"
echo "name=${DEV_NAME#ringbuf_} size=${BYTES} writer_policy=overwrite reader_policy=full" \
| sudo tee /sys/class/ringbuf/add_device >/dev/null
CREATED_DEV=1
fi

banner "setup"
echo "test name : $TEST_NAME"
echo "device    : $DEV_PATH"
echo "bytes     : $BYTES"
echo "duration  : $DURATION"
echo "samples   : $SAMPLES"
echo "writer cpu: $WRITER_CPU"
echo "reader cpu: $READER_CPU"

run_case() {
policy="$1"

banner "pressure_benchmark: latency_benchmark (${policy})"

sudo "$CH_SPIN_POLICY" --dev "$DEV_PATH" "$policy"
sudo "$PRESSURE_BENCHMARK" \
    "$LATENCY_BENCHMARK --dev $DEV_PATH --duration $DURATION --samples $SAMPLES --writer-cpu $WRITER_CPU --reader-cpu $READER_CPU"


}

run_case busy
run_case adaptive
run_case sleep

banner "PASS"