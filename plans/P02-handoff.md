# P02: To the desktop and back

- **Status:** done, 2026-12-26, with 0.3.0. Fred tried 0.2.8 with
  `tam-stem` 0.3.24 on real hardware: all checks passed.
- **Goal:** Start the graphical desktop from `tam-balm` with a command, and
  come back to the same shells.
- **Versions:** 0.2.1 to 0.3.0, and `tam-stem` 0.3.19.

## Decided

Fred, 2026-12-25: the desktop starts from a command, not a key. Type
`tam-desktop`, or choose Desktop in the `go` menu, which already runs it.

## How it works

1. `tam-balm` listens on a private socket and names it in
   `TAM_BALM_SOCKET`, which its programs inherit.
2. `tam-desktop`, on a pseudo-terminal with that variable set, connects,
   sends `desktop` and a newline, and waits for one line of answer.
3. `tam-balm` gives back the input devices, the displays and the session.
   Its terminals run on: it still reads what their programs write.
4. `tam-balm` runs `tam-desktop` on the VT it was started from. There
   `tam-desktop` makes all the checks it makes today.
5. When that ends, `tam-balm` takes the session, displays and devices
   again, draws the same terminals, and answers `ok`, or `error` and the
   reason. The waiting `tam-desktop` prints the reason and exits.

From a plain text login nothing changes: `TAM_BALM_SOCKET` is not set.

## Slices

One slice for each session. Take the first that is ready. 0.2.5 and 0.2.6
depend on nothing here; if one lands early, it takes the next free version
and the rows in ROADMAP.md are renumbered in the same commit.

### 0.2.1: Give the displays back and take them again

- **Status:** done, 2026-12-25.
- **Files:** `src/seat.c`, new `src/handoff.c` and
  `include/tam-balm/handoff.h`, `src/main.c`, `src/session.c`, `Makefile`,
  `tests/vm.lua`.
- **Work:** `SIGUSR1` makes `tam-balm` give everything back with
  `tb_seat_close()`; a second one takes it again with `tb_seat_open()`.
  The signal is only for the test, and 0.2.4 removes it.
- **Traps:**
  - A new `tb_card` counts its generations from the start, so
    `tb_desk_set_displays()` may take a new display for the old one and
    not redraw it. Keep the count across a handoff.
  - Call `tb_gesture_leave()` and `tb_keyboard_leave()` before giving the
    devices up, as `on_active(false)` does.
  - `tb_seat_open()` fails when another VT is in front. That is right at
    the start and wrong here: the user may be elsewhere when the desktop
    ends. Take the session, then wait for the VT to come back.
  - Displays may have been plugged in or out in between. All of them may
    be gone: then `tam-balm` takes the card all the same and waits.
  - Opening the input devices again forgets the lock lights; set them.
- **Tests:** in the VM, on one and three displays: the text console is back
  and answers; the shells keep their process ids; output written meanwhile
  is there afterwards; mode, workspaces and focus are the same. Then a
  second `tam-balm` runs and ends in between, which proves that the session
  was free. Then come back while another VT is in front.
- **Done when:** those pass, and twenty handoffs in a row leave the same
  number of open files and the same memory.

### 0.2.2: Click and hover on the workspace numbers

- **Status:** done, 2026-12-25. Asked for by Fred; not part of the handoff.
  The planned slices after it moved up one version.
- **Work:** a left click on a workspace's number in the status line shows it,
  as `Meta+<number>` does. The number under the pointer is drawn lighter.

### 0.2.3: The mode name: hover, and only with two displays

- **Status:** done, 2026-12-25. Asked for by Fred.
- **Work:** the mode name is drawn lighter under the pointer, as the numbers
  are. With one display it is not shown: there is nothing to choose.

### 0.2.4: The socket, and running the desktop

- **Status:** done, 2026-12-25.
- **Needs:** 0.2.1.
- **Files:** `src/handoff.c`, `src/main.c`, `src/console.c` for the
  variable, `tests/test_handoff.c`, `tests/vm.lua`.
- **Work:** steps 1 to 5 above. Use `tam_runtime_dir`, `tam_sock_listen`
  (mode 0600) and `tam_sock_peer_uid`; refuse any other user. One request at
  a time; a second is told the desktop is already running. The request
  names nothing to run: `tam-balm` runs only `tam-desktop`, from its own
  `PATH`. Remove `SIGUSR1`.
