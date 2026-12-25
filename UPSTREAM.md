# Code taken from other projects

This file lists every piece of code tam-balm takes from another project.
An idea taken without its code goes in `ideas/`, not here.

Nothing from outside Tamlinux yet. Two pieces came from a sibling project:

## Input hotplug listener

- **Project:** tam-pane (https://github.com/greenermoose/tam-pane)
- **License:** GNU General Public License, version 3 or later
- **Source:** `src/backend/input_uevent.c` and the device tracking in
  `src/backend/input_backend.c`, at tam-pane 0.8.55
- **Here:** `src/input.c`
- **Changes:** Rewritten smaller, for one caller and our session module.
  Its lessons are kept: listen to udevd and not the kernel, trust only
  root, and follow the new device objects libinput makes on resume.
- **Taken:** 2026-12-24

## Workspace rules

- **Project:** tam-pane (https://github.com/greenermoose/tam-pane)
- **License:** GNU General Public License, version 3 or later
- **Source:** `src/workspace.c`, at tam-pane 0.9.1
- **Here:** `src/workspace.c`
- **Changes:** Rewritten with no compositor types. One terminal per
  display, so no showing several workspaces at once, and the third mode
  is called Separate.
- **Taken:** 2026-12-24

## How to record a piece

One section per piece, newest last:

    ## <what it is>

    - **Project:** name and URL
    - **License:** the project's license
    - **Source:** file path in the project, and the commit it came from
    - **Here:** the file or files it now lives in
    - **Changes:** how it was rewritten or reshaped, and why
    - **Taken:** YYYY-MM-DD

Add the project's copyright notice to `COPYRIGHT` in the same commit.
When upstream fixes a bug in code we took, check whether our copy has
the same bug, and record what we did in `bugs/`.
