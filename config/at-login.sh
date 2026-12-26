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
    # A command, never exec: Bash is still there when it ends.
    tam-balm || :
}
tam_balm_at_login
unset -f tam_balm_at_login
