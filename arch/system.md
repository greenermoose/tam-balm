# tam-balm in a running system

Who `tam-balm` talks to, and how. Drawn on 2026-12-25 from 0.1.7. The
inside of the program is in [how-it-works.md](how-it-works.md) and
[data-structures.md](data-structures.md).

Conventions, as in the maps of the `tamlinux` repository:

- Every arrow is labelled with one relationship.
- Solid means it exists today. Dashed (`-.->`) means planned.
- The list under the diagrams holds the same facts for text readers.

## Overview

```text
 you: keyboard, mouse                                  you: displays
        |                                                    ^
        | events                                    pictures |
+-------v----------------------------------------------------+-------+
| KERNEL    evdev /dev/input/*     VT /dev/ttyN     KMS /dev/dri/*  |
|           fbcon: boot messages, login prompt, recovery             |
+-------+-------------------------+--------------------------+-------+
        | plugging                | VT in front or away      |
+-------v--------+       +--------v---------+                |
| udevd          |       | logind (elogind) |                |
+-------+--------+       +--------+---------+                |
        | devices come and go     | lends the devices        | draws on
+-------v-------------------------v--------------------------+-------+
| tam-balm, as you, on the VT where you logged in                    |
|   seat     session, card, displays, input devices                  |
|   desk     nine terminals, one view for each display               |
|   keyboard, gesture: what a key and the mouse do                   |
|   libtam (loop, vte, keymap, kms, session), libinput               |
+-------+------------------------------------------------------------+
        | one pseudo-terminal for each terminal
+-------v------------------------------------------------------------+
| tam-clam, and whatever you run in it                               |
+--------------------------------------------------------------------+
```

`tam-balm` is one ordinary process with your own rights. There is no
service, no setuid program, no Wayland, no GPU library and no window
system. When it ends, for any reason, fbcon and the login shell are back.

## Who talks to whom

```mermaid
flowchart TD
    classDef future stroke-dasharray: 5 5;

    subgraph kernel["Linux kernel"]
        evdev["evdev<br/>/dev/input/event*"]
        kms["KMS<br/>/dev/dri/card*"]
        fbcon["fbcon and the VT<br/>/dev/ttyN"]
    end

    subgraph sys["System services (root)"]
        logind["logind<br/>systemd or elogind"]
        udevd["udevd"]
    end

    subgraph login["Your text login"]
        shell["bash<br/>login shell"]
    end

    subgraph balm["tam-balm"]
        seat["seat.c"]
        input["input.c<br/>libinput"]
        app["app.c, desk.c"]
    end

    subgraph programs["On pseudo-terminals"]
        clam["tam-clam"]
        any["terminal programs"]
        godesk["go: Desktop"]:::future
        ask["tam-desktop<br/>asking"]:::future
    end

    desktop["tam-desktop<br/>on the VT"]:::future
    pane["tam-pane-session"]:::future

    fbcon -->|shows the login of| shell
    shell -->|runs in the foreground| seat
    seat -->|D-Bus: takes control of the session from| logind
    logind -->|lends card and device files to| seat
    logind -->|says when the VT comes and goes to| seat
    logind -->|silences while tam-balm has the VT| fbcon
    seat -->|sets modes and flips pages on| kms
    kms -->|reports displays plugged in and out to| seat
    udevd -->|netlink: announces input devices to| input
    evdev -->|key and mouse events to| input
    input -->|keys and mouse actions to| app
    app -->|starts and draws| clam
    clam -->|runs| any
    clam -.->|runs| godesk
    godesk -.->|runs| ask
    ask -.->|private socket: asks for the desktop| seat
    seat -.->|gives the displays back, then runs| desktop
    desktop -.->|execs| pane
```

## The links

- **bash to tam-balm.** You type `tam-balm`. It refuses to start anywhere
  but on a text console, because only there can it have the display. The
  login shell waits until it ends, and is the way back.
- **tam-balm to logind** (D-Bus, `src/session.c` over `libtam-session`).
  It takes control of the login session, then borrows the graphics card and
  each input device from it. That is why it needs no root. Only one program
  can have control, so `tam-balm` and `tam-pane` cannot share a session's
  displays. When the connection closes, logind takes everything back.
- **logind to the VT.** While a program has control, the VT neither draws
  text nor reads keys. Switching VTs is announced in both directions, and
  `tam-balm` does not hold it up.
- **tam-balm to KMS** (`src/card.c` over `libtam-kms`). Two buffers in
  ordinary kernel memory for each display, drawn by the CPU and swapped at
  the next refresh. The kernel also says when a display is plugged in or
  out.
- **udevd to tam-balm** (netlink, `src/input.c`). It tags input devices in
  `/run/udev/data` and announces hotplug events. Without udevd, libinput
  cannot open keyboards, so `tam-balm` refuses before touching the display.
- **evdev to tam-balm** (`src/input.c`, libinput). Every key and mouse
  event, while its VT is in front.
- **tam-balm to tam-clam** (`src/console.c` over `libtam-vte`). Each
  terminal is a program on its own pseudo-terminal, like in `tam-last`.
  `SHELL` is `tam-clam`; bash stays the login and recovery shell.
- **Bash to tam-balm** (`config/at-login.sh`). Where the user has turned it
  on with `tools/login-on.sh`, a text console login runs `tam-balm` as a
  command; Bash is there when it ends.
- **Files.** `~/.config/tam-balm/tam-balm.ini` and
  `~/.config/tam-balm/displays` are read;
  `~/.config/tamlinux/actions`, which holds the text macros, is read and
  watched; `~/.local/state/tam-balm/mode` is
  read and written.

Planned for 0.3.0 ([P02](../plans/P02-handoff.md)):

- **go to tam-desktop.** The `go` menu already lists Desktop and runs
  `tam-desktop`; typing `tam-desktop` does the same.
- **tam-desktop to tam-balm.** On a pseudo-terminal `tam-desktop` cannot
  start graphics, so it asks `tam-balm` over a socket only you can open.
- **tam-balm to tam-desktop.** `tam-balm` gives the session, the displays
  and the input devices back, and runs `tam-desktop` on the real VT. When
  the desktop ends, `tam-balm` takes them again, with the same shells.

## Beside the desktop

`tam-pane` is the graphical way to use the same displays, and `tam-balm`
the text way. They never run on one VT at the same time. Both take the
session from logind through `libtam-session`, find a card's displays with
`libtam-kms`, and show terminals with `libtam-vte`: `tam-last` draws them in
a Wayland window, `tam-balm` on the whole display.
