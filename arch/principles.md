# Design principles

- **The way back always works.** However `tam-balm` ends, you get the text
  console and a working keyboard. It takes the keyboard before the
  picture, blocks no VT switch, and leaves cleanup after a crash to logind
  and the kernel. A check for each way of ending is in `tests/vm.lua`.
- **One job.** It gives each program a full-screen terminal. Programs may
  divide their screen; `tam-balm` does not.
- **Asleep unless something happened.** No polling and no blinking. The
  only timers are key repeat, the one that blanks the next idle display,
  and the limit on a program that asks for the picture to be held.
- **State stays with its owner.** Each part changes only its own struct
  (see data-structures.md). Terminals never depend on a display or on the
  session, so they outlive both.
- **No timers for races.** Wait for the event that says a device or a
  display is ours, never for a delay.
- **Small.** The target is half the memory of `tam-pane` with one
  `tam-last`, or less. `make test-vm` fails above it.
- **Tested without hardware.** Displays, input messages and the terminal
  each run in unit tests; the whole program runs in a virtual machine.
