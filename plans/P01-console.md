# P01: The console

- **Status:** done, 2026-12-25, with 0.2.0. Fred tried 0.1.8 with the mouse:
  "Everything in the trial works." Before that, 0.0.1 on one 2560 x 1440
  display (amdgpu) and 0.0.9 on three displays on 2026-12-24: "All works".
- **Goal:** An easy-to-use Tamlinux workstation from a text interface,
  using far less memory than the graphical desktop.
- **Versions:** 0.0.1 to 0.2.0. What follows is in [P02](P02-handoff.md),
  [P03](P03-login.md) and [P04](P04-machines.md).

## Target

`tam-pane` with one `tam-last` and no dock uses 73.2 MB on one headless
display (2026-12-24). `tam-balm` must use half of that or less, 36.6 MB,
and wake no more when idle. If 0.0.1 had missed this, the work would have
stopped there.

| Version | Memory (Pss) | Idle | Where |
| --- | --- | --- | --- |
| 0.0.1 | 5.0 MB | No wake-ups in 5 s | Virtual machine, 1280 x 720 |
| 0.1.4 | 5.2 MB | No wake-ups in 5 s, also blank | Virtual machine, 1280 x 720 |
| 0.1.4 | 6.2 MB | No wake-ups in 5 s | Three 1024 x 768 virtual displays |
| 0.1.7 | 5.1 MB | No wake-ups in 5 s, also blank | Virtual machine, 1280 x 720 |
| 0.1.7 | 6.2 MB | No wake-ups in 5 s | Three 1024 x 768 virtual displays |

Pss leaves out display buffers, for `tam-pane` too. `tam-balm` needs two
per display at 4 bytes per pixel: 29.5 MB at 2560 x 1440.

## Versions

- **0.0.1, one display.** Take the VT, the display and the keyboard; run
  `tam-clam`; return to the text console however it ends.
- **0.1.0, every display.** Each at its own resolution and text size.
  Nine workspaces with one terminal each; opening an empty one starts
  `tam-clam`. Set, Mirror and separate modes with `tam-pane`'s rules and
  keys. It opens in the mode used last, and in Set mode the first time.
  `tam-pane` has no key for the mode; `tam-balm` uses `Meta+Shift+M`
  (Fred, 2026-12-24).
  When displays of different sizes show one terminal, it uses the rows and
  columns that fit them all. A status line shows the workspace and mode.
  Unplugging a display and blanking an idle one work one display at a
  time. A display blanks after five idle minutes by its own time, set in
  `tam-balm.ini` (Fred, 2026-12-24).
- **0.2.0, mouse.** Click to focus a display, wheel to scroll, drag to
  select, click the status line to change mode. Programs that ask for the
  mouse get it.
  Done in 0.1.1: the pointer and click to focus. The displays' bottom
  edges count as level, since a text console is told no positions.
  Done in 0.1.2: drag, double and triple click copy to a buffer the nine
  terminals share; a click and Ctrl+Shift+V paste. Shift marks in a
  program that has the whole screen or asks for the mouse. There is no
  clipboard shared with the desktop.
  Done in 0.1.3: the keyboard goes with the pointer when it crosses to
  another display (Fred, 2026-12-24), not while text is being marked.
  Done in 0.1.4: a click on the mode in the status line changes it, and
  programs that ask for the mouse get buttons, dragging, movement and the
  wheel. Shift keeps the mouse for `tam-balm`.
- **0.1.5 to 0.1.7, review.** Four faults fixed, less code, and `main.c`
  split into its parts ([R1](../reviews/R1-whole-program.md)).
- **0.1.8, right click pastes.** Decided by Fred, 2026-12-25: the middle
  button is hard to press on many mice, so `tam-balm` uses it for nothing.
  It still goes to a program that asks for the mouse, as the right one does.

## Fred's trial for 0.2.0

Done, 2026-12-25: all six work. One trial, of 0.1.8, with a real mouse and three displays. The virtual
machine has checked that each of these works; Fred says whether it feels
right.

1. Move the mouse to another display and type: the text goes there.
2. Drag over text, off the side onto another display and back; right click
   pastes it.
3. Double click a word, triple click a line.
4. Scroll back with the wheel, also in the middle of a drag.
5. In a program that uses the mouse, click and scroll; then hold Shift and
   mark text.
6. Click the mode in the status line.

## Acceptance

`make test`, `make sanitize` and `make test-vm` pass at every version.

## Risks

- A display that jitters after waking on the graphical desktop may do it
  here too: the cause is below both programs.
- Errors printed while `tam-balm` has the display appear only after it
  ends.
