obj-m += ksuota_probe.o

KDIR ?= /opt/ddk/kdir/android16-6.12
KMI_SYMBOLS ?= $(KDIR)/source/gki/aarch64/symbols

.PHONY: all clean
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=arm64 LLVM=1 LLVM_IAS=1 CONFIG_DEBUG_INFO_BTF_MODULES= modules
	@imports=$$(llvm-nm -u -j ksuota_probe.ko) || exit 1; \
	printf '%s\n' module_layout "$$imports" | awk '\
		FILENAME != "-" { if ($$1 ~ /^[a-zA-Z_]/) allowed[$$1] = 1; next } \
		!($$1 in allowed) { print "Not in GKI KMI: " $$1 > "/dev/stderr"; failed = 1 } \
		END { if (failed) exit 1 }' "$(KMI_SYMBOLS)"/* -

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=arm64 LLVM=1 clean
