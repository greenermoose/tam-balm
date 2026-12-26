# SPDX-License-Identifier: GPL-3.0-or-later
# Read by Bash at login, through the line tools/login-on.sh adds. It starts
# tam-balm on a local text console and leaves Bash there for when it ends.
# Bash reads this file into the login shell, so it leaves nothing behind.

tam_balm_at_login() {
    # Only an interactive login shell.
    case $- in *i*) ;; *) return 0 ;; esac
    shopt -q login_shell || return 0
    # Never for root, over ssh, inside tam-balm or inside a desktop.
    [ "$(id -u)" != 0 ] || return 0
    [ -z "${SSH_CONNECTION-}${SSH_TTY-}" ] || return 0
    [ -z "${TAM_BALM_SOCKET-}${WAYLAND_DISPLAY-}${DISPLAY-}" ] || return 0
    # Only on a text console: /dev/tty and a number.
    local tty
    tty=$(tty 2>/dev/null) || return 0
    [[ $tty =~ ^/dev/tty[0-9]+$ ]] || return 0
    command -v tam-balm >/dev/null 2>&1 || return 0
    # A mark stays from here until tam-balm ends cleanly. A login that finds
    # it stays in Bash: tam-balm is running, or crashed, or hung.
    if [ -z "${XDG_RUNTIME_DIR-}" ]; then
        echo "tam-balm: not started: XDG_RUNTIME_DIR is not set."
        return 0
    fi
    local mark=$XDG_RUNTIME_DIR/tam-balm.login
    if [ -e "$mark" ]; then
        echo "tam-balm: not started: it is running, or did not end cleanly."
        echo "To start it by hand:        tam-balm"
        echo "To start it at login again: rm $mark"
        return 0
    fi
    # true, not ":": a failed redirection on ":" can end a POSIX shell.
    if ! true 2>/dev/null >"$mark"; then
        echo "tam-balm: not started: cannot write $mark"
        return 0
    fi
    # A command, never exec: Bash is still there when it ends.
    if tam-balm; then
        rm -f "$mark"
    fi
}
tam_balm_at_login
unset -f tam_balm_at_login
