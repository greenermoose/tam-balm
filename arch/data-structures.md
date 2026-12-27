# Data structures

What each struct holds and who may change it. The headers in
`include/tam-balm/` have every field; this says how they fit together.

```text
tb_app                     the running program (app.h)
|- tam_loop_t              the event loop: everything below runs on it
|- tb_seat                 what the session lends us (seat.h)
|  |- tb_session           control of the VT, borrowed devices
|  |- tb_card              the graphics card
|  |  `- tb_output [0..8]  one lit or blank display, two buffers
|  `- tb_input             libinput and its devices
|- tb_desk                 the terminals and the displays that show them
|  |- tb_workspaces        the Set, Mirror and Separate rules
|  |- tb_console [9]       one terminal: program, screen, scrollback
|  `- tb_view [0..8]       one display's font, layout and what it has drawn
|- tb_slot [9]             what the loop knows about each terminal
|- tb_keyboard             held keys, modifiers and the repeating key
|- tb_macros               the action files as last read without a mistake
`- tb_gesture              the pointer, held buttons and marked text
```

There is one `tb_app`, one thread and no locking. Everything happens in a
callback of the loop.

## One order for displays

`tb_card.outputs[i]`, `tb_desk.view[i]`, `tb_desk.id[i]` and bit `i` of a
display mask are the same display, left to right. `place_displays()` in
`seat.c` keeps them in step: it gives the desk one view for each output,
then drops an output that got no view. Nothing else may add, drop or move
either.

An index is good only until the next callback, since a display may be
unplugged. What must outlast that uses the connector's id: where the pointer
is, and which display a button went down on. `tb_desk_index()` turns an id
back into an index.

## Displays and terminals live apart

- A **view** belongs to a display. It goes when the display does.
- A **console** belongs to its program. It goes when the program ends or
  Meta+Q closes it, and only then. With no display at all, the programs run
  on.
- A view points at the console it shows, or at nothing. Several views may
  point at one console. A console knows nothing of its views.

`tb_app_close_terminal()` clears every pointer to a console before it goes:
the views', and the three in `tb_gesture`.

## What needs drawing

A console numbers its changes: `serial` counts up, and each row has the
number of its last change. A view keeps, for each of its two buffers, the
number that buffer was drawn at. A row is drawn when its number is higher.
`stale_all` says a whole buffer must be drawn.

## An output's state

| lit | flip_pending | blank | Meaning |
| --- | --- | --- | --- |
| no | no | no | Not on screen yet: draw into `front`, then light it |
| yes | no | no | On screen: draw into the other buffer |
| yes | yes | no | A new picture is on its way: do not draw |
| no | no | yes | Turned off until it is used |

`tb_card_pause()` (the VT went away) puts every output in the first row, or
leaves it blank. `front` is then the newest picture, so it is what comes
back.

## Who frees what

- `tb_app_free()` hangs up the programs and frees the consoles, the views
  and the copied text.
- `tb_seat_close()` gives back the devices, the displays and the session.
  It does not touch a console.

## Away from the screen

`handoff.c` calls `tb_seat_close()` while the terminals run on, and
`tb_seat_reopen()` later. With `have_session` false nothing is held. With
`returning` true only the session is, until our VT comes to the front.
The card's count of generations outlives both, so that the desk never
takes new buffers for drawn ones.
- Paths and copied text returned by a function are the caller's to free;
  the headers say so for each.
