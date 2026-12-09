# CrowFiler - administrador de archivos liviano (GTK2)
# Licencia: GPLv3 o posterior
# Compila igual en Slackware 15.0 de 32 (i586/i686) y 64 bits, y en
# Debian/Ubuntu. -D_FILE_OFFSET_BITS=64: archivos de más de 2 GB en 32 bits.
# GLIB_VERSION_MAX_ALLOWED: avisa si se usa algo más nuevo que GLib 2.70
# (la de Slackware 15.0). Ver README.md, o usar ./install.sh, que hace todo.

APP      = crowfiler
VERSION  = 0.6.0

PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
LOCALEDIR ?= $(DATADIR)/locale
DESTDIR ?=

CC      ?= gcc
PKGS     = gtk+-2.0 gio-2.0
# Terminal de abajo (F4): con vte2 (VTE 0.28, la de GTK2) si está; si no,
# un xterm metido en la ventana. Para no usar vte aunque esté: make VTE=no
VTE     ?= $(shell pkg-config --exists vte && echo yes || echo no)
ifeq ($(VTE),yes)
PKGS    += vte
VTE_FLAGS = -DHAVE_VTE
else
PKGS    += x11 xi   # el foco del teclado del xterm: Xlib y XInput2
endif
CFLAGS  ?= -O2 -g
# flags propias aparte, para que CFLAGS="..." desde un SlackBuild no las pise
ALL_CFLAGS = $(CFLAGS) -std=gnu99 -Wall -Wextra -Wno-unused-parameter \
           -Wno-deprecated-declarations \
           -D_FILE_OFFSET_BITS=64 \
           -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_70 \
           -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_70 \
           $(VTE_FLAGS) \
           -DDATADIR=\"$(DATADIR)\" -DLOCALEDIR=\"$(LOCALEDIR)\" \
           $(shell pkg-config --cflags $(PKGS))
ALL_LIBS = $(shell pkg-config --libs $(PKGS)) -lm $(LDLIBS)

SRC = src/main.c src/tbstyle.c src/window.c src/tab.c src/places.c src/util.c src/prefs.c src/thumbs.c src/openwith.c src/ops.c src/props.c src/jobs.c src/clip.c src/archive.c src/term.c src/find.c src/shortcuts.c src/celltext.c
# la vista de íconos de PCManFM (ExoIconView de libfm, LGPL 2+; ver src/exo/README)
EXO_SRC = src/exo/exo-icon-view.c src/exo/exo-marshal.c src/exo/exo-private.c src/exo/exo-string.c
OBJ = $(SRC:.c=.o) $(EXO_SRC:.c=.o)
HDR = src/crowfiler.h src/jobs-priv.h src/tbstyle.h

ICON_SIZES = 16 22 24 32 48 64 128 256
LOGO_SIZES = 48 64 128 256
LINGUAS   := $(shell cat po/LINGUAS 2>/dev/null)
MO         = $(foreach l,$(LINGUAS),locale/$(l)/LC_MESSAGES/$(APP).mo)
MSGFMT    := $(shell command -v msgfmt 2>/dev/null)

# Si falta alguna dependencia, avisar claro antes de compilar
ifeq ($(filter clean dist icons uninstall pot check-glib,$(MAKECMDGOALS)),)
MISSING := $(shell for p in $(PKGS); do pkg-config --exists $$p || printf '%s ' $$p; done)
ifneq ($(strip $(MISSING)),)
$(error Falta: $(MISSING)-- Slackware 15.0: viene en la serie l (gtk+2, glib2). Debian/Ubuntu: sudo apt install build-essential pkg-config libgtk2.0-dev gettext)
endif
endif

all: $(APP) translations

$(APP): $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(ALL_LIBS)

src/%.o: src/%.c $(HDR)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

