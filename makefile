# Build smbfs for PowerPC AmigaOS 4 with newlib.

ifeq ($(origin CC),default)
CC = ppc-amigaos-gcc
endif
CC ?= ppc-amigaos-gcc

CFLAGS ?= -O2 -g -Wall -Wextra
SMBFS_CPPFLAGS = -Isrc -Isrc/include -DNDEBUG
SOURCES = main.c assert.c cp437.c cp850.c crypt.c dump_smb.c filesystem_vectors.c \
          parse-smb-url.c proc.c quad_math.c smb_abstraction.c sock.c splay.c
OBJECTS = $(SOURCES:%.c=obj/%.o)
BUILD_RULES := $(lastword $(MAKEFILE_LIST))

.PHONY: all clean exall-example
all: bin/smbfs

bin/smbfs: $(OBJECTS) $(BUILD_RULES)
	mkdir -p $(@D)
	$(CC) -mcrt=newlib $(CFLAGS) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS)

obj/%.o: src/%.c $(BUILD_RULES)
	mkdir -p $(@D)
	$(CC) -mcrt=newlib $(SMBFS_CPPFLAGS) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

exall-example: bin/exall-example

bin/exall-example: src/exall-example.c src/smbfs_types.h $(BUILD_RULES)
	mkdir -p $(@D)
	$(CC) -mcrt=newlib -D__USE_INLINE__ $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

clean:
	$(RM) bin/smbfs bin/exall-example $(OBJECTS) $(OBJECTS:.o=.d)

-include $(OBJECTS:.o=.d)
