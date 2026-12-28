# SPDX-License-Identifier: GPL-3.0-or-later
# Sourced by the Grow login profile or the optional Bash login-on helper.

tam_balm_legacy_login() (
    # Let an older login-on helper keep control of its explicit opt-in.
    [ -n "${HOME-}" ] || exit 1
    profile=$HOME/.bash_profile
    [ -r "$profile" ] || exit 1
    while IFS= read -r line; do
        case $line in
            'if [ -r '*'; fi  # tam-balm: start at login'*) ;;
            *) continue ;;
        esac
        word=${line#'if [ -r '}
        word=${word%%' ]; then . '*}
        case $word in
            '"$HOME/.local/share/tam-balm/at-login.sh"')
                script=$HOME/.local/share/tam-balm/at-login.sh ;;
            \'*/share/tam-balm/at-login.sh\')
                script=${word#\'}; script=${script%\'} ;;
            *) continue ;;
        esac
        if [ -r "$script" ] && grep -q '^# Read by Bash at login,' "$script"; then
            exit 0
        fi
    done <"$profile"
    exit 1
)

tam_balm_at_login() {
    case $- in *i*) ;; *) return 0 ;; esac
    # login supplies a leading dash in argv[0]. Also accept Bash -l for
    # users who explicitly installed the optional Bash profile hook.
    case $0 in
        -*) ;;
        *) [ -z "${TAM_BALM_DEFAULT_LOGIN-}" ] &&
           command -v shopt >/dev/null 2>&1 && shopt -q login_shell || return 0 ;;
    esac
    [ -z "${_tam_balm_login_checked-}" ] || return 0
    [ "$(id -u)" != 0 ] || return 0
    [ -z "${SSH_CONNECTION-}${SSH_TTY-}${SSH_CLIENT-}" ] || return 0
    [ -z "${TAM_BALM_SOCKET-}${WAYLAND_DISPLAY-}${DISPLAY-}" ] || return 0
    case $(tty 2>/dev/null) in
        /dev/tty[0-9]*[!0-9]*) return 0 ;;
        /dev/tty[0-9]*) ;;
        *) return 0 ;;
    esac
    _tam_balm_login_checked=1
    (
        if [ -n "${TAM_BALM_DEFAULT_LOGIN-}" ]; then
            caller=
            read -r caller 2>/dev/null <"/proc/$PPID/comm" || :
            case $caller in su|sudo|runuser|doas) exit 0 ;; esac
            if [ -n "${BASH_VERSION-}" ] && tam_balm_legacy_login; then
                exit 0
            fi
        fi
        config=${XDG_CONFIG_HOME:-${HOME:-/nonexistent}/.config}/tam-balm
        [ ! -e "$config/no-autostart" ] || exit 0
        balm=${TAM_BALM_DEFAULT_LOGIN:-tam-balm}
        command -v "$balm" >/dev/null 2>&1 || {
            echo 'tam-balm: not installed. Staying at your login shell.'
            exit 0
        }
        command -v tam-clam >/dev/null 2>&1 || {
            echo 'tam-balm: tam-clam is unavailable. Staying at your login shell.'
            exit 0
        }
        if [ -z "${XDG_RUNTIME_DIR-}" ]; then
            echo 'tam-balm: not started: XDG_RUNTIME_DIR is not set.'
            exit 0
        fi
        mark=$XDG_RUNTIME_DIR/tam-balm.login
        # Keep the per-user marker after failures. Noclobber makes taking it
        # atomic when two login shells start together.
        if ! (umask 077; set -C; true >"$mark") 2>/dev/null; then
            if [ -e "$mark" ]; then
                echo 'tam-balm: not started: it is running, or did not end cleanly.'
                echo 'To start it by hand:        tam-balm --login'
                printf 'To start it at login again, remove %s after it stops.\n' "$mark"
            else
                printf 'tam-balm: not started: cannot write %s\n' "$mark"
            fi
            exit 0
        fi
        echo 'tam-balm starts now. Exit its last terminal to return to this prompt.'
        echo 'If tam-balm stops responding, this prompt returns automatically.'
        if command "$balm" --login; then
            rm -f "$mark"
        fi
        exit 0
    )
}
tam_balm_at_login
unset -f tam_balm_at_login tam_balm_legacy_login
