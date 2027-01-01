# tam-balm key bindings

`tam-balm` follows the
[Tamlinux keybinding standard](https://github.com/greenermoose/tam-idol/blob/dev/keys/keybindings.md).
It keeps only the keys below and your macros. Every other key goes to the
program in the terminal, encoded as `tam-last` encodes it.

| Key | What it does | Since |
| --- | --- | --- |
| `Ctrl+Alt+F1` to `Ctrl+Alt+F12` | Switch to another VT | 0.0.1 |
| `Meta+Q` | Close the terminal with the keyboard. Closing the last one returns to the login shell | 0.0.1 |
| `Meta+Shift+Q` | Quit: asks first; `Enter` closes every terminal and returns to the login shell, any other key stays | 0.0.9 |
| `Meta+1` to `Meta+9` | Show a workspace, starting a shell in each empty terminal it covers | 0.0.3 |
| `Meta+Tab` | Go back to the previous workspace | 0.0.3 |
| `Meta+Shift+M` | Change mode: Tuple, Mirror, Wend, and round again. Nothing with one display | 0.0.6 |
| `Meta+Ctrl+L` | Cover every display until your login password is typed. `Ctrl+Alt+F1` to `F12` still work | 0.5.0 |
| `Meta+Space` | Open or close the Go menu on the far left of the status line (`Up`/`Down` or `j`/`k` move, `Enter` runs, `Escape` closes) | 0.4.12 |
| `Meta+G` | Open the offline Guide (`tam show --tui tam-balm`) in a console | 0.7.1 |
| `Meta+Left` / `Meta+Right`, `Meta+,` / `Meta+.` | Move the keyboard to the display on the left or right, wrapping around | 0.0.3 (arrows 0.4.11) |
| `PrtSc` | Save what the focused display shows as a PNG and show its path on the status line until the next key | 0.2.5 |

## Your text macros

| Key | What it does | Since |
| --- | --- | --- |
| `Meta+Alt` and a key you chose | Type that macro's text, without `Enter` | 0.4.4 |

They are the macros `tam-pane` uses, in `~/.config/tamlinux/actions`;
`tam-keys` edits them. `tam-balm`'s own keys come first. When a macro cannot
be typed, the status line says why. A chord with no macro goes to the
program.

## At a shell prompt

These work when the program has not taken the whole screen and does not ask
for the mouse. Otherwise `PgUp` and `PgDn` go to the program.

| Key | What it does | Since |
| --- | --- | --- |
| `PgUp` and `PgDn`, with or without `Shift` | Scroll the terminal with the keyboard back and forward by half a screen | 0.0.8 |
| Mouse wheel | The same, three lines a notch | 0.0.8 |

## The mouse

| What you do | What happens | Since |
| --- | --- | --- |
| Move it | An arrow shows and crosses between displays, left to right | 0.1.1 |
| Left click | The keyboard moves to the display under the arrow | 0.1.1 |
| Type | The arrow hides until the mouse moves or clicks again | 0.1.1 |
| Drag, double click, triple click | Mark text, a word or a line; letting go copies it | 0.1.2 |
| Right click | Paste what was copied | 0.1.8 |
| Click `Go` in the status line | Open or close the Go menu to run commands, start `tam-desktop`, or quit to the console shell | 0.4.12 |
| Click the mode in the status line | Change mode, as `Meta+Shift+M` | 0.1.4 |
| Point at a tag or the mode in the status line | A box says what it is and what a click does | 0.4.7 |

`tam-balm` never uses the middle button, which is hard to press on many
mice.

Moving the arrow onto a blank display wakes it. The wheel scrolls the
terminal with the keyboard, not the one under the arrow. On a blank
display, a click or a turn of the wheel only wakes it.

Any key wakes a blank display that has the keyboard, and does nothing
else; the `tam-balm` keys above still do their own job.

The status line shows the tags a display can show. `[2]` is the one it
shows, on the accent color when it has the keyboard, and `4·` is another
with an open terminal. In Tuple mode three displays show tags 1 4 7, 2 5 8
and 3 6 9.

In Tuple mode, with three displays there are three workspaces of three terminals. With one
display there are nine. A closed terminal leaves its display empty until
its workspace number is pressed.

## In a program that asks for the mouse

The buttons, dragging, movement and the wheel go to the program, so a right
click does not paste there. A drag stays with the terminal where it began.
The wheel is passed on only while the arrow is on a row of the display with
the keyboard.

| What you do | What happens | Since |
| --- | --- | --- |
| `Shift` with the left or right button | `tam-balm` marks or pastes; the program hears nothing | 0.1.8 |
| `Shift` with any other button, movement or the wheel | The program hears nothing | 0.1.4 |
