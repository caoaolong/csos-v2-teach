CC      = x86_64-elf-gcc
LD      = x86_64-elf-ld
OBJCOPY = x86_64-elf-objcopy
AR      = x86_64-elf-ar

SRC_DIR    = src
KERNEL_DIR = $(SRC_DIR)/kernel
INC_DIR    = $(SRC_DIR)/inc
BUILD_DIR  = build

KERNEL     = $(BUILD_DIR)/kernel.elf

USER_LD    = $(SRC_DIR)/user.ld

include $(SRC_DIR)/lib/Makefile
include $(SRC_DIR)/widgets/Makefile
include $(SRC_DIR)/init/Makefile
include $(SRC_DIR)/services/compositor/Makefile
include $(SRC_DIR)/clients/term/Makefile
include $(SRC_DIR)/clients/fm/Makefile
include $(SRC_DIR)/clients/settings/Makefile
include $(SRC_DIR)/cmd/Makefile

CSFS       = csfs
INIT_IMG   = qemu/DMBR.img
INIT_PART  = 1
INIT_DST   = /sbin/init
COMP_DST   = /sbin/compositor
TERM_DST   = /bin/term
FM_DST     = /bin/fm
SETTINGS_DST = /bin/settings
FONT_SRC   = qemu/hda-contents/fonts/mono.ttf
FONT_DST   = /fonts/mono.ttf
FONT_CJK_SRC = qemu/hda-contents/fonts/cjk.ttf
FONT_CJK_DST = /fonts/cjk.ttf
FONT_CFG_SRC = qemu/hda-contents/font.cfg
FONT_CFG_DST = /etc/system/font.cfg
LS_DST     = /bin/ls
CAT_DST    = /bin/cat
RM_DST     = /bin/rm
MKDIR_DST  = /bin/mkdir
MV_DST     = /bin/mv
RMDIR_DST  = /bin/rmdir
TOUCH_DST  = /bin/touch
ARP_DST    = /bin/arp
PING_DST   = /bin/ping

ROOT_MIXED := $(shell cygpath -m "$(CURDIR)" 2>/dev/null || printf %s "$(CURDIR)")
PREFIX_MAP = -fdebug-prefix-map=$(ROOT_MIXED)=/csos
CFLAGS = -ffreestanding -mno-red-zone -g -O0 -mcmodel=large -fno-asynchronous-unwind-tables -I$(INC_DIR) -MMD -MP $(PREFIX_MAP)
UFLAGS = -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O0 -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR) -MMD -MP $(PREFIX_MAP)

KERNEL_SRCS_C = $(wildcard $(KERNEL_DIR)/*.c) \
                $(wildcard $(KERNEL_DIR)/*/*.c)
KERNEL_SRCS_S = $(wildcard $(KERNEL_DIR)/*.S) \
                $(wildcard $(KERNEL_DIR)/*/*.S)
KERNEL_OBJS   = $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(KERNEL_SRCS_S)) \
                $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(KERNEL_SRCS_C))
KERNEL_DEPS   = $(KERNEL_OBJS:.o=.d)

all: $(KERNEL) $(INIT_ELF) $(COMP_ELF) $(TERM_ELF) $(FM_ELF) $(SETTINGS_ELF) $(LS_ELF) $(CAT_ELF) $(RM_ELF) $(MKDIR_ELF) $(MV_ELF) $(RMDIR_ELF) $(TOUCH_ELF) $(ARP_ELF) $(PING_ELF)

