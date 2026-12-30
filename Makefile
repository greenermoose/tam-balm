# tam-balm: the Tamlinux text console. Plain Make; no other build system.
#
#   make            build build/tam-balm
#   make test       unit tests, which need no display
#   make sanitize   the tests again in build/sanitize with ASan and UBSan
#   make test-vm    run it on a virtual machine's displays (needs QEMU)
#   make install    install to PREFIX (default $HOME/.local)
#   make uninstall  remove what install put there
#   make clean      remove build/
#
# Needs libtam's static archives under LIBTAM_PREFIX, and libinput
# (see arch/dependencies.md).

LUA ?= lua5.5
TIMING ?= 1
export TIMING

# The timer needs Lua 5.5 with the bit and ffi modules that tam-moon installs.
# Without them, or with "make MAKE_TIMER=", the same stages run without
# progress lines, times, stall checks or the block on sudo and pkexec in tests.
ifneq ($(origin MAKE_TIMER),command line)
MAKE_TIMER  := $(LUA) $(CURDIR)/tools/make-timer.lua
ifneq ($(shell TAM_MAKE_STAGE_WAIT_FILE= $(MAKE_TIMER) wait true >/dev/null 2>&1 && echo yes),yes)
MAKE_TIMER  :=
ifeq ($(MAKELEVEL),0)
$(warning no timing, stall checks or root block: $(LUA) cannot load bit and ffi; install tam-moon)
endif
endif
endif
RUN_SESSION  = $(if $(MAKE_TIMER),$(MAKE_TIMER) session,sh -c 'shift; exec "$$@"' _)
RUN_STAGE    = $(if $(MAKE_TIMER),$(MAKE_TIMER) run,sh -c 'shift; exec "$$@"' _)
RUN_EACH     = $(if $(MAKE_TIMER),$(MAKE_TIMER) each,sh -c 'shift; for c; do sh -c "$$c" || exit 1; done' _)
# Build stages use every CPU, or share the jobs of an outer "make -j".
JOBS        ?= $(shell nproc)
PAR          = $(if $(findstring jobserver,$(MAKEFLAGS)),,-j$(JOBS))

PREFIX ?= $(HOME)/.local
BINDIR ?= $(PREFIX)/bin
SHAREDIR ?= $(PREFIX)/share/tam-balm
LIBTAM_PREFIX ?= $(HOME)/.local

# Where objects and binaries go; make sanitize uses build/sanitize.
B ?= build

VERSION := $(shell tr -d '[:space:]' < VERSION)

CFLAGS ?= -O2 -g
override CFLAGS += -std=c17 -Wall -Wextra -Wpedantic -Wshadow -Wvla \
	-D_XOPEN_SOURCE=700 -D_DEFAULT_SOURCE -DTB_VERSION='"$(VERSION)"' \
	-Iinclude -I$(LIBTAM_PREFIX)/include \
	-ffile-prefix-map=$(CURDIR)=. -MMD -MP
LIBTAMS = $(addprefix $(LIBTAM_PREFIX)/lib/,libtam-kms.a libtam-session.a \
	libtam-actions.a libtam-vte.a libtam-keymap.a libtam.a)
LDLIBS = $(LIBTAMS) -linput -lm

CORE_SRCS = src/cover.c src/sleep.c src/session.c src/card.c src/input.c src/console.c src/keys.c \
	src/workspace.c src/view.c src/desk.c src/order.c src/mode.c \
	src/idle.c src/config.c src/pointer.c src/mouse.c src/app.c src/seat.c \
	src/keyboard.c src/gesture.c src/handoff.c src/shot.c \
	src/macros.c src/login.c src/clock.c src/go.c
CORE_OBJS = $(patsubst src/%.c,$(B)/%.o,$(CORE_SRCS))
TESTS = $(B)/tests/test_keys $(B)/tests/test_card $(B)/tests/test_console \
	$(B)/tests/test_input $(B)/tests/test_workspace \
	$(B)/tests/test_desk $(B)/tests/test_mode \
	$(B)/tests/test_idle $(B)/tests/test_pointer $(B)/tests/test_mouse \
	$(B)/tests/test_gesture $(B)/tests/test_handoff $(B)/tests/test_shot \
	$(B)/tests/test_macros $(B)/tests/test_repeat $(B)/tests/test_clock \
	$(B)/tests/test_go

