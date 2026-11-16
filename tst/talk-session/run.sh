#!/bin/sh
set -eu

CC=${CC:-cc}
CFLAGS=${CFLAGS:--std=gnu99 -Wall -Wno-parentheses}

$CC $CFLAGS \
    -I"$PROJECT_ROOT/src" -I"$PROJECT_ROOT/tst" \
    "$TEST_DIR/talk_test.c" "$PROJECT_ROOT/src/talk.c" "$PROJECT_ROOT/src/g711.c" \
    -lpthread -o talk_test
./talk_test
