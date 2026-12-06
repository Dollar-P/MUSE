#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
inc=stm32/MUSE_Controller/Core/Inc
src=stm32/MUSE_Controller/Core/Src
bin=$(mktemp)
trap 'rm -f "$bin"' EXIT
cc -std=c11 -Wall -Wextra -Werror -Itests/uart_reliability -I"$inc" tests/uart_reliability/test_link.c "$src/muse_link.c" "$src/muse_fsm.c" -o "$bin"
"$bin"
cmp esp32/main/muse_wire.h "$inc/muse_wire.h"
