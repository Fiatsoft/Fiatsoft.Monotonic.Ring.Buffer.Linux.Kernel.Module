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
FLUSH_TOOL="$ROOT/build/user/tools/ioctl_flush"

INSERTED_MOD=0
CREATED_DEV=0

banner() {
printf '\n========================================================\n'
printf '== %s\n' "$1"
printf '========================================================\n\n'
}

cleanup() {
set +e

echo "${DEV_NAME#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null 2>&1

if [ "$INSERTED_MOD" -eq 1 ]; then
    sudo rmmod ringbuf >/dev/null 2>&1
fi

}

trap cleanup EXIT INT TERM

if ! lsmod | grep -q '^ringbuf'; then
echo "[$SCRIPT_BASE] loading module"
sudo insmod "$ROOT/build/kernel/ringbuf.ko"
INSERTED_MOD=1
fi

create_dev()
{
    local dev_name="$1"
    local bytes="$2"
    local wpol="$3"

    echo "name=${dev_name} size=${bytes} writer_policy=${wpol} reader_policy=full" \
        | sudo tee /sys/class/ringbuf/add_device >/dev/null

    [ -c "/dev/ringbuf_${dev_name}" ] || {
        echo "failed creating ${dev_name}"
        exit 1
    }
}

banner "setup"
echo "test name : $TEST_NAME"
echo "device    : $DEV_PATH"
echo "bytes     : $BYTES"
echo "duration  : $DURATION"
echo "samples   : ${SAMPLES}-$((SAMPLES*30)) (30x more than SAMPLES)"
echo "writer cpu: $WRITER_CPU"
echo "reader cpu: $READER_CPU/$WRITER_CPU"

run_case()
{
    local policy="$1"
    local samples="$2"
    local writer_cpu="$3"
    local reader_cpu="$4"
    local flush=false
    [ "${5:-}" = "flush" ] && flush=true

    echo "latency_benchmark ($policy, samples=$samples, CPUs=$writer_cpu/$reader_cpu)"

    sudo "$CH_SPIN_POLICY" \
        --dev "$DEV_PATH" \
        "$policy"

    sudo "$LATENCY_BENCHMARK" \
        --dev "$DEV_PATH" \
        --duration "$DURATION" \
        --samples "$samples" \
        --writer-cpu "$writer_cpu" \
        --reader-cpu "$reader_cpu"

    if $flush; then
        "$FLUSH_TOOL" --dev "$DEV_PATH"
    fi
}

if [ -c "$DEV_PATH" ]; then
echo "${DEV_NAME#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null 2>&1
echo "[$SCRIPT_BASE] removing existing device $DEV_NAME"
fi

create_dev "${DEV_NAME#ringbuf_}" "$BYTES" overwrite
banner "OVERWRITE, 1MB"

run_case busy $SAMPLES 0 1
run_case adaptive $SAMPLES 0 1
run_case sleep $SAMPLES 0 1

run_case busy $((SAMPLES*30)) 0 1
run_case adaptive $((SAMPLES*30)) 0 1
run_case sleep $((SAMPLES*30)) 0 1

run_case busy $SAMPLES 0 0
run_case adaptive $SAMPLES 0 0
run_case sleep $SAMPLES 0 0

run_case busy $((SAMPLES*30)) 0 0
run_case adaptive $((SAMPLES*30)) 0 0
run_case sleep $((SAMPLES*30)) 0 0

echo "${DEV_NAME#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null 2>&1
create_dev ${DEV_NAME#ringbuf_} ${BYTES} block
banner "BLOCK, 1MB"

run_case busy $SAMPLES 0 1 flush
run_case adaptive $SAMPLES 0 1 flush
run_case sleep $SAMPLES 0 1 flush

run_case busy $((SAMPLES*30)) 0 1 flush
run_case adaptive $((SAMPLES*30)) 0 1 flush
run_case sleep $((SAMPLES*30)) 0 1 flush

run_case busy $SAMPLES 0 0 flush
run_case adaptive $SAMPLES 0 0 flush
run_case sleep $SAMPLES 0 0 flush

run_case busy $((SAMPLES*30)) 0 0 flush
run_case adaptive $((SAMPLES*30)) 0 0 flush
run_case sleep $((SAMPLES*30)) 0 0 flush

echo "${DEV_NAME#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null 2>&1
create_dev ${DEV_NAME#ringbuf_} 256 overwrite
banner "OVERWRITE, 256kb"

run_case busy $SAMPLES 0 1
run_case adaptive $SAMPLES 0 1
run_case sleep $SAMPLES 0 1

run_case busy $((SAMPLES*30)) 0 1
run_case adaptive $((SAMPLES*30)) 0 1
run_case sleep $((SAMPLES*30)) 0 1

run_case busy $SAMPLES 0 0
run_case adaptive $SAMPLES 0 0
run_case sleep $SAMPLES 0 0

run_case busy $((SAMPLES*30)) 0 0
run_case adaptive $((SAMPLES*30)) 0 0
run_case sleep $((SAMPLES*30)) 0 0

echo "${DEV_NAME#ringbuf_}" | sudo tee /sys/class/ringbuf/remove_device >/dev/null 2>&1
create_dev ${DEV_NAME#ringbuf_} 256 block
banner "BLOCK, 256kb"

run_case busy $SAMPLES 0 1 flush
run_case adaptive $SAMPLES 0 1 flush
run_case sleep $SAMPLES 0 1 flush

run_case busy $((SAMPLES*30)) 0 1 flush
run_case adaptive $((SAMPLES*30)) 0 1 flush
run_case sleep $((SAMPLES*30)) 0 1 flush

run_case busy $SAMPLES 0 0 flush
run_case adaptive $SAMPLES 0 0 flush
run_case sleep $SAMPLES 0 0 flush

run_case busy $((SAMPLES*30)) 0 0 flush
run_case adaptive $((SAMPLES*30)) 0 0 flush
run_case sleep $((SAMPLES*30)) 0 0 flush