# R1: The plan and all code at 0.1.4

- **Date:** 2026-12-25
- **Reviewer:** Claude Code 2.1.358, claude-opus-5-6
- **Revision:** 45c254c
- **Scope:** all of `src/`, `include/`, `tests/`, the plan, the roadmap and
  `arch/`. Not libtam.

## Summary

The direction is right: small, no polling, no root, and it always gives the
text console back. The code is good. It had four faults, all rare, and one
file that did too much. The plan was right up to 0.2.0 and too thin after
that for another agent to work from.

## Findings

### 1. A drag onto a display of another height marks the wrong row (medium)

- **Where:** `cell_of`, `src/main.c`
- **What:** the displays' bottom edges are level, but the row was counted
  from the top of the display under the pointer.
- **Evidence:** `tests/test_gesture.c` fails four checks without the fix.
- **Fix:** add the difference in height.
- **Status:** fixed in 7d5e4ff; tested since adcab90

### 2. A keyboard is missed when udevd's messages overflow (low)

- **Where:** `on_uevent`, `src/input.c`
- **What:** a new device was then not seen until the next VT switch.
- **Evidence:** by reading. No test makes the kernel drop messages.
- **Fix:** look through the devices again after an overflow.
- **Status:** fixed in 7d5e4ff, without a test of its own

### 3. One display that cannot be used stops the start (medium)

- **Where:** `start`, `src/main.c`
- **What:** plugged in later, the same display was only skipped.
- **Evidence:** by reading. `tests/test_desk.c` checks that the others are
  kept; nothing checks the start itself.
- **Fix:** say so, and go on with the others.
- **Status:** fixed in 7d5e4ff

### 4. A linked `displays` file is ignored without a word (low)

- **Where:** `tb_order_load`, `src/order.c`
- **What:** a linked `tam-balm.ini` works.
- **Evidence:** a linked file gave no names, the same file two.
- **Fix:** follow links, and report a file that cannot be read.
- **Status:** fixed in 7d5e4ff

### 5. `make test-vm` can fail when nothing is wrong (medium)

- **Where:** the VT switch check, `tests/vm.lua`
- **What:** the picture to compare with was taken before the shell had
  answered. It failed three times out of three for this review.
- **Fix:** wait until two pictures in a row are the same.
- **Status:** fixed in 7d5e4ff

### 6. `main.c` has 1,401 lines, and its mouse rules no unit test (low)

- **Where:** `src/main.c`
- **What:** the next largest file has 455. Finding 1 hid there.
- **Fix:** split it by what it does, and test the mouse's part.
- **Status:** fixed in adcab90

### 7. The same thing said in several places (low)

- **Where:** three ways to open displays in `src/card.c`; two settings paths
  in `src/config.c`; four checks for a blank display in `src/main.c`
- **Fix:** one of each.
- **Status:** fixed in a25e959

### 8. Slices after 0.2.0 cannot be handed on (medium)

- **Where:** `plans/P01-console.md`
- **What:** a line each, with no files, traps, tests or end.
- **Fix:** a plan for each phase, and a version for each slice.
- **Status:** fixed: P02, P03 and P04

## Limits

- Nothing was run on real hardware.
- gcc's `-fanalyzer` warned only about `src/card.c`; reading showed those
  warnings to be wrong.
- Moving the keyboard to another display redraws both displays whole. That
  may be worth improving; measure it first.