- **Traps:**
  - `tam_sock_read_line()` blocks. Read a request without waiting, through
    the loop, so that a silent client cannot stop the screen.
  - `tam-desktop` insists that its input, output and errors are all the VT,
    and that it is in the foreground group. Leave it in `tam-balm`'s
    process group, and ignore `SIGINT` and `SIGQUIT` until it ends: before
    graphics start, Ctrl+C reaches both.
  - The child must get back the default `SIGPIPE` and the signal mask
    `tam-balm` was started with, and must not get `TAM_BALM_SOCKET`.
  - `tam-desktop`'s own message is on the VT, where `tam-balm` soon covers
    it. Give it a pipe, numbered in `TAM_BALM_REPORT_FD`, to write the
    message to as well. Without a message, report the exit status.
  - On `SIGTERM` or `SIGHUP`, send the child `SIGTERM`, wait for it, then
    end.
- **Tests:** a stand-in `tam-desktop` in the VM checks its terminal, group,
  signals and environment, takes the session by running a second
  `tam-balm`, and ends with 0, with an error, and by a signal. Unit tests
  cover a bad request, a second one, a client that says nothing and one
  that leaves early.
- **Done when:** those pass, and idle wake-ups are still none.

### tam-stem 0.3.19: `tam-desktop` asks tam-balm

- **Status:** done, 2026-12-25 (landed as `tam-stem` 0.3.24; fixes B3–B7
  took 0.3.19–0.3.23).
- **Needs:** 0.2.4 on `dev`. Work in the `tam-stem` repository.
- **Files:** `src/desktop/session/console.lua`,
  `tests/test_console_desktop.lua`, `src/desktop/session/desktop` for the
  help text.
- **Work:** when `TAM_BALM_SOCKET` is set and the terminal is not a VT, ask
  as in step 2 and print the answer. Otherwise go on as today. On an error,
  also write the message to `TAM_BALM_REPORT_FD` when that is set. Take
  both variables out of the desktop's environment.
- **Tests:** a small server in the test gives `ok`, `error`, nothing, and
  an early close. A socket that is gone gives a clear message.
- **Done when:** its tests pass, and `make test-vm` here passes with the
  real `tam-desktop` and a stand-in `tam-pane-session`.

### 0.2.5: PrtSc

- **Status:** done, 2026-12-25.
- **Files:** new `src/shot.c`, `src/keys.c`, `src/keyboard.c`, a unit test,
  README.
- **Work:** PrtSc saves what the display with the keyboard shows, as a PNG
  named like the desktop's: `screenshot-<date>_<time>-XXXXXX.png`, in
  `TAMLINUX_SCREENSHOT_DIR`, else the Pictures folder. The status line
  says where it went until the next key.
- **Traps:** libtam has no PNG writer. A new library needs Fred's approval;
  text on a plain background needs only runs, so fixed Huffman codes and a
  row filter in a hundred lines will do. Copy the picture first and write
  the file in a child, so that the screen does not wait for the disk.
- **Done when:** a unit test reads the PNG back, pixel for pixel, and the
  VM's file matches QEMU's own picture of the screen.

### 0.2.6: Passwords for `pkexec`

- **Status:** done, 2026-12-25.
- **Files:** `tests/vm.lua`, `README`.
- **Work:** find out what already works. `pkexec` and `pkttyagent` ask on
  the program's own terminal, and `tam-stem`'s `tam-pkexec` (0.3.16) works
  around the refusal seen on a text console. In the VM, run polkit, give
  the test user a password, and try both inside `tam-balm`.
- **Done when:** a VM check gives the right password to `tam-pkexec` and
  runs a command as root, and a wrong one is refused. If plain `pkexec`
  fails here as it does on the text console, say so in README.
- **Result:** `tam-pkexec` works inside `tam-balm` with no code changes:
  the right password runs the command as root (`rc=0`) and a wrong one is
  refused (`rc=127`). Plain `pkexec` is refused (`rc=127`, Not authorized)
  as on a text console, now documented in `README`.

### 0.3.0: Fred's trial

- **Status:** done, 2026-12-26. Fred tried `tam-balm` 0.2.8 with `tam-stem`
  0.3.24 on real hardware: all six items (plus status-line hover and click)
  passed.

Install after Fred asks, together with the matching `tam-stem`. First write
a script that guides Fred through the trial and records each answer with the
exact versions:

1. Type `tam-desktop`: the desktop appears. Log out: the same shells are
   back.
2. The same with Desktop in `go`.
3. Switch to another VT and back, three times.
4. Unplug a display and plug it in again.
5. Kill `tam-balm` from another VT: the text console is back and works.
6. PrtSc: the picture is what was on the screen.

## Acceptance

`make test`, `make sanitize` and `make test-vm` pass at every version. The
memory and the idle wake-ups in P01 do not rise.

## Dependencies

None added.

## Risks

- If `tam-balm` dies while the desktop runs, its shells die with it, but
  the desktop goes on.
- If the session cannot be taken again, `tam-balm` ends with the reason,
  and its shells end too. `tam-desktop` waits for graphics to stop before
  it returns, so this should not happen; the VM tests it.
