CC ?= cc
CFLAGS ?= -Os
PREFIX ?= /usr/local
bindir = $(PREFIX)/bin
mandir = $(PREFIX)/share/man

parts := $(shell cat src/manifest)
headers := $(filter %.h,$(parts))
objects := $(patsubst src/%.c,build/%.o,$(filter %.c,$(parts)))
ifeq ($(objects),)
$(error No C modules listed in src/manifest)
endif

.PHONY: all amalgamation check check-full check-rust install uninstall clean

all: build/universal_crc

build/universal_crc: $(objects) build/link.flags
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(objects) $(LDLIBS)

build:
	mkdir -p $@

# Compare the exported values on every build. Keep the timestamp when
# unchanged and use NUL separators so quotes and whitespace are literal.
.PHONY: FORCE
FORCE:

build/compile.flags: settings = "$$CC" "$$CPPFLAGS" "$$CFLAGS"
build/link.flags: settings = "$$LDFLAGS" "$$LDLIBS"
build/compile.flags build/link.flags: FORCE | build
	@set -e; tmp=$@.tmp.$$$$; trap 'rm -f "$$tmp"' EXIT; \
	printf '%s\0' $(settings) > "$$tmp"; \
	cmp -s "$$tmp" $@ || mv "$$tmp" $@

$(objects): build/%.o: src/%.c $(headers) src/manifest build/compile.flags | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

amalgamation: build/universal_crc.c

build/universal_crc.c: src/amalgamate.sh src/manifest $(parts) | build
	set -e; tmp=$@.tmp.$$$$; trap 'rm -f "$$tmp"' EXIT; \
	src/amalgamate.sh > "$$tmp"; mv "$$tmp" $@

export CC CPPFLAGS CFLAGS LDFLAGS LDLIBS
check: build/universal_crc amalgamation
	$(SHELL) test/amalgamation.sh
	$(SHELL) test/check.sh

check-rust: build/universal_crc
	test/rust.sh

check-full:
	test/test.sh

install: build/universal_crc doc/universal_crc.1
	install -d "$(DESTDIR)$(bindir)" "$(DESTDIR)$(mandir)/man1"
	install -m 755 build/universal_crc "$(DESTDIR)$(bindir)/universal_crc"
	install -m 644 doc/universal_crc.1 "$(DESTDIR)$(mandir)/man1/universal_crc.1"

uninstall:
	rm -f "$(DESTDIR)$(bindir)/universal_crc" "$(DESTDIR)$(mandir)/man1/universal_crc.1"

clean:
	rm -rf build
