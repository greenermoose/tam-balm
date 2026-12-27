# Dependencies

| Library | Why |
| --- | --- |
| libc, libm | The C library |
| libtam (static): `libtam`, `-actions`, `-vte`, `-keymap`, `-kms`, `-session` | Event loop, action files, terminal, keyboard layouts, displays, login session. 0.37.0 or later |
| libinput | Keyboards, mice and touchpads. Approved by Fred on 2026-12-24. It brings libudev, libevdev and mtdev |

At run time it needs a logind (systemd-logind or elogind) and one
monospace TrueType font. `make test-vm` also needs QEMU, KVM and cpio.
