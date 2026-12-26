#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Start tam-balm at your own text console logins. Adds one line to the end of
# ~/.bash_profile, after copying it to ~/.bash_profile.before-tam-balm.
# tools/login-off.sh takes the line out. May be run twice. Needs no root.
# PREFIX is where tam-balm was installed (default $HOME/.local).
set -eu
die() { echo "login-on: $*" >&2; exit 1; }
mark='# tam-balm: start at login'
profile=$HOME/.bash_profile

if [ -z "${PREFIX-}" ]; then
    script=$HOME/.local/share/tam-balm/at-login.sh
    word='"$HOME/.local/share/tam-balm/at-login.sh"'
else
    case $PREFIX in
        *\'*) die "PREFIX must not contain a quote" ;;
        /*) ;;
        *) die "PREFIX must be a full path" ;;
    esac
    script=$PREFIX/share/tam-balm/at-login.sh
    word="'$script'"
fi
[ -r "$script" ] || die "$script is missing; run make install first"

if [ -e "$profile" ] && grep -q "$mark" "$profile"; then
    echo "login-on: already on"
    exit 0
fi

note=
if [ -e "$profile" ]; then
    rm -f "$profile.before-tam-balm"
    cp -p "$profile" "$profile.before-tam-balm"
    # Our line must start on a line of its own.
    if [ -s "$profile" ] && [ "$(tail -c 1 "$profile" | wc -l)" -eq 0 ]; then
        echo >>"$profile"
        note=' (new line)'
    fi
else
    # A new ~/.bash_profile would stop Bash reading these.
    for other in "$HOME/.bash_login" "$HOME/.profile"; do
        [ ! -e "$other" ] || die "you have $other and no $profile; creating \
one would stop Bash reading it. Make $profile read it, then run this again"
    done
    note=' (new file)'
fi
printf 'if [ -r %s ]; then . %s; fi  %s%s\n' "$word" "$word" "$mark" "$note" \
    >>"$profile"
echo "login-on: tam-balm now starts when you log in on a text console"
echo "login-on: to undo: sh $(cd "$(dirname "$0")" && pwd)/login-off.sh"
