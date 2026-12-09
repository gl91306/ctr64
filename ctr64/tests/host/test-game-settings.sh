#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$root/tests/host" -I"$root/src" \
  "$root/tests/host/game_settings.c" "$root/src/settings.c" -o "$tmp/test"
cd "$tmp"
./test
