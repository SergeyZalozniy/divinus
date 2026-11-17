#!/bin/sh
set -eu

CC=${CC:-cc}
CFLAGS=${CFLAGS:--std=gnu99 -Wall -Wno-parentheses}

if [ "$(uname -s)" != Linux ]; then
    echo "rtsp-stall needs Linux (SO_SNDBUFFORCE, CLOCK_MONOTONIC_COARSE)" >&2
    exit 1
fi

$CC $CFLAGS \
    -I"$PROJECT_ROOT/src" -I"$PROJECT_ROOT/tst" -Dmmap64=mmap \
    "$TEST_DIR/rtsp_stall_test.c" "$PROJECT_ROOT/src/rtsp/rtsp.c" \
    "$PROJECT_ROOT/src/rtsp/rtp.c" "$PROJECT_ROOT/src/rtsp/mime.c" \
    "$PROJECT_ROOT/src/hal/tools.c" -lpthread -o rtsp_stall_test
./rtsp_stall_test
