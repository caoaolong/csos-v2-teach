# fm 客户端构建片段：由最外层 Makefile 负责 include，不可单独执行。
# fm 是 compositor 的 pipe 客户端（/bin/fm），只读目录与分区，不碰 /dev/* 设备。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、LD、OBJCOPY、UFLAGS、LIBC_A、CRT0。
ifeq ($(origin SRC_DIR),undefined)
$(error src/clients/fm/Makefile is a fragment, include it from the top-level Makefile)
endif

FM_DIR = $(SRC_DIR)/clients/fm
FM_ELF = $(BUILD_DIR)/fm.elf
FM_BIN = $(BUILD_DIR)/fm.bin

FM_SRCS_S = $(wildcard $(FM_DIR)/*.S)
FM_SRCS_C = $(wildcard $(FM_DIR)/*.c)
FM_OBJS   = $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(FM_SRCS_S)) \
               $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(FM_SRCS_C))
FM_DEPS   = $(FM_OBJS:.o=.d)

$(BUILD_DIR)/clients/fm/%.o: $(SRC_DIR)/clients/fm/%.S
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(FM_DIR) -c -o $@ $<

$(BUILD_DIR)/clients/fm/%.o: $(SRC_DIR)/clients/fm/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(FM_DIR) -c -o $@ $<

# fm 程序：ELF 留符号供 gdb；由桌面图标双击拉起 /bin/fm
# （crt0/libc 由 user.ld 隐入；-T 置 .o 后：ld 单遍，归档需后搜）
$(FM_ELF): $(CRT0) $(FM_OBJS) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(FM_OBJS) -T $(USER_LD)

$(FM_BIN): $(FM_ELF)
	$(OBJCOPY) -O binary $< $@
