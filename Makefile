# CSOS 统一构建文件
#   make / make kernel              仅编译内核（build/kernel.elf）
#   make install                    重建并安装全部用户应用到根盘与启动盘，同时安装 sysroot
#   make install <app>              仅重建并安装一个应用（如 make install ls）
#   make install APP=<app>          同上（等价的变量形式）
#   make install-sysroot            安装标准头文件与 crt0.o/libc.a 到 /usr/{include,lib}
#   make qemu                       仅编译内核并启动 QEMU
#   make clean                      清理 build/
.DEFAULT_GOAL := all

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
INIT_IMG   = qemu/DEXT4.img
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
LS_DST     = /bin/ls
CAT_DST    = /bin/cat
RM_DST     = /bin/rm
MKDIR_DST  = /bin/mkdir
MV_DST     = /bin/mv
RMDIR_DST  = /bin/rmdir
TOUCH_DST  = /bin/touch
ARP_DST    = /bin/arp
PING_DST   = /bin/ping

EDK2_DIR   = edk2
OVMF_NEW   = $(EDK2_DIR)/Build/OvmfX64/NOOPT_VS2026/FV/OVMF.fd
BOOT_NEW   = $(EDK2_DIR)/Build/CsosBootPkg/DEBUG_VS2026/X64/EfiBoot.efi

# ---- TinyCC 交叉构建（csos 用户态） ----
TINYCC_SRC        = third_party/tinycc
TINYCC_BUILD      = $(BUILD_DIR)/tinycc
TINYCC_ELF        = $(TINYCC_BUILD)/tcc.elf
TINYCC_LIB1_DIR   = $(TINYCC_BUILD)/lib1
TINYCC_LIBTCC1    = $(TINYCC_BUILD)/libtcc1.a
TINYCC_CFLAGS     = -Wall -O2 -g -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -nostdinc -isystem ../../$(SYSROOT_INC) -DCONFIG_TCC_STATIC
TINYCC_LIB1_C     = libtcc1 stdatomic builtin va_list dsohandle
TINYCC_LIB1_S     = alloca alloca-bt atomic
TINYCC_LIB1_OBJS  = $(patsubst %,$(TINYCC_LIB1_DIR)/%.o,$(TINYCC_LIB1_C) $(TINYCC_LIB1_S))
TCC_DST           = /bin/tcc
TCC_LIBTCC1_DST   = /usr/lib/tcc/libtcc1.a
TCC_INCDIR_DST    = /usr/lib/tcc/include
TCC_LIBTCC_A_DST  = /usr/lib/libtcc.a
TCC_LIBTCC_H_DST  = /usr/include/libtcc.h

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

USER_ELFS = $(INIT_ELF) $(COMP_ELF) $(TERM_ELF) $(FM_ELF) $(SETTINGS_ELF) \
            $(LS_ELF) $(CAT_ELF) $(RM_ELF) $(MKDIR_ELF) $(MV_ELF) \
            $(RMDIR_ELF) $(TOUCH_ELF) $(ARP_ELF) $(PING_ELF)

APP_NAMES = init compositor term fm settings ls cat rm mkdir mv rmdir touch arp ping tinycc
INSTALL_SELECTABLE = $(APP_NAMES) font cjk sysroot

