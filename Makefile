# Builds the launcher inside the image docker/Dockerfile makes, where /ext
# holds the libraries and single-file sources it links against.

CC ?= aarch64-linux-gnu-gcc-14
STRIP ?= aarch64-linux-gnu-strip
EXT ?= /ext
BUILD ?= build
VERSION ?= $(shell cat VERSION)

CPPFLAGS = -I$(EXT)/include -I$(EXT)/include/SDL2 -I$(EXT)/src -D_REENTRANT -D_GNU_SOURCE -DNEXUS_VERSION='"$(VERSION)"'
CFLAGS = -std=gnu11 -O2 -g
WARN = -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation
LDLIBS = -L$(EXT)/lib -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lSDL2 -lpthread -ldl -lm

SOURCES = $(wildcard src/*.c)
VENDOR = $(EXT)/src/cJSON.c $(EXT)/src/miniz.c $(EXT)/src/qrcodegen.c
OBJECTS = $(SOURCES:src/%.c=$(BUILD)/%.o) $(VENDOR:$(EXT)/src/%.c=$(BUILD)/vendor/%.o)

all: $(BUILD)/nexus

$(BUILD)/nexus: $(OBJECTS)
	$(CC) -o $@ $^ $(LDLIBS)

$(BUILD)/%.o: src/%.c $(wildcard src/*.h) VERSION
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WARN) -c -o $@ $<

# Others' code, built as its authors wrote it.
$(BUILD)/vendor/%.o: $(EXT)/src/%.c
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -w -c -o $@ $<

clean:
	rm -rf $(BUILD)

.PHONY: all clean
