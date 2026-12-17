# explorer 客户端构建片段：由最外层 Makefile 负责 include，不可单独执行。
# explorer 是 compositor 的 pipe 客户端（/bin/explorer），只读目录与分区，不碰 /dev/* 设备。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、LD、OBJCOPY、UFLAGS、LIBC_A、CRT0。
ifeq ($(origin SRC_DIR),undefined)
$(error src/clients/explorer/Makefile is a fragment, include it from the top-level Makefile)
endif

EXPLORER_DIR = $(SRC_DIR)/clients/explorer
EXPLORER_ELF = $(BUILD_DIR)/explorer.elf
EXPLORER_BIN = $(BUILD_DIR)/explorer.bin

EXPLORER_SRCS_S = $(wildcard $(EXPLORER_DIR)/*.S)
EXPLORER_SRCS_C = $(wildcard $(EXPLORER_DIR)/*.c)
EXPLORER_OBJS   = $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(EXPLORER_SRCS_S)) \
               $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(EXPLORER_SRCS_C))
EXPLORER_DEPS   = $(EXPLORER_OBJS:.o=.d)

$(BUILD_DIR)/clients/explorer/%.o: $(SRC_DIR)/clients/explorer/%.S
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(EXPLORER_DIR) -c -o $@ $<

$(BUILD_DIR)/clients/explorer/%.o: $(SRC_DIR)/clients/explorer/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(EXPLORER_DIR) -c -o $@ $<

# explorer 程序：ELF 留符号供 gdb；由桌面图标双击拉起 /bin/explorer
# （crt0/libc 由 user.ld 隐入；-T 置 .o 后：ld 单遍，归档需后搜）
$(EXPLORER_ELF): $(CRT0) $(EXPLORER_OBJS) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(EXPLORER_OBJS) -T $(USER_LD)

$(EXPLORER_BIN): $(EXPLORER_ELF)
	$(OBJCOPY) -O binary $< $@
