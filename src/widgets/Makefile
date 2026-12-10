# widgets 基础组件库构建片段：由最外层 Makefile 负责 include，不可单独执行。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、AR、UFLAGS、LIBC_A。
# 产物并入 libc.a（与 lib fragment 的归档规则叠加 prerequisites），
# 客户端无需改链接命令。
ifeq ($(origin SRC_DIR),undefined)
$(error src/widgets/Makefile is a fragment, include it from the top-level Makefile)
endif

WIDGETS_DIR   = $(SRC_DIR)/widgets
WIDGET_SRCS_C = $(wildcard $(WIDGETS_DIR)/*.c)
WIDGET_OBJS   = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(WIDGET_SRCS_C))
WIDGET_DEPS   = $(WIDGET_OBJS:.o=.d)

$(BUILD_DIR)/widgets/%.o: $(SRC_DIR)/widgets/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -c -o $@ $<

$(LIBC_A): $(WIDGET_OBJS)
