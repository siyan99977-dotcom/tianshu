CC      ?= gcc
CFLAGS  ?= -static -O2 -s
MODID    = tianshu
VERSION := $(shell sed -n 's/^version=//p' module.prop)

BINS = bin/tianshu-db bin/tianshu-ctrl bin/tianshu-key

all: $(BINS)

bin/tianshu-db: tools/tianshu-db.c
	$(CC) $(CFLAGS) -DSQLITE_OMIT_LOAD_EXTENSION -o $@ $< -lsqlite3 -lpthread -ldl -lm

bin/tianshu-ctrl: tools/tianshu-ctrl.c
	$(CC) $(CFLAGS) -o $@ $<

bin/tianshu-key: tools/tianshu-key.c
	$(CC) $(CFLAGS) -o $@ $<

package: all
	@rm -f $(MODID)-$(VERSION).zip
	@zip -qr $(MODID)-$(VERSION).zip \
		module.prop customize.sh post-fs-data.sh service.sh uninstall.sh action.sh \
		LICENSE META-INF bin webroot \
		-x 'webroot/state.json' -x 'webroot/mods.json'
	@echo "built $(MODID)-$(VERSION).zip"

clean:
	rm -f $(BINS) *.zip

.PHONY: all package clean
