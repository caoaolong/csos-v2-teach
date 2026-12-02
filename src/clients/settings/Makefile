# settings 客户端构建片段：由最外层 Makefile 负责 include，不可单独执行。
# settings 是 compositor 的 pipe 客户端（/bin/settings），空设置窗口，内容后续迭代。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、LD、OBJCOPY、UFLAGS、LIBC_A、CRT0。
ifeq ($(origin SRC_DIR),undefined)
$(error src/clients/settings/Makefile is a fragment, include it from the top-level Makefile)
endif

SETTINGS_DIR = $(SRC_DIR)/clients/settings
SETTINGS_ELF = $(BUILD_DIR)/settings.elf
SETTINGS_BIN = $(BUILD_DIR)/settings.bin

SETTINGS_SRCS_S = $(wildcard $(SETTINGS_DIR)/*.S)
SETTINGS_SRCS_C = $(wildcard $(SETTINGS_DIR)/*.c)
SETTINGS_OBJS   = $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(SETTINGS_SRCS_S)) \
               $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(SETTINGS_SRCS_C))
SETTINGS_DEPS   = $(SETTINGS_OBJS:.o=.d)

$(BUILD_DIR)/clients/settings/%.o: $(SRC_DIR)/clients/settings/%.S
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(SETTINGS_DIR) -c -o $@ $<

$(BUILD_DIR)/clients/settings/%.o: $(SRC_DIR)/clients/settings/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -I$(SETTINGS_DIR) -c -o $@ $<

# settings 程序：ELF 留符号供 gdb；由任务栏设置钮单击拉起 /bin/settings
# （crt0/libc 由 user.ld 隐入；-T 置 .o 后：ld 单遍，归档需后搜）
$(SETTINGS_ELF): $(CRT0) $(SETTINGS_OBJS) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(SETTINGS_OBJS) -T $(USER_LD)

$(SETTINGS_BIN): $(SETTINGS_ELF)
	$(OBJCOPY) -O binary $< $@
