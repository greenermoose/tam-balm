# P03: Start at login

- **Status:** done. Fred tried 0.3.2 on 2026-12-26; 0.4.0 is that code.
- **Goal:** Fred logs in on a text console and is in `tam-balm`, and can
  always get to Bash instead.
- **Versions:** 0.3.1 to 0.4.0.

## Decided

Fred, 2026-12-24: for Fred's user only, with approval, a rollback point and
an undo script. Bash stays the login shell. Closing the last terminal
returns to Bash and does not log out. It never starts by itself for root.

## Slices

### 0.3.1: Start it, if asked to

- **Status:** done, 2026-12-26. The script is installed to
  `PREFIX/share/tam-balm/at-login.sh`. With no `~/.bash_profile`,
  `login-on.sh` makes one, unless `~/.profile` or `~/.bash_login` exists:
  then it refuses, because Bash would stop reading that file.
- **Files:** new `config/at-login.sh`, `tools/login-on.sh` and
  `tools/login-off.sh`, the Makefile, `tests/command.sh`, `tests/vm.lua`.
- **Work:** `at-login.sh` is read by Bash at login. It starts `tam-balm`
  only in an interactive login shell, on `/dev/tty` and a number, not as
  root, not over ssh, not inside `tam-balm` or a desktop, and only when
  `tam-balm` is installed. It runs it as a command, never with `exec`, so
  Bash is there when it ends. `login-on.sh` copies `~/.bash_profile` and
  adds one line at its end; `login-off.sh` takes out only that line. Both
  may be run twice, need no root, and have names short enough to type.
- **Tests:** each condition by itself, with stand-ins for `tty`, `id` and
  `tam-balm`. On, on, off leaves the file as it was, byte for byte. In the
  VM: log in, `tam-balm` is there; close the last terminal, Bash is there.
- **Done when:** those pass. Do not run `login-on.sh` on Fred's account.

### 0.3.2: Bash, when it goes wrong

- **Needs:** 0.3.1.
- **Files:** `config/at-login.sh`, `tests/command.sh`, `tests/vm.lua`.
- **Work:** `at-login.sh` leaves a mark in `XDG_RUNTIME_DIR` before it
  starts `tam-balm` and removes it after a clean end. When the mark is
  there at login, it stays in Bash and says why, and how to start
  `tam-balm` by hand. So after a crash, or a hang left by logging in on
  another VT, the next login is always Bash.
- **Tests:** in the VM: `tam-balm` missing, failing at once, killed, and
  stopped with `SIGSTOP` and left for another VT. Each ends at a Bash that
  answers.
- **Done when:** those pass.
- **Also:** `tam-balm` exits 0 when its last shell exits, whatever the
  shell's last command returned (Fred, 2026-12-26). It stays nonzero for
  `-e PROGRAM`, signals, its own failures, and 126 or 127.
- **Limit:** the mark goes when the user has logged out everywhere, or on
  reboot, so the login after that starts `tam-balm` again.

### 0.4.0: Fred's trial

A login change: one step at a time, with Fred's approval, on a machine with
another way in.

1. Run `login-on.sh`, log out and in: `tam-balm` is there.
2. With it running, log in on a second VT: Bash, with the reason.
3. Exit the last shell: Bash is there, still logged in.
4. Run `login-off.sh`, log out and in: only Bash.

## Acceptance

As in P02. A login never ends without a shell that answers.

## Risks

- A mistake here can lock Fred out. That is why Bash stays the login shell,
  nothing uses `exec`, and every failure is tried in the VM first.
- A hung `tam-balm` keeps the keyboard: Ctrl+Alt+F3 does nothing (seen in
  the VM). Get out with Alt+SysRq+R, then Ctrl+Alt+F3, or over ssh. Check
  one of these works before 0.4.0.
