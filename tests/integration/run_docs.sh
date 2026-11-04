#!/usr/bin/env bash
# run_docs.sh -- do the README and docs/ tell the truth?
#
# Runs every `lua++` / `lppdb` command and every lpp block the docs show,
# compares the transcripts, and checks flags, links and the repository name.
# See tests/docs/doctest.py for the rules (and how a block that shows a
# mistake on purpose is marked).
#
# usage: tests/integration/run_docs.sh [path/to/lua++] [path/to/lppdb]
cd "$(dirname "$0")/../.." || exit 2
exec python3 tests/docs/doctest.py "${1:-build/lua++}" "${2:-build/lppdb}"
