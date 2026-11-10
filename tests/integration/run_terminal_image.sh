#!/usr/bin/env bash
# run_terminal_image.sh -- do the launch pictures show what the programs print?
#
# scripts/terminal_image.py draws pictures of real command output.  This runs its scenes twice (once
# through the script, once through plain pipes) and checks the text, the colour rules, the wrapping,
# the written files and, when Pillow is installed, the pixels of every picture.
# See tests/docs/test_terminal_image.py.
#
# usage: tests/integration/run_terminal_image.sh [path/to/lua++] [path/to/lppdb]
cd "$(dirname "$0")/../.." || exit 2
exec python3 tests/docs/test_terminal_image.py "${1:-build/lua++}" "${2:-build/lppdb}"
