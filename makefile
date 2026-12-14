# Build smbfs for PowerPC AmigaOS 4 with newlib.

ifeq ($(origin CC),default)
CC = ppc-amigaos-gcc
endif
CC ?= ppc-amigaos-gcc

CFLAGS ?= -O2 -g -Wall -Wextra
SMBFS_CPPFLAGS = -Isrc -DNDEBUG
OBJ_ROOT = obj
SMB2 ?= 1
ifeq ($(SMB2),1)
OBJ_ROOT = obj/smb2-enabled
SMB2_SOURCES = smb2/backend.c
LIBSMB2_SOURCE = $(if $(strip $(SMB2_SDK)),$(SMB2_SDK),src/smb2/libsmb2)
SMB2_NOTICES = $(addprefix $(LIBSMB2_SOURCE)/,COPYING LICENCE-LGPL-2.1.txt)
SMBFS_CPPFLAGS += -DSMBFS_HAVE_SMB2 -I$(LIBSMB2_SOURCE)/include

ifeq ($(strip $(SMB2_SDK)),)
LIBSMB2_BUILD = $(OBJ_ROOT)/libsmb2
LIBSMB2_MAKE = $(LIBSMB2_SOURCE)/lib/Makefile.AMIGA
LIBSMB2_INPUTS = $(wildcard $(LIBSMB2_SOURCE)/lib/*.c $(LIBSMB2_SOURCE)/lib/*.h \
                          $(LIBSMB2_SOURCE)/include/*.h $(LIBSMB2_SOURCE)/include/*/*.h)
SMB2_LIBRARY = $(LIBSMB2_BUILD)/bin/libsmb2.a
else
SMB2_LIBRARY = $(LIBSMB2_SOURCE)/lib/bin/libsmb2.a
endif
endif
SMB1_SOURCES = smb1/crypt.c smb1/dump_smb.c smb1/netbios.c smb1/proc.c \
               smb1/smb_abstraction.c smb1/sock.c
SOURCES = main.c assert.c cp437.c cp850.c filesystem_vectors.c parse-smb-url.c \
          quad_math.c smb_backend.c splay.c $(SMB1_SOURCES) $(SMB2_SOURCES)
OBJECTS = $(SOURCES:%.c=$(OBJ_ROOT)/%.o)
BUILD_RULES := $(lastword $(MAKEFILE_LIST))

.PHONY: all clean exall-example FORCE
all: bin/smbfs

bin/smbfs: $(OBJ_ROOT)/smbfs FORCE
	@mkdir -p $(@D)
	@cmp -s $< $@ || cp $< $@

$(OBJ_ROOT)/smbfs: $(OBJECTS) $(SMB2_LIBRARY) $(BUILD_RULES)
	mkdir -p $(@D)
	$(CC) -mcrt=newlib $(CFLAGS) $(LDFLAGS) -o $@ $(OBJECTS) $(SMB2_LIBRARY) $(LDLIBS)

ifneq ($(LIBSMB2_BUILD),)
# Keep SMBFS command-line flags out of the upstream makefile.
$(SMB2_LIBRARY): private MAKEOVERRIDES =
$(SMB2_LIBRARY): $(LIBSMB2_MAKE) $(LIBSMB2_INPUTS) $(BUILD_RULES)
	@mkdir -p $(LIBSMB2_BUILD)
	$(MAKE) -B -C $(LIBSMB2_BUILD) -f $(abspath $(LIBSMB2_MAKE)) \
		VPATH="$(abspath $(LIBSMB2_SOURCE)/lib)" \
		INCLUDES="-I$(abspath $(LIBSMB2_SOURCE)/lib) -I$(abspath $(LIBSMB2_SOURCE)/include) -I$(abspath $(LIBSMB2_SOURCE)/include/smb2) -I$(abspath $(LIBSMB2_SOURCE)/include/amiga_os)" \
		CC="$(CC) -mcrt=newlib" DEBUG=-g \
		WARNINGS="-Wall -Werror -Wwrite-strings -Wno-discarded-qualifiers -Wno-error=format-truncation"
endif

$(OBJ_ROOT)/%.o: src/%.c $(BUILD_RULES)
	mkdir -p $(@D)
	$(CC) -mcrt=newlib $(SMBFS_CPPFLAGS) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

exall-example: bin/exall-example

bin/exall-example: src/exall-example.c src/smbfs_types.h $(BUILD_RULES)
	mkdir -p $(@D)
	$(CC) -mcrt=newlib -D__USE_INLINE__ $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

clean:
	$(RM) bin/smbfs bin/exall-example $(OBJ_ROOT)/smbfs $(OBJECTS) $(OBJECTS:.o=.d)

ifneq ($(LIBSMB2_BUILD),)
	@if test -d "$(LIBSMB2_BUILD)"; then \
		$(MAKE) -C "$(LIBSMB2_BUILD)" -f "$(abspath $(LIBSMB2_MAKE))" clean; \
	fi
endif

-include $(OBJECTS:.o=.d)
