# notepad 客户端构建片段：由最外层 Makefile 负责 include，不可单独执行。
# notepad 是 compositor 的 pipe 客户端（/bin/notepad），文本编辑器。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、LD、OBJCOPY、UFLAGS、LIBC_A、CRT0。
ifeq ($(origin SRC_DIR),undefined)
$(error src/clients/notepad/Makefile is a fragment, include it from the top-level Makefile)
endif

NOTEPAD_DIR = $(SRC_DIR)/clients/notepad
NOTEPAD_ELF = $(BUILD_DIR)/notepad.elf
NOTEPAD_BIN = $(BUILD_DIR)/notepad.bin

NOTEPAD_SRCS_S = $(wildcard $(NOTEPAD_DIR)/*.S)
NOTEPAD_SRCS_C = $(wildcard $(NOTEPAD_DIR)/*.c)
NOTEPAD_OBJS   = $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(NOTEPAD_SRCS_S)) \
                 $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(NOTEPAD_SRCS_C))
NOTEPAD_DEPS   = $(NOTEPAD_OBJS:.o=.d)

$(BUILD_DIR)/clients/notepad/%.o: $(SRC_DIR)/clients/notepad/%.S
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(NOTEPAD_DIR) -c -o $@ $<

$(BUILD_DIR)/clients/notepad/%.o: $(SRC_DIR)/clients/notepad/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(NOTEPAD_DIR) -c -o $@ $<

# notepad 程序：ELF 留符号供 gdb；由桌面图标双击拉起 /bin/notepad
# （crt0/libc 由 user.ld 隐入的 -T 与 .o 后：ld 单遍，归档需后搜索）
$(NOTEPAD_ELF): $(CRT0) $(NOTEPAD_OBJS) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(NOTEPAD_OBJS) -T $(USER_LD)

$(NOTEPAD_BIN): $(NOTEPAD_ELF)
	$(OBJCOPY) -O binary $< $@
