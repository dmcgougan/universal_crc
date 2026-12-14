CC ?= cc
CFLAGS ?= -Os
PREFIX ?= /usr/local
bindir = $(PREFIX)/bin
mandir = $(PREFIX)/share/man

.PHONY: all check check-full check-rust install uninstall clean

all: universal_crc

universal_crc: universal_crc.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

export CC CPPFLAGS CFLAGS LDFLAGS LDLIBS
check: universal_crc
	$(SHELL) test/check.sh

check-rust: universal_crc
	test/rust.sh

check-full:
	test/test.sh

install: universal_crc universal_crc.1
	install -d "$(DESTDIR)$(bindir)" "$(DESTDIR)$(mandir)/man1"
	install -m 755 universal_crc "$(DESTDIR)$(bindir)/universal_crc"
	install -m 644 universal_crc.1 "$(DESTDIR)$(mandir)/man1/universal_crc.1"

uninstall:
	rm -f "$(DESTDIR)$(bindir)/universal_crc" "$(DESTDIR)$(mandir)/man1/universal_crc.1"

clean:
	rm -f universal_crc
