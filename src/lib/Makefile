# 用户态 C 库构建片段：由最外层 Makefile 负责 include，不可单独执行。
# 依赖最外层定义的：SRC_DIR、BUILD_DIR、CC、AR、UFLAGS。
ifeq ($(origin SRC_DIR),undefined)
$(error src/lib/Makefile is a fragment, include it from the top-level Makefile)
endif

LIB_DIR  = $(SRC_DIR)/lib
LIBC_A   = $(BUILD_DIR)/lib/libc.a
CRT0     = $(BUILD_DIR)/lib/crt0.o
CRTI     = $(BUILD_DIR)/lib/crti.o
CRTN     = $(BUILD_DIR)/lib/crtn.o

LIB_SRCS_C = $(wildcard $(LIB_DIR)/*.c)
LIB_SRCS_S = $(filter-out $(LIB_DIR)/crt0.S $(LIB_DIR)/crti.S $(LIB_DIR)/crtn.S,$(wildcard $(LIB_DIR)/*.S))
LIBC_OBJS  = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(LIB_SRCS_C)) \
             $(patsubst $(SRC_DIR)/%.S,$(BUILD_DIR)/%.o,$(LIB_SRCS_S))
LIB_DEPS   = $(LIBC_OBJS:.o=.d) $(CRT0:.o=.d) $(CRTI:.o=.d) $(CRTN:.o=.d)

# Minimal C++ runtime/headers for CSOS user programs
CXX_DIR      = $(SRC_DIR)/cxx
CXX_INC_DIR  = $(CXX_DIR)/include
CXX_HEADER_SRCS = $(filter-out $(CXX_INC_DIR)/bits,$(wildcard $(CXX_INC_DIR)/*))
CXX_BITS_HEADER_SRCS = $(wildcard $(CXX_INC_DIR)/bits/*)
CXX_RUNTIME_OBJ = $(BUILD_DIR)/cxx/runtime.o
LIBM_OBJ        = $(BUILD_DIR)/cxx/libm.o
LIBSTDCXX_A     = $(BUILD_DIR)/lib/libstdc++.a
LIBM_A          = $(BUILD_DIR)/lib/libm.a
CXX_LIB_FLAGS   = $(UFLAGS) -I$(CXX_INC_DIR) -fno-exceptions -fno-rtti -std=gnu++17
LIB_DEPS       += $(CXX_RUNTIME_OBJ:.o=.d) $(LIBM_OBJ:.o=.d)

$(CXX_RUNTIME_OBJ): $(CXX_DIR)/runtime.cpp
	mkdir -p $(dir $@)
	$(CXX) $(CXX_LIB_FLAGS) -c -o $@ $<

$(LIBM_OBJ): $(CXX_DIR)/libm.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -c -o $@ $<

$(LIBSTDCXX_A): $(CXX_RUNTIME_OBJ)
	mkdir -p $(dir $@)
	$(AR) rcs $@ $^

$(LIBM_A): $(LIBM_OBJ)
	mkdir -p $(dir $@)
	$(AR) rcs $@ $^

$(BUILD_DIR)/lib/%.o: $(SRC_DIR)/lib/%.S
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -c -o $@ $<

# stdio.o（printf）单列 -Os：init/compositor 二进制限一页，-O0 下 vprintf 超预算
$(BUILD_DIR)/lib/stdio.o: $(SRC_DIR)/lib/stdio.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -Os -c -o $@ $<

$(BUILD_DIR)/lib/%.o: $(SRC_DIR)/lib/%.c
	mkdir -p $(dir $@)
	$(CC) $(UFLAGS) -c -o $@ $<

# 归档 libc.a（crt0 除外，链接时排第一）
$(LIBC_A): $(LIBC_OBJS)
	mkdir -p $(dir $@)
	$(AR) rcs $@ $^