# ---- sysroot：标准头文件 + crt0.o/libc.a ----
SYSROOT        = $(BUILD_DIR)/sysroot
SYSROOT_INC    = $(SYSROOT)/usr/include
SYSROOT_LIB    = $(SYSROOT)/usr/lib
SYSROOT_STAMP  = $(SYSROOT)/.stamp
LIB_HEADER_SRCS = $(wildcard $(LIB_DIR)/*.h)
# stat.h 是内核对应用的 16 字节 csos_stat_t ABI 头，不属于标准 /usr/include；标准为 sys/stat.h
INC_HEADER_SRCS = $(filter-out $(INC_DIR)/stat.h $(INC_DIR)/cwidget.h,$(wildcard $(INC_DIR)/*.h))
SYS_HEADER_SRCS = $(wildcard $(INC_DIR)/sys/*.h)
SYSROOT_HEADER_SRCS = $(LIB_HEADER_SRCS) $(INC_HEADER_SRCS) $(SYS_HEADER_SRCS)

-include $(KERNEL_DEPS)
-include $(INIT_DEPS)
-include $(COMP_DEPS)
-include $(TERM_DEPS)
-include $(FM_DEPS)
-include $(SETTINGS_DEPS)
-include $(LIB_DEPS)
-include $(WIDGET_DEPS)
-include $(CMD_DEPS)

.PHONY: all kernel clean qemu install install-all install-sysroot install-tinycc sysroot vbox tinycc \
        install-init install-compositor install-term install-fm install-settings \
        install-font install-cjk install-ls install-cat install-rm install-mkdir \
        install-mv install-rmdir install-touch install-arp install-ping \
        tinycc-objects $(APP_NAMES) font cjk

all: kernel
kernel: $(KERNEL)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.S
	mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# 内核不再嵌入 init 二进制；init 由引导配置 init=... 从根文件系统加载。
$(KERNEL): $(KERNEL_OBJS) $(KERNEL_DIR)/kernel.ld
	mkdir -p $(dir $@)
	$(LD) -T $(KERNEL_DIR)/kernel.ld -e _start -o $@ $(KERNEL_OBJS)

clean:
	rm -rf $(BUILD_DIR)

# ---- 安装目标选择 ----
# 支持:
#   make install                 安装全部
#   make install ls              只安装 ls（位置参数）
#   make install APP=ls          只安装 ls（变量）
ifneq ($(filter install,$(MAKECMDGOALS)),)
  ifeq ($(strip $(APP)),)
    CMD_APPS := $(filter-out install,$(MAKECMDGOALS))
    ifeq ($(strip $(CMD_APPS)),)
      INSTALL_TARGETS := install-all
    else
      BAD_APPS := $(filter-out $(INSTALL_SELECTABLE),$(CMD_APPS))
      ifneq ($(strip $(BAD_APPS)),)
        $(error 未知应用 $(BAD_APPS)；可选: $(INSTALL_SELECTABLE))
      endif
      INSTALL_TARGETS := $(addprefix install-,$(CMD_APPS))
    endif
  else
    BAD_APPS := $(filter-out $(INSTALL_SELECTABLE),$(APP))
    ifneq ($(strip $(BAD_APPS)),)
      $(error 未知应用 $(APP)；可选: $(INSTALL_SELECTABLE))
    endif
    INSTALL_TARGETS := $(addprefix install-,$(APP))
  endif
endif

# 位置参数形式 `make install ls` 中的 ls 还需是一个合法目标，这里给已知应用名占位。
# sysroot 和 tinycc 有真实目标，不列入占位。
$(filter-out sysroot tinycc,$(INSTALL_SELECTABLE)):
	@:

install: $(INSTALL_TARGETS)

# ---- TinyCC ----
tinycc: $(TINYCC_ELF) $(TINYCC_LIBTCC1)

$(TINYCC_BUILD)/config.h: $(TINYCC_SRC)/configure Makefile | sysroot
	mkdir -p $(TINYCC_BUILD)
	cd $(TINYCC_BUILD) && sh ../../$(TINYCC_SRC)/configure \
		--cc=$(CC) --ar=$(AR) --cpu=x86_64 --targetos=Linux --prefix=/usr \
		--config-backtrace=no --config-bcheck=no --config-semlock=0 --config-predefs=no \
		--sysincludepaths='{B}/include:/usr/include' \
		--libpaths='{B}:/usr/lib' \
		--crtprefix=/usr/lib \
		--tcc-switches=-static \
		"--extra-cflags=$(TINYCC_CFLAGS)"

.PHONY: tinycc-objects
tinycc-objects: $(TINYCC_BUILD)/config.h
	$(MAKE) -C $(TINYCC_BUILD) libtcc.a tcc.o

$(TINYCC_ELF): tinycc-objects $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(TINYCC_BUILD)/tcc.o $(TINYCC_BUILD)/libtcc.a -T $(USER_LD)

$(TINYCC_LIB1_DIR)/%.o: $(TINYCC_SRC)/lib/%.c
	mkdir -p $(dir $@)
	$(CC) -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O2 -I$(TINYCC_SRC)/include -I$(SYSROOT_INC) -c -o $@ $<

$(TINYCC_LIB1_DIR)/%.o: $(TINYCC_SRC)/lib/%.S
	mkdir -p $(dir $@)
	$(CC) -ffreestanding -mno-red-zone -fno-asynchronous-unwind-tables -g -O2 -c -o $@ $<

$(TINYCC_LIBTCC1): $(TINYCC_LIB1_OBJS)
	mkdir -p $(dir $@)
	$(AR) rcs $@ $(TINYCC_LIB1_OBJS)

install-tinycc: tinycc
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(TINYCC_ELF) $(TCC_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(TINYCC_LIBTCC1) $(TCC_LIBTCC1_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(TINYCC_SRC)/include $(TCC_INCDIR_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(TINYCC_SRC)/tcclib.h $(TCC_INCDIR_DST)/tcclib.h --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(TINYCC_BUILD)/libtcc.a $(TCC_LIBTCC_A_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(TINYCC_SRC)/libtcc.h $(TCC_LIBTCC_H_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(TINYCC_ELF) qemu/hda-contents/tcc.elf

# ---- sysroot ----
sysroot: $(SYSROOT_STAMP)

$(SYSROOT_STAMP): $(SYSROOT_HEADER_SRCS) $(CRT0) $(CRTI) $(CRTN) $(LIBC_A)
	rm -rf $(SYSROOT)
	mkdir -p $(SYSROOT_INC)/sys $(SYSROOT_LIB)
	cp -f $(LIB_HEADER_SRCS) $(SYSROOT_INC)/
	cp -f $(INC_HEADER_SRCS) $(SYSROOT_INC)/
	cp -f $(SYS_HEADER_SRCS) $(SYSROOT_INC)/sys/
	cp -f $(CRT0) $(LIBC_A) $(SYSROOT_LIB)/
	cp -f $(CRT0) $(SYSROOT_LIB)/crt1.o
	cp -f $(CRTI) $(SYSROOT_LIB)/crti.o
	cp -f $(CRTN) $(SYSROOT_LIB)/crtn.o
	touch $@

install-sysroot: sysroot
	$(CSFS) $(INIT_IMG) cp $(SYSROOT_INC) /usr/include --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(SYSROOT_LIB) /usr/lib --partition $(INIT_PART) --mkdirs --overwrite

# ---- 全量 OS 安装（应用 + 字体 + sysroot + 启动盘文件） ----
# 所有 install-* 都写同一块磁盘镜像；csfs 不能并发写同一镜像（会互相覆盖位图/目录），
# 用 .WAIT 串行化安装步骤，同时保留前面编译任务的并行。
install-all: $(KERNEL) $(USER_ELFS) tinycc \
	install-init .WAIT install-compositor .WAIT install-term .WAIT install-fm .WAIT install-settings \
	.WAIT install-font .WAIT install-cjk .WAIT install-ls .WAIT install-cat .WAIT install-rm .WAIT install-mkdir \
	.WAIT install-mv .WAIT install-rmdir .WAIT install-touch .WAIT install-arp .WAIT install-ping \
	.WAIT install-sysroot .WAIT install-tinycc
	mkdir -p qemu/hda-contents/EFI/BOOT
	cp -f $(OVMF_NEW) OVMF.fd
	cp -f $(BOOT_NEW) qemu/hda-contents/EFI/BOOT/BOOTX64.EFI
	cp -f $(KERNEL) qemu/hda-contents/kernel.elf

# 单个应用的安装目标同时更新 ext4 根盘与 FAT 启动盘里的对应 ELF。
install-init: $(INIT_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(INIT_ELF) $(INIT_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(INIT_ELF) qemu/hda-contents/init.elf

install-compositor: $(COMP_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(COMP_ELF) $(COMP_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(COMP_ELF) qemu/hda-contents/compositor.elf

install-term: $(TERM_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(TERM_ELF) $(TERM_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(TERM_ELF) qemu/hda-contents/term.elf

install-fm: $(FM_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(FM_ELF) $(FM_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(FM_ELF) qemu/hda-contents/fm.elf

install-settings: $(SETTINGS_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(SETTINGS_ELF) $(SETTINGS_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(SETTINGS_ELF) qemu/hda-contents/settings.elf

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

install-ls: $(LS_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(LS_ELF) $(LS_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(LS_ELF) qemu/hda-contents/ls.elf

install-cat: $(CAT_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(CAT_ELF) $(CAT_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(CAT_ELF) qemu/hda-contents/cat.elf

install-rm: $(RM_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(RM_ELF) $(RM_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(RM_ELF) qemu/hda-contents/rm.elf

install-mkdir: $(MKDIR_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(MKDIR_ELF) $(MKDIR_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(MKDIR_ELF) qemu/hda-contents/mkdir.elf

install-mv: $(MV_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(MV_ELF) $(MV_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(MV_ELF) qemu/hda-contents/mv.elf

install-rmdir: $(RMDIR_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(RMDIR_ELF) $(RMDIR_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(RMDIR_ELF) qemu/hda-contents/rmdir.elf

install-touch: $(TOUCH_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(TOUCH_ELF) $(TOUCH_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(TOUCH_ELF) qemu/hda-contents/touch.elf

install-arp: $(ARP_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(ARP_ELF) $(ARP_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(ARP_ELF) qemu/hda-contents/arp.elf

install-ping: $(PING_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(PING_ELF) $(PING_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(PING_ELF) qemu/hda-contents/ping.elf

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

# ---- VirtualBox 镜像 ----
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

vbox: install-all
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

# 只重新编译内核并把最新 kernel.elf 同步到 FAT 启动盘，不编译/安装用户程序与根文件系统。
qemu: $(KERNEL)
	mkdir -p qemu/hda-contents
	cp -f $(KERNEL) qemu/hda-contents/kernel.elf
	qemu-system-x86_64 \
		-s -S -m 2G \
		-smp 4 \
		-bios OVMF.fd \
		-drive format=raw,file=fat:rw:qemu/hda-contents \
		-device ahci,id=ahci0 \
		-drive format=raw,file=qemu/DEXT4.img,if=none,id=hd0 \
		-device ide-hd,drive=hd0,bus=ahci0.0 \
		$(NET_ARGS) \
		$(VGA_ARGS) \
		-device piix3-usb-uhci,id=uhci \
		-device usb-kbd,bus=uhci.0 \
		-serial stdio \
		-debugcon file:debug.log \
		-global isa-debugcon.iobase=0x402
