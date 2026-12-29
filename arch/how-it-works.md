# How it works

What is outside the program is in [system.md](system.md).

## The parts

`src/main.c` reads the options, starts and ends. In between, five files
share one `struct tb_app`:

- `src/seat.c` takes the session, the card, the displays and the input
  devices, and gives them back. It lights, blanks and follows displays.
- `src/keyboard.c` decides whether a key is ours, an answer to a question
  or the program's.
- `src/gesture.c` does the same for the mouse.
- `src/app.c` draws, and listens to the terminals' programs.
- `src/handoff.c` listens on a private socket (`TAM_BALM_SOCKET`), gives
  the seat back, runs `tam-desktop` on the VT while the terminals run on,
  and takes the seat again when it ends.

The other files know nothing of them or of the event loop, except
`session.c` and `input.c`, which listen on it for their own devices.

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

Every connected display is opened. A display beyond what the card's
controllers can drive stays dark. A text console is told no positions, so
`src/order.c` reads their left-to-right order from the user's file.

The kernel reports when a display is plugged in or out. The card is then
read again: a display whose mode is unchanged keeps its buffers, and only
what differs is added, dropped or remade. A modeset that fails here
leaves what is lit, since another change is likely on its way. A change
made while another VT is in front is found on the way back.

## Blanking (`src/idle.c`)

Each output notes when the user last used it. One one-shot timer is set
for the display due next; a key press only notes the time, and the timer
works out the rest when it goes off. A blank display is left out of the
modeset, which turns its controller off and leaves the others as they are.
Nothing is drawn for it until it wakes, when the picture is drawn before
it is lit. `src/config.c` reads how long to wait.

## The terminals (`src/console.c`, `src/view.c`, `src/desk.c`)

A console is a program on a pseudo-terminal and libtam's screen for it. A
view draws one on a display, with a font for that display's resolution.
One terminal may be on several displays, so it does not keep lists of what
to redraw: it numbers its changes, and each of a view's two buffers
remembers the last number it drew. Only newer rows are drawn.
Display memory is slow to read, and blending text reads what is behind
it, so each row is finished in a small strip and then copied out.

The desk holds nine consoles and a view for each display. A terminal starts
when a workspace that covers it is chosen (an empty display says which
keys do that), or when a display comes to
show it through plugging. The keyboard follows its display, or goes left
if that display is gone. It takes the columns and rows
that fit every display showing it.

The top row of each display is the status line: the tags the display can
show, the one it shows, and the mode. A view draws it as one row of
terminal text, only when the whole display is redrawn, which any change to
it causes. Before drawing, the desk gives each view the help box for what
its pointer is on; the view draws it last, over the terminal's rows.

Scrolling back is libtam's scrollback. `src/console.c` takes PgUp, PgDn and
the wheel while the program has neither the whole screen nor the mouse,
and the status line says how far back the view is.

Meta+Shift+Q asks on every status line whether to quit. While it asks,
Enter quits, any other key stays and reaches no program, and only a VT
switch still works, which also drops the question.

## Workspaces (`src/workspace.c`)

Which of nine terminals each display shows, in the Tuple, Mirror and
Wend modes, with tam-pane's rules. It is plain data with no display
code, and displays are known by an id so a choice follows its display.
Meta+Shift+M goes to the next mode. `src/mode.c` saves it in
`~/.local/state/tam-balm/mode` and reads it at start; Tuple is the default.

## Input (`src/input.c`)

libinput reads the devices. Plugging in and out comes from udevd's own
messages, after it has described the device. When the kernel had to drop
some of those messages, `/dev/input` is read again. A key held on two keyboards
is one key. The wheel scrolls the terminal with the keyboard.

## Macros (`src/macros.c`)

`libtam-actions` reads the same action files as `tam-pane`. A key that is
not one of ours, wakes no display and answers no question is looked up
there. `tb_console_insert()` types the text, all of it or nothing: see
[P05](../plans/P05-macros.md) for when it refuses. The user's file is
watched, and read again when it changes.

## Mouse reports (`src/mouse.c`)

A program asks for the mouse with the usual private modes (1000, 1002,
1003, and 1006 for the SGR format). `src/mouse.c` turns an event and a cell
into the bytes, as `tam-last` does. `src/gesture.c` decides who hears it: the
terminal a button went down on keeps hearing until every button is up, and
the keyboard does not move meanwhile. Leaving the VT sends the releases,
since they would not be heard.

## The pointer (`src/pointer.c`, `src/view.c`)

The displays stand in a row with their bottom edges level, so the pointer
keeps its height above the bottom as it crosses. A left click moves the
keyboard to the display under it, and typing hides it.

`tam-balm` draws the arrow itself: a view writes it over each row on its
way to the display, and each of the two buffers remembers where it has
it. Moving redraws only the rows the arrow left and came to. The card's
cursor plane would cost less, but `libtam-kms` drives only the primary
plane.

The status line is drawn with the pointer's place in hand, so the
workspace number or mode name under it is highlighted with no state of its own: any
move on to or off the line draws the line again.
