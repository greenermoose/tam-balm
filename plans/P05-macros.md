# P05: Text macros

- **Status:** 0.4.4 is built and checked; Fred's trial is left.
- **Goal:** Meta+Alt and a key types that macro's text in `tam-balm`, from
  the same files as `tam-pane`.
- **Version:** 0.4.4. This is KB30 in the `tamlinux` repository's
  `plans/P40-keyboard-actions.md`.

## What it does

- `src/macros.c` reads the action files through `libtam-actions`, as
  `tam-pane` does, and finds the `editor` action for a key: by its place
  (`code:N`) first, then by what it types on its own in the layout.
- It types on the press. `tam-pane` waits for the release because it sends
  other programs keys while yours are held; here the text goes straight to
  the terminal.
- Text on one line goes as typing. Text with a line break or other control
  character goes as a bracketed paste, or not at all when the program has
  not asked for bracketed paste, since each line would run.
- Nothing goes to a program that hides typing but still reads whole lines,
  which is how programs ask for a password.
- The user's file is watched (`tam_watch`, no timer). A mistake in it keeps
  the last good macros and shows the file and line on the status line.

## Left out

- Sequences, templates and commands. A template's chord says so on the
  status line. The other actions' keys go to the program.
- The `actions.d` folders are read with the user's file, but not watched.
  Neither is the user's file when `~/.config/tamlinux` did not exist at the
  start.

## Acceptance

`make test` (`tests/test_macros.c`), `make sanitize` and `make test-vm`
pass. Then Fred tries Meta+Alt+C and a macro of two lines.

## Dependencies

`libtam-actions.a`, which libtam's plain `make install` installs.

## Risks

- A program that hides typing in raw mode and asks for a password looks like
  any editor, so a macro would be typed into it.
