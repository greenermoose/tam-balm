# tam-balm roadmap

`tam-balm` is Tamlinux's own text console: after login it takes over the
displays and gives each program a full-screen terminal.

- **Current version:** `0.4.15` (branch `dev`)
- **Progress:** PH01 (0.1.0, 0.2.0) and PH02 (0.3.0, to the desktop and
  back) are done. From PH04, touchpad tapping, disable-while-typing and
  two-finger scrolling landed early (0.2.7), and Alpine support (musl
  build/tests, OpenRC + elogind VM, prompt refusal without udevd) landed
  early (0.2.8). PH03, start at login, is done (0.4.0). Text macros (PH05)
  are built (0.4.4) and wait for Fred's trial. Login hang recovery is in
  0.4.5 for the Tamlinux 0.9.3 default. 0.4.6 adds the version and a
  close X to the status line. 0.4.7 shows each display's tags there, with
  hover help, renames Separate to Wend, and waits for Fred's trial. 0.4.8
  renames Set to Tuple, 0.4.9 reads shared key repeat settings, 0.4.10
  adds the centered date/time clock with calendar hover and right-click
  format cycling, 0.4.11 adds Meta+Left and Meta+Right to move focus
  between displays, and 0.4.12 adds a far-left Go menu on the top bar
  (Meta+Space or click) to launch commands, start tam-desktop, or quit.
  0.4.13 adds the file viewer to that menu, and 0.4.14 and 0.4.15 always ask
  tam-file and tam-edit for text there.
- **Versioning:** each minor version ends with one short trial by Fred. The
  versions before it are slices that need nothing from Fred.
- **To do the next slice:** take the first Planned row whose needs are met,
  and read its section in the plan: files, traps, tests, and when it is
  done.

## Phase summary

| Phase | Versions | Goal | Plan | Status |
| --- | --- | --- | --- | --- |
| **PH01** | 0.0.1 to 0.2.0 | A text console on every display, with a mouse | [P01-console.md](plans/P01-console.md) | Done (2026-12-25) |
| **PH02** | 0.2.1 to 0.3.0 | To the desktop and back | [P02-handoff.md](plans/P02-handoff.md) | Done (2026-12-26) |
| **PH03** | 0.3.1 to 0.4.0 | Start at login | [P03-login.md](plans/P03-login.md) | Done (2026-12-26) |
| **PH04** | 0.4.1 to 0.5.0 | Laptops and Alpine | [P04-machines.md](plans/P04-machines.md) | Planned |
| **PH05** | 0.4.4 | Text macros, as in `tam-pane` | [P05-macros.md](plans/P05-macros.md) | Built; Fred's trial is left |

## Decided

Fred decided these on 2026-12-24:

- `tam-balm` is its own repository, not a text mode of `tam-pane`.
- It runs `tam-clam`. Bash stays the login and recovery shell.
- Each display shows one full-screen terminal. No window splits for now.
- It may use `libinput`.
- It is side work that blocks no Tamlinux version.
- Root starts it by typing `tam-balm`. It never starts by itself for root.

And on 2026-12-25:

- The desktop starts from a command, not a key: `tam-desktop`, or Desktop in
  the `go` menu.
- Fred tests as little as possible: one short list at the end of a phase.
- `tam-balm` uses the middle mouse button for nothing: it is hard to press on
  many mice. A right click pastes.

## Phases and milestones

### Phase PH01: The console (0.0.1 to 0.2.0) — [P01-console.md](plans/P01-console.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.0.1** | One display, one shell, keyboard, VT switching | Done (2026-12-24) |
| **0.1.0** | Every display: focus, workspaces, Tuple, Mirror and Wend modes, unplugging, blanking | Done (2026-12-24) |
| **0.1.4** | The mouse: pointer, focus, copy and paste, scrolling, status line, reports to programs | Done (2026-12-24) |
| **0.1.7** | Review: four faults fixed, less code, `main.c` split, mouse rules under unit test | Done (2026-12-25) |
| **0.1.8** | Right click pastes; the middle button is not used | Done (2026-12-25) |
| **0.2.0** | Fred's trial of the mouse | Done (2026-12-25) |

### Phase PH02: To the desktop and back (0.2.1 to 0.3.0) — [P02-handoff.md](plans/P02-handoff.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.2.1** | Give the displays back and take them again, with the shells alive | Done (2026-12-25) |
| **0.2.2** | Click and hover on the workspace numbers in the status line | Done (2026-12-25) |
| **0.2.3** | Hover on the mode name; no mode shown on a single display | Done (2026-12-25) |
| **0.2.4** | A private socket, and running `tam-desktop` on the VT (needs 0.2.1; then `tam-stem` 0.3.19) | Done (2026-12-25) |
| **0.2.5** | PrtSc saves a picture | Done (2026-12-25) |
| **0.2.6** | `pkexec` passwords: test what works, fix what does not | Done (2026-12-25) |
| **0.3.0** | Fred's trial, with the checks on real hardware | Done (2026-12-26) |

### Phase PH03: Start at login (0.3.1 to 0.4.0) — [P03-login.md](plans/P03-login.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.3.1** | Start at login for a user who turns it on, with an undo script | Done (2026-12-26) |
| **0.3.2** | Bash after any failure (needs 0.3.1) | Done (2026-12-26) |
| **0.4.0** | Fred's trial, a login step with its own approval | Done (2026-12-26) |

### Phase PH04: Other machines (0.4.1 to 0.5.0) — [P04-machines.md](plans/P04-machines.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.4.1** | Touchpads: tapping and two-finger scrolling | Done (2026-12-25, landed early as 0.2.7) |
| **0.4.2** | Alpine: musl, elogind, with and without udevd | Done (2026-12-26, landed early as 0.2.8) |
| **0.4.3** | A Grow recipe, only on Fred's word | Planned |
| **0.5.0** | Fred's trial on `slowhp` and `toughbook` | Planned |

### Phase PH05: Text macros (0.4.4) — [P05-macros.md](plans/P05-macros.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.4.4** | Meta+Alt and a key types a macro (KB30) | Built (2026-12-27); Fred's trial is left |

## How a milestone is done

A slice is done when its "done when" in the plan is true and `make test`,
`make sanitize` and `make test-vm` pass. A minor version is done when Fred
has tried the build. In the same change, bump `VERSION`, README's version
line and this roadmap, and update the plan's status.
