UNAME_S := $(shell uname -s)

CC      ?= cc
CFLAGS  += -std=gnu99 -Wall -Wextra -Iinclude
LDFLAGS +=

ifeq ($(UNAME_S),Linux)
    CFLAGS  += -pthread
    LDFLAGS += -pthread
endif
ifeq ($(UNAME_S),FreeBSD)
    CFLAGS  += -pthread
    LDFLAGS += -lpthread
endif
ifeq ($(UNAME_S),NetBSD)
    CFLAGS  += -pthread
    LDFLAGS += -lpthread
    LIBUSB_STATIC := /usr/pkg/lib/libusb-1.0.a
    ifneq ($(wildcard $(LIBUSB_STATIC)),)
        $(info [quark-cli] NetBSD: static libusb archive found at $(LIBUSB_STATIC), linking it directly.)
        CFLAGS  += -I/usr/pkg/include/libusb-1.0
        LDFLAGS += $(LIBUSB_STATIC)
        LIBUSB_HANDLED := 1
    else
        $(info [quark-cli] NetBSD: $(LIBUSB_STATIC) NOT found, falling back to dynamic libusb linking.)
        LIBUSB_FLAGS := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null)
        CFLAGS  += $(LIBUSB_FLAGS)
        LDFLAGS += $(LIBUSB_FLAGS)
        LIBUSB_HANDLED := 1
    endif
endif
ifeq ($(UNAME_S),OpenBSD)
    CFLAGS  += -pthread
    LDFLAGS += -lpthread -lutil -static
    LIBUSB_STATIC := /usr/local/lib/libusb-1.0.a
    ifneq ($(wildcard $(LIBUSB_STATIC)),)
        LDFLAGS += $(LIBUSB_STATIC)
    else
        LIBUSB_FLAGS := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null)
        CFLAGS  += $(LIBUSB_FLAGS)
        LDFLAGS += $(LIBUSB_FLAGS)
    endif
endif

BUNDLED_DYLIB := libs/macos/libusb-quark.dylib
BUNDLED_HDRS  := libs/include/libusb-1.0/libusb.h

ifeq ($(UNAME_S),Darwin)
    ifneq ($(wildcard $(BUNDLED_DYLIB)),)
        USE_BUNDLED := 1
        ifneq ($(wildcard $(BUNDLED_HDRS)),)
            CFLAGS += -Ilibs/include/libusb-1.0
        else
            _HDR := $(shell pkg-config --cflags libusb-1.0 2>/dev/null)
            ifneq ($(_HDR),)
                CFLAGS += $(_HDR)
            else ifneq ($(wildcard /opt/homebrew/include/libusb-1.0/libusb.h),)
                CFLAGS += -I/opt/homebrew/include/libusb-1.0
            else ifneq ($(wildcard /usr/local/include/libusb-1.0/libusb.h),)
                CFLAGS += -I/usr/local/include/libusb-1.0
            else
                $(error libusb headers not found. Run: brew install libusb)
            endif
        endif
        LDFLAGS += -Wl,-sectcreate,__TEXT,__libusb_dylib,$(BUNDLED_DYLIB)
    endif
endif

ifeq ($(USE_BUNDLED)$(LIBUSB_HANDLED),)
    LIBUSB_FLAGS := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null)
    ifeq ($(LIBUSB_FLAGS),)
        LIBUSB_FLAGS := $(shell sh find-libusb.sh)
    endif
    CFLAGS  += $(LIBUSB_FLAGS)
    LDFLAGS += $(LIBUSB_FLAGS)
endif

OBJS = src/fs_helper.o          \
       src/cmdblock.o            \
       src/cf.o                  \
       src/usb_transport.o       \
       src/tcp_transport.o       \
       src/settings.o            \
       src/autostart.o           \
       src/perms_install.o       \
       src/libusb_macos_embed.o  \
       src/term_io_posix.o       \
       src/server.o              \
       src/tui.o                 \
       src/main.o

.SUFFIXES: .c .o

all: quark-cli

quark-cli: $(OBJS)
	$(CC) $(OBJS) $(LDFLAGS) -o $@

.c.o:
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) quark-cli

.PHONY: all clean