-include $(KERNEL_DEPS)
-include $(INIT_DEPS)
-include $(COMP_DEPS)
-include $(TERM_DEPS)
-include $(FM_DEPS)
-include $(SETTINGS_DEPS)
-include $(LIB_DEPS)
-include $(WIDGET_DEPS)
-include $(CMD_DEPS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.S
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

KERNEL_OBJS += $(INIT_BLOB)

$(KERNEL): $(KERNEL_OBJS) $(INIT_BIN) $(KERNEL_DIR)/kernel.ld
	mkdir -p $(dir $@)
	$(LD) -T $(KERNEL_DIR)/kernel.ld -e _start -o $@ $(KERNEL_OBJS)

clean:
	rm -rf $(BUILD_DIR)

master: $(KERNEL) $(INIT_ELF) $(COMP_ELF) $(TERM_ELF) $(FM_ELF) $(SETTINGS_ELF) $(LS_ELF) $(CAT_ELF) $(RM_ELF) $(MKDIR_ELF) $(MV_ELF) $(RMDIR_ELF) $(TOUCH_ELF) $(ARP_ELF) $(PING_ELF) install-init install-compositor install-term install-fm install-settings install-font install-cjk install-font-cfg install-ls install-cat install-rm install-mkdir install-mv install-rmdir install-touch install-arp install-ping
	mkdir -p qemu/hda-contents/EFI/BOOT
	cp -f edk2\Build\OvmfX64\NOOPT_VS2026\FV\OVMF.fd OVMF.fd
	cp -f edk2\Build\CsosBootPkg\DEBUG_VS2026\X64\EfiBoot.efi qemu/hda-contents/EFI/BOOT/BOOTX64.EFI
	cp -f $(KERNEL) qemu/hda-contents/kernel.elf
	cp -f $(INIT_ELF) qemu/hda-contents/init.elf
	cp -f $(COMP_ELF) qemu/hda-contents/compositor.elf
	cp -f $(TERM_ELF) qemu/hda-contents/term.elf
	cp -f $(FM_ELF) qemu/hda-contents/fm.elf
	cp -f $(SETTINGS_ELF) qemu/hda-contents/settings.elf
	cp -f $(LS_ELF) qemu/hda-contents/ls.elf
	cp -f $(CAT_ELF) qemu/hda-contents/cat.elf
	cp -f $(RM_ELF) qemu/hda-contents/rm.elf
	cp -f $(MKDIR_ELF) qemu/hda-contents/mkdir.elf
	cp -f $(MV_ELF) qemu/hda-contents/mv.elf
	cp -f $(RMDIR_ELF) qemu/hda-contents/rmdir.elf
	cp -f $(TOUCH_ELF) qemu/hda-contents/touch.elf
	cp -f $(ARP_ELF) qemu/hda-contents/arp.elf
	cp -f $(PING_ELF) qemu/hda-contents/ping.elf

install-init: $(INIT_ELF)
	$(CSFS) $(INIT_IMG) cp $(INIT_ELF) $(INIT_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-compositor: $(COMP_ELF)
	$(CSFS) $(INIT_IMG) cp $(COMP_ELF) $(COMP_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-term: $(TERM_ELF)
	$(CSFS) $(INIT_IMG) cp $(TERM_ELF) $(TERM_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-fm: $(FM_ELF)
	$(CSFS) $(INIT_IMG) cp $(FM_ELF) $(FM_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-settings: $(SETTINGS_ELF)
	$(CSFS) $(INIT_IMG) cp $(SETTINGS_ELF) $(SETTINGS_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-font:
ifneq ($(wildcard $(FONT_SRC)),)
	$(CSFS) $(INIT_IMG) cp $(FONT_SRC) $(FONT_DST) --partition $(INIT_PART) --mkdirs --overwrite
else
	@echo "install-font: $(FONT_SRC) not staged, skip (compositor will halt)"
endif

install-cjk:
ifneq ($(wildcard $(FONT_CJK_SRC)),)
	$(CSFS) $(INIT_IMG) cp $(FONT_CJK_SRC) $(FONT_CJK_DST) --partition $(INIT_PART) --mkdirs --overwrite
else
	@echo "install-cjk: $(FONT_CJK_SRC) not staged, skip (CJK unavailable)"
endif

# 字体配置：直接安装到最终系统配置路径，init 启动时读取
install-font-cfg:
ifneq ($(wildcard $(FONT_CFG_SRC)),)
	$(CSFS) $(INIT_IMG) cp $(FONT_CFG_SRC) $(FONT_CFG_DST) --partition $(INIT_PART) --mkdirs --overwrite
else
	@echo "install-font-cfg: $(FONT_CFG_SRC) not staged, skip (compositor will halt)"
endif

install-ls: $(LS_ELF)
	$(CSFS) $(INIT_IMG) cp $(LS_ELF) $(LS_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-cat: $(CAT_ELF)
	$(CSFS) $(INIT_IMG) cp $(CAT_ELF) $(CAT_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-rm: $(RM_ELF)
	$(CSFS) $(INIT_IMG) cp $(RM_ELF) $(RM_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-mkdir: $(MKDIR_ELF)
	$(CSFS) $(INIT_IMG) cp $(MKDIR_ELF) $(MKDIR_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-mv: $(MV_ELF)
	$(CSFS) $(INIT_IMG) cp $(MV_ELF) $(MV_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-rmdir: $(RMDIR_ELF)
	$(CSFS) $(INIT_IMG) cp $(RMDIR_ELF) $(RMDIR_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-touch: $(TOUCH_ELF)
	$(CSFS) $(INIT_IMG) cp $(TOUCH_ELF) $(TOUCH_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-arp: $(ARP_ELF)
	$(CSFS) $(INIT_IMG) cp $(ARP_ELF) $(ARP_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-ping: $(PING_ELF)
	$(CSFS) $(INIT_IMG) cp $(PING_ELF) $(PING_DST) --partition $(INIT_PART) --mkdirs --overwrite

# ---- 虚拟网卡 ----
NET              ?= 1
NET_MODEL        ?= e1000
NET_MAC          ?= 52:54:00:12:34:56
NETDEV_ID        ?= n0
NET_DEV_OPTS     ?= romfile=
NET_TAP_IF       ?= TAP-CSOS

ifeq ($(NET),0)
NET_ARGS = -net none
else
NET_ARGS  = -netdev tap,id=$(NETDEV_ID),ifname="$(NET_TAP_IF)" \
            -device $(NET_MODEL),netdev=$(NETDEV_ID),mac=$(NET_MAC),$(NET_DEV_OPTS)
endif

VBOX_OUT = qemu/vbox
VM_NAME ?= CSOS
ifdef VBOX_MSDIR
VBOXMANAGE ?= $(VBOX_MSDIR)/VBoxManage.exe
else ifdef VBOX_INSTALL_PATH
VBOXMANAGE ?= $(VBOX_INSTALL_PATH)/VBoxManage.exe
else
VBOXMANAGE ?= VBoxManage
endif

VMEM ?= 2048
VBOX_NIC ?= 82540EM

vbox: master
	csos-image all --qemu qemu --out $(VBOX_OUT) --vm "$(VM_NAME)" --force
	"$(VBOXMANAGE)" modifyvm "$(VM_NAME)" --memory $(VMEM) --nictype1 $(VBOX_NIC)

# ---- 虚拟显卡 ----
GPU ?= bochs
FULLSCREEN ?= 0
ifeq ($(GPU),virtio)
VGA_ARGS = -vga none -device virtio-gpu-pci
else
VGA_ARGS = -vga std
endif
ifeq ($(FULLSCREEN),1)
VGA_ARGS += -full-screen
endif

qemu: master
	qemu-system-x86_64 \
		-s -S -m 2G \
		-smp 4 \
		-bios OVMF.fd \
		-drive format=raw,file=fat:rw:qemu/hda-contents \
		-device ahci,id=ahci0 \
		-drive format=raw,file=qemu/DMBR.img,if=none,id=hd0 \
		-device ide-hd,drive=hd0,bus=ahci0.0 \
		-drive format=raw,file=qemu/DGPT.img,if=none,id=hd1 \
		-device ide-hd,drive=hd1,bus=ahci0.1 \
		$(NET_ARGS) \
		$(VGA_ARGS) \
		-device piix3-usb-uhci,id=uhci \
		-device usb-kbd,bus=uhci.0 \
		-serial stdio \
		-debugcon file:debug.log \
		-global isa-debugcon.iobase=0x402