# /init for the BootHookApp payload: a freestanding static AArch64 ELF with no
# libc and no dependency on the toolchain's startup files. Run `make` here, or
# `make tools-init` from submodules/uefi.
#
# The kernel executes this file from the initramfs, so it has to stay a plain
# ET_EXEC image: no PIE, no interpreter, no build-id note.

CROSS   ?= aarch64-linux-gnu-
CC      := $(CROSS)gcc

CFLAGS  := -std=gnu11 -nostdlib -static -ffreestanding -fno-builtin \
           -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
           -fno-ident -fno-pie -no-pie -mgeneral-regs-only -mstrict-align \
           -ffunction-sections -fdata-sections -Os -Wall -Wextra -Werror
LDFLAGS := -Wl,--build-id=none -Wl,--gc-sections -s

.PHONY: all clean

all: init

init: hookinit.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

clean:
	rm -f init
