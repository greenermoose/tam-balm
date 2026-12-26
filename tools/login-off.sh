#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Undo tools/login-on.sh: take its line out of ~/.bash_profile and leave the
# rest as it is. May be run twice. Needs no root.
set -eu
die() { echo "login-off: $*" >&2; exit 1; }
line='^if \[ -r .*; fi  # tam-balm: start at login\( (new [a-z]*)\)\{0,1\}$'
profile=$HOME/.bash_profile

if [ ! -e "$profile" ] || ! grep -q "$line" "$profile"; then
    echo "login-off: already off"
    exit 0
fi
# Write beside the file that a link points to, then rename over it.
real=$(readlink -f "$profile") || die "cannot follow $profile"
new=$(mktemp "$real.XXXXXX") || die "cannot write beside $real"
trap 'rm -f "$new" "$new.rest"' EXIT

while n=$(grep -n "$line" "$real" | head -n 1 | cut -d: -f1) && [ -n "$n" ]; do
    found=$(sed -n "${n}p" "$real")
    cp -p "$real" "$new" # for its mode
    head -n $((n - 1)) "$real" >"$new"
    tail -n +$((n + 1)) "$real" >"$new.rest"
    # Take back the newline login-on added, if nothing has come after.
    case $found in
        *'(new line)')
            if [ ! -s "$new.rest" ]; then
                size=$(wc -c <"$new")
                head -c $((size - 1)) "$new" >"$new.rest"
                : >"$new"
            fi ;;
    esac
    cat "$new.rest" >>"$new"
    mv "$new" "$real"
    case $found in
        *'(new file)') [ -s "$real" ] || rm -f "$profile" "$real" ;;
    esac
    [ -e "$real" ] || break
done
echo "login-off: tam-balm no longer starts at login"