# código de otro proyecto: se compila tal cual, sin nuestros avisos
src/exo/%.o: src/exo/%.c src/exo/*.h
	$(CC) $(CFLAGS) -std=gnu99 -w -D_FILE_OFFSET_BITS=64 -DGETTEXT_PACKAGE=\"$(APP)\" \
	    -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_70 -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_70 \
	    $(shell pkg-config --cflags $(PKGS)) -c -o $@ $<

# Traducciones: po/*.po -> locale/LANG/LC_MESSAGES/crowfiler.mo
# (sin msgfmt se compila igual, solo que en inglés)
ifneq ($(MSGFMT),)
translations: $(MO)
else
translations:
	@echo "Aviso: no está msgfmt (paquete gettext-tools en Slackware, gettext en Debian):"
	@echo "       CrowFiler queda solo en inglés."
endif

locale/%/LC_MESSAGES/$(APP).mo: po/%.po
	@mkdir -p $(dir $@)
	$(MSGFMT) --check -o $@ $<

# Rehace la plantilla y actualiza los .po después de cambiar textos
pot:
	xgettext --from-code=UTF-8 --keyword=_ --keyword=N_ --add-comments=TRANSLATORS \
		--package-name=$(APP) --package-version=$(VERSION) \
		--msgid-bugs-address=https://github.com/asterismo/$(APP)/issues \
		-o po/$(APP).pot $(SRC)
	for l in $(LINGUAS); do msgmerge -q -U --backup=none po/$$l.po po/$(APP).pot; done

# Regenera el logo (estilo GNUstep, igual en toda la familia) desde
# data/icons/make_icons.py; necesita rsvg-convert
icons:
	python3 data/icons/make_icons.py

install: all
	install -Dm755 $(APP) $(DESTDIR)$(BINDIR)/$(APP)
	install -Dm644 data/$(APP).desktop $(DESTDIR)$(DATADIR)/applications/$(APP).desktop
	for s in $(ICON_SIZES); do \
		install -Dm644 data/icons/hicolor/$${s}x$${s}/apps/$(APP).png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP).png; \
	done
	install -Dm644 data/icons/hicolor/scalable/apps/$(APP).svg \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP).svg
	for s in $(LOGO_SIZES); do \
		install -Dm644 data/icons/hicolor/$${s}x$${s}/apps/$(APP)-logo.png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP)-logo.png; \
	done
	install -Dm644 data/icons/hicolor/scalable/apps/$(APP)-logo.svg \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP)-logo.svg
	for m in $(wildcard locale/*/LC_MESSAGES/$(APP).mo); do \
		l=$${m#locale/}; l=$${l%%/*}; \
		install -Dm644 $$m $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/$(APP).mo; \
	done
	if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -t $(DATADIR)/icons/hicolor 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(APP) \
		$(DESTDIR)$(DATADIR)/applications/$(APP).desktop \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP).svg \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP)-logo.svg
	for s in $(ICON_SIZES); do \
		rm -f $(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP).png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP)-logo.png; \
	done
	for l in $(LINGUAS); do rm -f $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/$(APP).mo; done
	if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -t $(DATADIR)/icons/hicolor 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

clean:
	rm -f $(OBJ) $(APP)
	rm -rf locale

dist: clean
	rm -rf /tmp/$(APP)-$(VERSION)
	mkdir -p /tmp/$(APP)-$(VERSION)
	cp -r Makefile README.md COPYING install.sh uninstall.sh src data po slackbuild \
		/tmp/$(APP)-$(VERSION)/
	tar -C /tmp -czf $(APP)-$(VERSION).tar.gz $(APP)-$(VERSION)
	rm -rf /tmp/$(APP)-$(VERSION)

# Revisa que no se use nada de GLib más nuevo que la 2.70 (Slackware 15.0).
# Con -Wno-deprecated-declarations esos avisos no se ven al compilar.
check-glib:
	@for f in $(SRC); do $(CC) -std=gnu99 -fsyntax-only -Wdeprecated-declarations \
		-D_FILE_OFFSET_BITS=64 -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_70 \
		-DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_70 \
		$(shell pkg-config --cflags $(PKGS)) $$f 2>&1 | grep '^src/.*warning'; done; \
	echo "check-glib: listo (si no hay avisos arriba, todo existe en GLib 2.70)"

.PHONY: all translations pot icons install uninstall clean dist check-glib
