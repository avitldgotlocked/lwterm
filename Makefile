# lwterm Makefile
#
#   make                 build ./build/lwterm (optimised)
#   make debug           sanitizer build in ./build-debug (ASan + UBSan)
#   make install         install to $(PREFIX) (default /usr/local); honours DESTDIR
#   make uninstall       remove installed files
#   make clean           remove build directories
#
# Variables you may override: PREFIX, DESTDIR, CC, CFLAGS, LDFLAGS, BUILD, PKG_CONFIG, LUA_PC

PREFIX     ?= /usr/local
BINDIR     ?= $(PREFIX)/bin
DATADIR    ?= $(PREFIX)/share
DOCDIR     ?= $(DATADIR)/doc/lwterm
APPDIR     ?= $(DATADIR)/applications
ICONDIR    ?= $(DATADIR)/icons/hicolor
TERMINFO   ?= $(DATADIR)/terminfo
BUILD      ?= build

CC         ?= cc
PKG_CONFIG ?= pkg-config
INSTALL    ?= install
TIC        ?= tic

LUA_PC     ?= $(firstword $(foreach p,lua5.4 lua54 lua-5.4 lua,$(shell $(PKG_CONFIG) --exists $(p) && echo $(p))))
ifeq ($(LUA_PC),)
  $(error Lua 5.4+ development files not found via pkg-config (tried lua5.4, lua54, lua-5.4, lua))
endif

PKGS       := sdl2 freetype2 fontconfig harfbuzz $(LUA_PC) libpng zlib

CFLAGS     ?= -O2
WARN       := -Wall -Wextra -Wno-unused-parameter
ALL_CFLAGS := -std=c11 -D_GNU_SOURCE $(WARN) -MMD -MP -Isrc $(shell $(PKG_CONFIG) --cflags $(PKGS))
LIBS       := $(shell $(PKG_CONFIG) --libs $(PKGS)) -lutil -lpthread -lm

LOGO       := docs/logo.png
SRC        := $(wildcard src/*.c)
OBJ        := $(SRC:src/%.c=$(BUILD)/%.o)

.PHONY: all debug install uninstall clean

all: $(BUILD)/lwterm

$(BUILD)/lwterm: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(ALL_CFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/icon.o: $(LOGO)
$(BUILD)/icon.o: ALL_CFLAGS += -DLOGO_PATH='"$(LOGO)"'

$(BUILD):
	@mkdir -p $@

DEBUG_CC ?= $(shell command -v clang >/dev/null 2>&1 && echo clang || echo $(CC))

debug:
	$(MAKE) BUILD=build-debug CC=$(DEBUG_CC) \
	        CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer" \
	        LDFLAGS="-fsanitize=address,undefined" all

install: $(BUILD)/lwterm
	$(INSTALL) -Dm755 $(BUILD)/lwterm             $(DESTDIR)$(BINDIR)/lwterm
	$(INSTALL) -Dm644 extra/lwterm.desktop        $(DESTDIR)$(APPDIR)/lwterm.desktop
	$(INSTALL) -Dm644 $(LOGO)                     $(DESTDIR)$(ICONDIR)/256x256/apps/lwterm.png
	$(INSTALL) -Dm644 extra/lwterm.terminfo       $(DESTDIR)$(DATADIR)/lwterm/lwterm.terminfo
	$(INSTALL) -Dm644 examples/lwterm.lua         $(DESTDIR)$(DOCDIR)/examples/lwterm.lua
	$(INSTALL) -Dm644 docs/lwterm.lua             $(DESTDIR)$(DOCDIR)/lwterm.lua
	$(INSTALL) -Dm644 README.md                   $(DESTDIR)$(DOCDIR)/README.md
	@if command -v $(TIC) >/dev/null 2>&1; then \
	    mkdir -p $(DESTDIR)$(TERMINFO); \
	    $(TIC) -x -o $(DESTDIR)$(TERMINFO) extra/lwterm.terminfo && \
	    echo "installed terminfo entry 'lwterm' in $(DESTDIR)$(TERMINFO)"; \
	else echo "tic not found: skipping terminfo (source is in $(DATADIR)/lwterm)"; fi
	@if [ -z "$(DESTDIR)" ] && command -v gtk-update-icon-cache >/dev/null 2>&1; then \
	    gtk-update-icon-cache -q -t -f $(ICONDIR) || true; fi

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/lwterm
	rm -f $(DESTDIR)$(APPDIR)/lwterm.desktop
	rm -f $(DESTDIR)$(ICONDIR)/256x256/apps/lwterm.png
	rm -rf $(DESTDIR)$(DATADIR)/lwterm
	rm -rf $(DESTDIR)$(DOCDIR)
	rm -f $(DESTDIR)$(TERMINFO)/l/lwterm

clean:
	rm -rf build build-debug

-include $(OBJ:.o=.d)
