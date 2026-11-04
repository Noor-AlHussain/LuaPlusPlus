#!/bin/sh
# gen_version.sh -- the version lives in one place, the file VERSION (one line, e.g. 0.1.0-beta.1).
# This script writes src/version.h from it; every program, banner and report takes the
# number from that header. tests/integration/run_versions.sh fails if anything disagrees.
#
# usage: scripts/gen_version.sh            write src/version.h
#        scripts/gen_version.sh --check    exit 1 if src/version.h is not what VERSION says
cd "$(dirname "$0")/.." || exit 2

v=$(head -n 1 VERSION | tr -d '\r\n')
if ! printf '%s\n' "$v" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z][0-9A-Za-z.]*)?$'; then
    echo "gen_version: VERSION must be one line like 0.1.0 or 0.1.0-beta.1, got: $v" >&2
    exit 2
fi
core=${v%%-*}
pre=""
case "$v" in *-*) pre=${v#*-} ;; esac
major=${core%%.*}; rest=${core#*.}; minor=${rest%%.*}; patch=${rest#*.}

out=$(cat <<HDR
/* Generated from VERSION by scripts/gen_version.sh -- do not edit.
** The version lives in the file VERSION; change it there and run the script. */
#ifndef LUAPP_VERSION_H
#define LUAPP_VERSION_H

#define LUAPP_VERSION        "$v"
#define LUAPP_VERSION_MAJOR  $major
#define LUAPP_VERSION_MINOR  $minor
#define LUAPP_VERSION_PATCH  $patch
#define LUAPP_VERSION_PRE    "$pre"

#endif /* LUAPP_VERSION_H */
HDR
)

if [ "$1" = "--check" ]; then
    if [ "$(cat src/version.h 2>/dev/null)" = "$out" ]; then exit 0; fi
    echo "gen_version: src/version.h is out of date; run scripts/gen_version.sh" >&2
    exit 1
fi
printf '%s\n' "$out" > src/version.h
