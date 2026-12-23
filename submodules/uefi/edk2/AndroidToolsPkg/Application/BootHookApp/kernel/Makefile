obj-m += ksuota2.o
ksuota2-y := block_redirect.o otahook_policy.o
ccflags-y += -I$(srctree)/security/selinux -I$(srctree)/security/selinux/include
ccflags-y += -I$(objtree)/security/selinux

KDIR ?= /opt/ddk/kdir/android16-6.12
ARCH ?= arm64
KMI_SYMBOLS ?= $(KDIR)/source/gki/aarch64/symbols

.PHONY: all clean
all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) LLVM=1 LLVM_IAS=1 CONFIG_DEBUG_INFO_BTF_MODULES= KBUILD_MODPOST_WARN=1 modules
	@imports=$$(llvm-nm -u -j ksuota2.ko) || exit 1; \
	printf '%s\n' module_layout "$$imports" | awk '\
		FILENAME != "-" { if ($$1 ~ /^[a-zA-Z_]/) allowed[$$1] = 1; next } \
		!($$1 in allowed) { print "Unreviewed non-KMI import: " $$1 > "/dev/stderr"; failed = 1 } \
		END { if (failed) exit 1 }' "$(KMI_SYMBOLS)"/* selinux-internal-symbols.txt -
	@echo 'Requires custom init symbol binding; SELinux private ABI is not covered by KMI.'

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) LLVM=1 LLVM_IAS=1 clean
