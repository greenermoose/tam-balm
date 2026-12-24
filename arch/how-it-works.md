# How it works

## The login session (`src/session.c`)

logind lends `tam-balm` the VT, the graphics card and the input devices
through `libtam-session`. While it holds the VT, the kernel does not draw
the console or read the keyboard. When the connection to logind closes,
for any reason, logind puts both back.

libtam's blocking calls can read logind's signals while they wait for an
answer, so every such call is followed by a deferred dispatch.

## Displays (`src/card.c`)

Each display has two buffers in memory the kernel provides ("dumb
buffers"). One is on screen; the next frame is drawn into the other, and
an atomic page flip swaps them at the next refresh. At most one flip is on
its way at a time, and its event carries a serial number, so an event from
before a VT switch is never mistaken for a new one.

The first picture is drawn before the display's mode is set, so it does
not start black. Routing starts from what the kernel uses now, so a
display that keeps its controller need not retrain.

On a VT switch away, nothing more is sent to the card. On the way back the
mode is set again with the newest picture. If the card is not ours yet,
logind's message that it gave the card back tries again.

## The terminal (`src/console.c`)

A program on a pseudo-terminal, and libtam's screen for it. Each buffer
has its own list of rows it still lacks, so only changed rows are drawn.
Display memory is slow to read, and blending text reads what is behind
it, so each row is finished in a small strip and then copied out.

## Workspaces (`src/workspace.c`)

Which of nine terminals each display shows, in the Set, Mirror and
Separate modes, with tam-pane's rules. It is plain data with no display
code, and displays are known by an id so a choice follows its display.
The program does not use it yet: that comes with several displays.

## Input (`src/input.c`)

libinput reads the devices. Plugging in and out comes from udevd's own
messages, after it has described the device. A key held on two keyboards
is one key.