all:
	+@$(RUN_SESSION) "tam-balm: all" $(MAKE) --no-print-directory _all

_all:
	@$(RUN_STAGE) "Build tam-balm" $(MAKE) $(PAR) --no-print-directory $(B)/tam-balm

$(B)/tam-balm: $(B)/main.o $(CORE_OBJS) $(LIBTAMS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(B)/main.o $(CORE_OBJS) $(LDLIBS)

$(B)/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -c -o $@ $<

# These report the version, so rebuild them when VERSION changes.
$(B)/main.o $(B)/console.o $(B)/view.o: VERSION

$(B)/tests/test_%: tests/test_%.c $(CORE_OBJS) $(LIBTAMS) tests/check.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -Itests $(LDFLAGS) -o $@ $< $(CORE_OBJS) $(LDLIBS)

test:
	+@$(RUN_SESSION) "tam-balm: test" $(MAKE) --no-print-directory _test

_test:
	@$(RUN_STAGE) "Build tam-balm" $(MAKE) $(PAR) --no-print-directory $(B)/tam-balm
	@$(RUN_STAGE) "Build unit tests" $(MAKE) $(PAR) --no-print-directory $(TESTS)
	@$(RUN_EACH) "Unit tests" $(TESTS)
	@$(RUN_STAGE) "Command check" sh tests/command.sh $(B)/tam-balm $(VERSION)

sanitize:
	+@$(RUN_SESSION) "tam-balm: sanitize" $(MAKE) --no-print-directory _sanitize

_sanitize:
	+@$(MAKE) --no-print-directory B=build/sanitize \
		CFLAGS='-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all' \
		_test

test-vm:
	+@$(RUN_SESSION) "tam-balm: test-vm" $(MAKE) --no-print-directory _test-vm

_test-vm:
	@$(RUN_STAGE) "Build tam-balm" $(MAKE) $(PAR) --no-print-directory $(B)/tam-balm
	@$(RUN_STAGE) "Virtual machine checks" sh -c '\
		timeout 450 $(LUA) tests/vm.lua $(B)/tam-balm one & one=$$!; \
		(timeout 200 $(LUA) tests/vm.lua $(B)/tam-balm cover && \
			timeout 200 $(LUA) tests/vm.lua $(B)/tam-balm sleep) & cover=$$!; \
		timeout 450 $(LUA) tests/vm.lua $(B)/tam-balm three; three=$$?; \
		wait $$cover && wait $$one && exit $$three'

install:
	+@$(RUN_SESSION) "tam-balm: install" $(MAKE) --no-print-directory _install

_install:
	@$(RUN_STAGE) "Build tam-balm" $(MAKE) $(PAR) --no-print-directory $(B)/tam-balm
	@$(RUN_STAGE) "Install tam-balm" install -Dm755 $(B)/tam-balm "$(DESTDIR)$(BINDIR)/tam-balm"
	@$(RUN_STAGE) "Install login script" install -Dm644 config/at-login.sh "$(DESTDIR)$(SHAREDIR)/at-login.sh"

uninstall:
	+@$(RUN_SESSION) "tam-balm: uninstall" $(MAKE) --no-print-directory _uninstall

_uninstall:
	@$(RUN_STAGE) "Uninstall tam-balm" rm -f "$(DESTDIR)$(BINDIR)/tam-balm" "$(DESTDIR)$(SHAREDIR)/at-login.sh"

clean:
	+@$(RUN_SESSION) "tam-balm: clean" $(MAKE) --no-print-directory _clean

_clean:
	@$(RUN_STAGE) "Remove build output" rm -rf build

.PHONY: all _all test _test sanitize _sanitize test-vm _test-vm install \
	_install uninstall _uninstall clean _clean

-include $(shell find $(B) -type f -name '*.d' 2>/dev/null)
