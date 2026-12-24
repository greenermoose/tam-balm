#!/bin/sh
# What the command says when it cannot or should not take the display.
bin=$1
version=$2
fail() { echo "command: FAILED: $*"; exit 1; }
[ "$("$bin" --version)" = "tam-balm $version" ] || fail "--version"
"$bin" --help | grep -q '^Usage: tam-balm' || fail "--help"
out=$("$bin" </dev/null 2>&1) && fail "started without a text console"
echo "$out" | grep -q 'from a text console' || fail "no reason given: $out"
"$bin" --size 0 2>/dev/null
[ $? -eq 2 ] || fail "--size 0"
"$bin" --layout nonsense 2>&1 | grep -q ' us' || fail "--layout lists none"
"$bin" --bogus 2>/dev/null
[ $? -eq 2 ] || fail "unknown option"
echo "command: ok"
