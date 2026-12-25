# tam-balm roadmap

`tam-balm` is Tamlinux's own text console: after login it takes over the
displays and gives each program a full-screen terminal.

- **Current version:** `0.0.9` (branch `dev`)
- **Progress:** one display, one shell and the keyboard work; Fred tried
  0.0.1 on a real display. Every display (0.1.0) is under
  way: every display gets terminals and workspaces (0.0.3), also when plugged
  in while running (0.0.4). A status line and
  the other modes are in (0.0.6), and blanking
  (0.0.7). Fred's trial is left. Ahead of it, 0.0.8 starts the mouse with
  scrolling back.
- **Versioning:** each minor version ends with something to try.

## Phase summary

| Phase | Versions | Goal | Plan | Status |
| --- | --- | --- | --- | --- |
| **PH01** | 0.0.x to 0.5.x | A text console for daily work | [P01-console.md](plans/P01-console.md) | In progress |

## Decided

Fred decided these on 2026-12-24:

- `tam-balm` is its own repository, not a text mode of `tam-pane`.
- It runs `tam-clam`. Bash stays the login and recovery shell.
- Each display shows one full-screen terminal. No window splits for now.
- It may use `libinput`.
- It is side work that blocks no Tamlinux version.
- Root starts it by typing `tam-balm`. It never starts by itself for root.

## Phases and milestones

### Phase PH01: The console (0.0.x to 0.5.x) — [P01-console.md](plans/P01-console.md)

| Version | Milestone | Status |
| --- | --- | --- |
| **0.0.1** | One display, one shell, keyboard, VT switching | Done (2026-12-24) |
| **0.1.0** | Every display: focus, workspaces, Set, Mirror and separate modes, unplugging, blanking | Planned |
| **0.2.0** | Mouse, selection and scrollback | Started: scrollback (0.0.8) |
| **0.3.0** | Hand the displays to `tam-desktop` and back; PrtSc; `pkexec` prompts | Planned |
| **0.4.0** | Start at login, with Fred's approval, a rollback point and an undo script | Planned |
| **0.5.0** | `slowhp`, `toughbook` and Alpine | Planned |

## How a milestone is done

A milestone is done when its acceptance checks in the phase plan pass and
Fred has tried the build. When a milestone lands, bump `VERSION`, update
the phase plan's status, and update this roadmap in the same change.
