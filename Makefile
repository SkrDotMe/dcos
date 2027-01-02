CC      ?= cc
CFLAGS  ?= -O2 -g
WARN     = -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes
PREFIX  ?= /usr/local
MANDIR  ?= $(PREFIX)/share/man
SRC      = src/main.c src/apps.c src/archive.c src/child.c src/docker.c src/files.c src/find.c src/folio.c src/git.c src/icons.c src/jobs.c src/load.c src/module.c src/news.c src/own.c src/pane.c src/picture.c src/panel.c src/places.c src/preview.c src/reader.c src/rename.c src/screen.c src/search.c src/session.c src/settings.c src/sizes.c src/song.c src/sound.c src/state.c src/status.c src/syntax.c src/tabs.c src/task.c src/term.c src/text.c src/timed.c src/vt.c src/util.c src/zen.c
HDR      = src/apps.h src/archive.h src/child.h src/docker.h src/files.h src/find.h src/folio.h src/git.h src/icons.h src/jobs.h src/load.h src/module.h src/news.h src/own.h src/pane.h src/picture.h src/panel.h src/places.h src/preview.h src/reader.h src/rename.h src/screen.h src/search.h src/session.h src/settings.h src/sizes.h src/song.h src/sound.h src/state.h src/status.h src/syntax.h src/tabs.h src/task.h src/term.h src/text.h src/timed.h src/vt.h src/util.h src/zen.h src/dckit.h
BUILD    = $(CC) -std=c11 -D_GNU_SOURCE $(WARN)

dcos: $(SRC) $(HDR)
	$(BUILD) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

# One file that runs on any Linux of the same architecture.
static: $(SRC) $(HDR)
	$(BUILD) -Os -s -static -o dcos-static $(SRC)

# With memory and undefined-behaviour checks, for testing.
debug: dcos-debug

dcos-debug: $(SRC) $(HDR)
	$(BUILD) -Og -g -fsanitize=address,undefined -fno-omit-frame-pointer -o $@ $(SRC)

test: dcos-debug
	python3 tests/test_dcos.py ./dcos-debug

install: dcos
	install -Dm755 dcos $(DESTDIR)$(PREFIX)/bin/dcos
	install -Dm644 dcos.1 $(DESTDIR)$(MANDIR)/man1/dcos.1

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/dcos $(DESTDIR)$(MANDIR)/man1/dcos.1

# The PDFs to print, from docs/*.html.
CHROMIUM ?= chromium
PRINT     = $(CHROMIUM) --headless --disable-gpu --no-pdf-header-footer --print-to-pdf=docs/
cheatsheets:
	$(PRINT)cheatsheet.pdf "file://$(CURDIR)/docs/cheatsheet.html"
	$(PRINT)cheatsheet-a4.pdf "file://$(CURDIR)/docs/cheatsheet.html?a4"
	$(PRINT)cheatsheet-full.pdf "file://$(CURDIR)/docs/cheatsheet-full.html"

clean:
	rm -f dcos dcos-static dcos-debug

.PHONY: static debug test install uninstall cheatsheets clean
