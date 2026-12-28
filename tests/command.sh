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
# Start at login: config/at-login.sh, tools/login-on.sh and login-off.sh.
command -v bash >/dev/null || { echo "command: ok (no bash: login skipped)"; exit 0; }
tmp=$(mktemp -d) || fail "mktemp"
trap 'rm -rf "$tmp"' EXIT
stub=$tmp/bin
mkdir "$stub" "$tmp/none"
printf '#!/bin/sh\necho "$FAKE_TTY"\n' >"$stub/tty"
printf '#!/bin/sh\necho "$FAKE_UID"\n' >"$stub/id"
printf '#!/bin/sh\n[ "$1" = --login ] || exit 2\necho "started"\nexit ${FAKE_STATUS-0}\n' >"$stub/tam-balm"
printf '#!/bin/sh\nexit 0\n' >"$stub/tam-clam"
chmod 755 "$stub"/*
cp "$stub/tty" "$stub/id" "$tmp/none/"
ln -s "$(command -v rm)" "$stub/rm"
ln -s "$(command -v grep)" "$stub/grep"
run=$tmp/run
mark=$run/tam-balm.login
mkdir "$run"
bash=$(command -v bash)
# Away from the terminal, so an interactive Bash leaves job control alone.
detach=
setsid -w true 2>/dev/null && detach="setsid -w"

# login FLAGS DIR [NAME=VALUE...]: what a shell prints when it reads the script.
login() {
    flags=$1 path=$2
    shift 2
    $detach env -i HOME="$tmp" PATH="$path" FAKE_TTY=/dev/tty1 FAKE_UID=1000 \
        XDG_RUNTIME_DIR="$run" "$@" "$bash" --norc --noprofile $flags -c \
        '[ -z "${FAKE_LOGIN-}" ] || BASH_ARGV0=-bash
        . config/at-login.sh
        if [ -n "${FAKE_TWICE-}" ]; then
            unset TAM_BALM_DEFAULT_LOGIN
            . config/at-login.sh
        fi
        echo "after $? $(type -t tam_balm_at_login)"' \
        </dev/null 2>/dev/null
}
out=$(login -il "$stub" | tail -2 | tr '\n' ,)
[ "$out" = "started,after 0 ," ] ||
    fail "did not start at login, or left something behind"
quiet() {
    what=$1
    shift
    [ "$(login "$@")" = "after 0 " ] || fail "started $what"
}
quiet "without a login shell" -i "$stub"
quiet "without an interactive shell" -l "$stub"
quiet "for root" -il "$stub" FAKE_UID=0
quiet "over ssh" -il "$stub" SSH_CONNECTION=x
quiet "on an ssh tty" -il "$stub" SSH_TTY=/dev/pts/1
quiet "inside tam-balm" -il "$stub" TAM_BALM_SOCKET=x
quiet "under Wayland" -il "$stub" WAYLAND_DISPLAY=wayland-1
quiet "under X" -il "$stub" DISPLAY=:0
quiet "on a pseudo-terminal" -il "$stub" FAKE_TTY=/dev/pts/0
quiet "on a serial line" -il "$stub" FAKE_TTY=/dev/ttyS0
quiet "on /dev/tty" -il "$stub" FAKE_TTY=/dev/tty
quiet "in a nested Bash -l under the Grow profile" -il "$stub" \
    TAM_BALM_DEFAULT_LOGIN="$stub/tam-balm"
out=$(login -il "$stub" FAKE_LOGIN=1 FAKE_TWICE=1 \
    TAM_BALM_DEFAULT_LOGIN="$stub/tam-balm")
[ "$(printf '%s\n' "$out" | grep -c '^started$')" = 1 ] || fail "Grow and opt-in hook: $out"
mkdir -p "$tmp/.local/share/tam-balm"
printf '%s\n' '# Read by Bash at login, through the line tools/login-on.sh adds.' \
    >"$tmp/.local/share/tam-balm/at-login.sh"
printf '%s\n' 'if [ -r "$HOME/.local/share/tam-balm/at-login.sh" ]; then . "$HOME/.local/share/tam-balm/at-login.sh"; fi  # tam-balm: start at login' \
    >"$tmp/.bash_profile"
quiet "before a legacy opt-in" -il "$stub" FAKE_LOGIN=1 \
    TAM_BALM_DEFAULT_LOGIN="$stub/tam-balm"
rm "$tmp/.bash_profile" "$tmp/.local/share/tam-balm/at-login.sh"
out=$(login -il "$tmp/none")
case $out in *"not installed"*"after 0 ") ;; *) fail "missing tam-balm: $out" ;; esac
cp "$stub/tam-balm" "$tmp/none/"
out=$(login -il "$tmp/none")
case $out in *"tam-clam is unavailable"*"after 0 ") ;; *) fail "missing tam-clam: $out" ;; esac
mkdir -p "$tmp/.config/tam-balm"
touch "$tmp/.config/tam-balm/no-autostart"
quiet "with user opt-out" -il "$stub"
rm "$tmp/.config/tam-balm/no-autostart"
[ ! -e "$mark" ] || fail "left a mark without starting"
# A clean end leaves no mark; any other keeps Bash from then on.
for status in 1 127 137; do
    rm -f "$mark"
    [ "$(login -il "$stub" FAKE_STATUS=$status | tail -2 | tr '\n' ,)" = \
        "started,after 0 ," ] || fail "status $status: no start, or no Bash"
    [ -e "$mark" ] || fail "status $status: no mark"
    out=$(login -il "$stub")
    echo "$out" | grep -qx started && fail "started after status $status"
    case $out in
        *"did not end cleanly"*"  tam-balm --login"*"remove $mark"*"after 0 ") ;;
        *) fail "status $status: no reason given: $out" ;;
    esac
done
rm "$mark"
[ "$(login -il "$stub" | tail -2 | tr '\n' ,)" = "started,after 0 ," ] &&
    [ ! -e "$mark" ] || fail "a clean end left a mark"
# No place for the mark: stay in Bash and say why.
for dir in "" "$tmp/nowhere"; do
    out=$(login -il "$stub" XDG_RUNTIME_DIR="$dir")
    echo "$out" | grep -qx started && fail "started with XDG_RUNTIME_DIR='$dir'"
    case $out in
        "tam-balm: not started"*"after 0 ") ;;
        *) fail "XDG_RUNTIME_DIR='$dir': $out" ;;
    esac
done
# The same from a Bash in POSIX mode.
out=$(login "--posix -il" "$stub" XDG_RUNTIME_DIR="$tmp/nowhere")
case $out in *"cannot write"*"after 0 ") ;; *) fail "posix: $out" ;; esac

home=$tmp/home
script=$home/.local/share/tam-balm/at-login.sh
profile=$home/.bash_profile
fresh() {
    rm -rf "$home"
    mkdir -p "${script%/*}"
    cp config/at-login.sh "$script"
}
on() { env -u PREFIX HOME="$home" sh tools/login-on.sh >/dev/null 2>&1; }
off() { env -u PREFIX HOME="$home" sh tools/login-off.sh >/dev/null 2>&1; }
# On, on, off leaves the file as it was.
for text in 'a\nb\n' 'a\nno newline' '' '\n'; do
    fresh
    printf "$text" >"$profile"
    cp "$profile" "$tmp/was"
    on && on || fail "login-on: '$text'"
    [ "$(grep -c 'tam-balm: start' "$profile")" = 1 ] || fail "not one line"
    cmp -s "$profile.before-tam-balm" "$tmp/was" || fail "no copy: '$text'"
    bash -n "$profile" || fail "profile does not parse: '$text'"
    off && off || fail "login-off: '$text'"
    cmp -s "$profile" "$tmp/was" || fail "not as it was: '$text'"
done
# What was added after our line stays.
fresh
printf 'a' >"$profile"
on && echo later >>"$profile" && off || fail "off after an addition"
[ "$(cat "$profile")" = "$(printf 'a\nlater')" ] || fail "an addition was harmed"
# No file: one is made, and taken away again.
fresh
on && [ -f "$profile" ] && off && [ ! -e "$profile" ] || fail "new file"
# Another file Bash reads instead: refuse.
fresh
: >"$home/.profile"
on && fail "hid ~/.profile"
[ ! -e "$profile" ] || fail "made a file while refusing"
# A link stays a link.
fresh
echo a >"$home/real"
ln -s real "$profile"
on && off && [ -L "$profile" ] && [ "$(cat "$home/real")" = a ] || fail "link"
# Not installed: refuse. Uninstalled later: login still works.
fresh
rm "$script"
on && fail "turned on without the script"
fresh
on || fail "login-on"
rm "$script"
env -i HOME="$home" PATH="$PATH" "$bash" -c '. "$HOME/.bash_profile"' ||
    fail "a missing script breaks the profile"
echo "command: ok"
