# terminal 客户端构建片段：由最外层 Makefile 负责 include，不可单独执行。
# terminal 是 compositor 的 pipe 客户端（/bin/terminal），不碰任何 /dev/* 设备。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、LD、OBJCOPY、UFLAGS、LIBC_A、CRT0。
ifeq ($(origin SRC_DIR),undefined)
$(error src/clients/terminal/Makefile is a fragment, include it from the top-level Makefile)
endif

TERMINAL_DIR = $(SRC_DIR)/clients/terminal
TERMINAL_ELF = $(BUILD_DIR)/terminal.elf
TERMINAL_BIN = $(BUILD_DIR)/terminal.bin

TERMINAL_SRCS_S = $(wildcard $(TERMINAL_DIR)/*.S)
TERMINAL_SRCS_C = $(wildcard $(TERMINAL_DIR)/*.c)
TERMINAL_OBJS   = $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(TERMINAL_SRCS_S)) \
              $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(TERMINAL_SRCS_C))
TERMINAL_DEPS   = $(TERMINAL_OBJS:.o=.d)

$(BUILD_DIR)/clients/terminal/%.o: $(SRC_DIR)/clients/terminal/%.S
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(TERMINAL_DIR) -c -o $@ $<

$(BUILD_DIR)/clients/terminal/%.o: $(SRC_DIR)/clients/terminal/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(TERMINAL_DIR) -c -o $@ $<

# terminal 程序：ELF 留符号供 gdb；由 init 拉起 /bin/terminal
# （crt0/libc 由 user.ld 隐入；-T 置 .o 后：ld 单遍，归档需后搜）
$(TERMINAL_ELF): $(CRT0) $(TERMINAL_OBJS) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(TERMINAL_OBJS) -T $(USER_LD)

$(TERMINAL_BIN): $(TERMINAL_ELF)
	$(OBJCOPY) -O binary $< $@
