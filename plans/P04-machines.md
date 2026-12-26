# P04: Other machines

- **Status:** in progress. Touchpads landed early as 0.2.7.
- **Goal:** `tam-balm` works on Fred's laptops and on Alpine.
- **Versions:** 0.4.1 to 0.5.0.

## Slices

### 0.4.1: Touchpads

- **Status:** done, 2026-12-25 (landed early as 0.2.7).
- **Files:** `src/input.c`, `src/gesture.c`, `tests/test_input.c`,
  `tests/test_gesture.c`.
- **Work:** turn on tapping, and turn off the touchpad while typing, when
  the device can, as `tam-pane` does (`src/backend/input_device.c`).
  Two fingers scroll: handle `SCROLL_FINGER` and `SCROLL_CONTINUOUS`, which
  give distances and not notches. Gather them until they make a row. Lifting
  the fingers sends a zero, which drops what is left. Programs that ask for
  the mouse get one report for each notch's worth.
- **Tests:** unit tests for the gathering, in both directions, with a change
  of direction and a lift. The VM has no touchpad.
- **Done when:** those pass, and the wheel tests are unchanged.

### 0.4.2: Alpine

- **Files:** `Makefile`, `src/input.c`, `tests/vm.lua` or a second machine.
- **Work:** build with musl; run with elogind and OpenRC; decide what to do
  with no udevd. libinput needs what udev knows about a device, so without
  it there may be no keyboard at all: then `tam-balm` must say so and leave
  the text console alone. Find out first, and write what was found here
  before changing code. Use an Alpine system that is already on the test
  machine; do not fetch one again.
- **Done when:** `make test` passes with musl, and in a VM `tam-balm` starts
  with udevd and refuses politely without.
- **Open point for Fred:** require udevd on Alpine, or find another way?
  Ask after the first part is known.

### 0.4.3: A Grow recipe

- **Only on Fred's word:** `tam-balm` blocks no Tamlinux version, and this
  puts it in one. Work in the `tam-bud` repository.
- **Work:** add `tam-balm` to Grow's list of programs, after libtam and
  before `tam-stem`, with libinput as a dependency.
- **Done when:** Grow's tests pass and a grown system has `tam-balm`.

### 0.5.0: Fred's trial

On each laptop: log in, start `tam-balm`, and try the touchpad (move, tap,
two fingers), the text size, closing the lid and opening it, and the desktop
and back.

## Acceptance

As in P02, on each kind of machine.

## Risks

- Older graphics chips may lack atomic mode setting, which `tam-balm`
  needs. Check that before the trial, with a script that only reads.
