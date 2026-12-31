# CSOS 统一构建文件
#   make / make kernel              仅编译内核（build/kernel.elf）
#   make install                    重建并安装全部用户应用到根盘与启动盘，同时安装 sysroot
#   make install <app>              仅重建并安装一个应用（如 make install ls）
#   make install APP=<app>          同上（等价的变量形式）
#   make install-sysroot            安装标准头文件与 crt0.o/libc.a 到 /usr/{include,lib}
#   make iso                        生成可 UEFI 启动的 CSOS 系统 ISO（build/csos.iso）
#   make qemu                       仅编译内核并启动 QEMU
#   make clean                      清理 build/
.DEFAULT_GOAL := all

CC      = x86_64-elf-gcc
CXX     = x86_64-elf-g++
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
include $(SRC_DIR)/clients/explorer/Makefile
include $(SRC_DIR)/clients/terminal/Makefile
include $(SRC_DIR)/clients/notepad/Makefile
include $(SRC_DIR)/clients/settings/Makefile
include $(SRC_DIR)/cmd/Makefile

CSFS       = csfs
INIT_IMG   = qemu/DEXT4.img
INIT_PART  = 1
INIT_DST   = /sbin/init
COMP_DST   = /sbin/compositor
EXPLORER_DST = /bin/explorer
TERMINAL_DST = /bin/terminal
NOTEPAD_DST  = /bin/notepad
SETTINGS_DST = /bin/settings
FONT_SRC   = qemu/hda-contents/fonts/mono.ttf
FONT_DST   = /fonts/mono.ttf
FONT_CJK_SRC = qemu/hda-contents/fonts/cjk.ttf
FONT_CJK_DST = /fonts/cjk.ttf
APP_ICONS_SRC = assets/icons.cfg
APP_ICONS_DST = /etc/icons.cfg
APP_ICON_FILES_SRC = assets/icons
APP_ICON_FILES_DST = /etc/icons
DESKTOP_CFG_SRC = assets/desktop.cfg
DESKTOP_CFG_DST = /etc/desktop.cfg
DESKTOP_BG_SRC = assets/pictures/desktop.jpg
DESKTOP_BG_DST = /etc/pictures/desktop.jpg
ACCOUNTS_PASSWD_SRC = assets/passwd
ACCOUNTS_PASSWD_DST = /etc/passwd
ACCOUNTS_GROUP_SRC = assets/group
ACCOUNTS_GROUP_DST = /etc/group
LS_DST     = /bin/ls
CAT_DST    = /bin/cat
RM_DST     = /bin/rm
MKDIR_DST  = /bin/mkdir
MV_DST     = /bin/mv
RMDIR_DST  = /bin/rmdir
TOUCH_DST  = /bin/touch
ARP_DST    = /bin/arp
PING_DST   = /bin/ping
NSLOOKUP_DST = /bin/nslookup
DIG_DST    = /bin/dig
WGET_DST   = /bin/wget
IFCONFIG_DST = /bin/ifconfig
ROUTE_DST  = /bin/route
NETSTAT_DST = /bin/netstat
HOSTS_DST  = /bin/hosts
RESOLVCONF_DST = /bin/resolvconf
SH_DST     = /bin/sh
SERVICE_DST = /bin/service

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

# ---- SQLite 交叉构建（csos 用户态） ----
# 复用 SQLite 自带的 unix VFS，不修改 third_party/sqlite，不新增 VFS 源码；
# 依赖的少量 POSIX 接口由 src/lib/ulib.c 与 src/inc 提供。
SQLITE_SRC        = third_party/sqlite
SQLITE_BUILD      = $(BUILD_DIR)/sqlite
SQLITE_A          = $(BUILD_DIR)/lib/libsqlite3.a
SQLITE3_ELF       = $(BUILD_DIR)/sqlite3.elf
SQLITE_CFLAGS     = -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O2 \
                    -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR) -I$(SQLITE_SRC) \
                    -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_WAL=1 -DSQLITE_OMIT_LOAD_EXTENSION=1 \
                    -DSQLITE_OMIT_SHARED_CACHE=1 -DSQLITE_MAX_MMAP_SIZE=0 \
                    -DSQLITE_OMIT_POPEN=1 -DSQLITE_TEMP_STORE=2 $(PREFIX_MAP)
SQLITE_OBJS       = $(SQLITE_BUILD)/sqlite3.o
SQLITE_SHELL_OBJ  = $(SQLITE_BUILD)/shell.o
SQLITE_DEPS       = $(SQLITE_OBJS:.o=.d) $(SQLITE_SHELL_OBJ:.o=.d)

# ---- libjpeg-turbo 交叉构建（csos 用户态静态库） ----
LIBJPEG_TURBO_DIR       = third_party/libjpeg-turbo
LIBJPEG_TURBO_VERSION   = 3.2.2
LIBJPEG_TURBO_BUILD     = $(BUILD_DIR)/libjpeg-turbo
LIBJPEG_TURBO_A         = $(BUILD_DIR)/lib/libjpeg.a
LIBJPEG_TURBO_PKG_STAGE = $(LIBJPEG_TURBO_BUILD)/pkg
LIBJPEG_TURBO_CFLAGS    = -ffreestanding -mno-red-zone -fno-builtin \
                          -fno-asynchronous-unwind-tables -g -O2 \
                          -I$(LIBJPEG_TURBO_DIR)/csos -I$(LIBJPEG_TURBO_DIR)/src \
                          -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR) \
                          -MMD -MP $(PREFIX_MAP)
LIBJPEG_TURBO_CORE_SRCS = \
    jcapimin.c jchuff.c jcicc.c jcinit.c jclhuff.c jcmarker.c \
    jcmaster.c jcomapi.c jcparam.c jcphuff.c jctrans.c \
    jdapimin.c jdatadst.c jdatasrc.c jdhuff.c jdicc.c jdinput.c \
    jdlhuff.c jdmarker.c jdmaster.c jdphuff.c jdtrans.c jerror.c \
    jfdctflt.c jmemmgr.c jmemnobs.c jpeg_nbits.c \
    jaricom.c jcarith.c jdarith.c
LIBJPEG_TURBO_WRAPPER_SRCS = \
    jcapistd-8.c jcapistd-12.c jcapistd-16.c \
    jccoefct-8.c jccoefct-12.c \
    jccolor-8.c jccolor-12.c jccolor-16.c \
    jcdctmgr-8.c jcdctmgr-12.c \
    jcdiffct-8.c jcdiffct-12.c jcdiffct-16.c \
    jclossls-8.c jclossls-12.c jclossls-16.c \
    jcmainct-8.c jcmainct-12.c jcmainct-16.c \
    jcprepct-8.c jcprepct-12.c jcprepct-16.c \
    jcsample-8.c jcsample-12.c jcsample-16.c \
    jdapistd-8.c jdapistd-12.c jdapistd-16.c \
    jdcoefct-8.c jdcoefct-12.c \
    jdcolor-8.c jdcolor-12.c jdcolor-16.c \
    jddctmgr-8.c jddctmgr-12.c \
    jddiffct-8.c jddiffct-12.c jddiffct-16.c \
    jdlossls-8.c jdlossls-12.c jdlossls-16.c \
    jdmainct-8.c jdmainct-12.c jdmainct-16.c \
    jdmerge-8.c jdmerge-12.c \
    jdpostct-8.c jdpostct-12.c jdpostct-16.c \
    jdsample-8.c jdsample-12.c jdsample-16.c \
    jfdctfst-8.c jfdctfst-12.c jfdctint-8.c jfdctint-12.c \
    jidctflt-8.c jidctflt-12.c jidctfst-8.c jidctfst-12.c \
    jidctint-8.c jidctint-12.c jidctred-8.c jidctred-12.c \
    jquant1-8.c jquant1-12.c jquant2-8.c jquant2-12.c \
    jutils-8.c jutils-12.c jutils-16.c
LIBJPEG_TURBO_SRCS = \
    $(addprefix $(LIBJPEG_TURBO_DIR)/src/,$(LIBJPEG_TURBO_CORE_SRCS)) \
    $(addprefix $(LIBJPEG_TURBO_DIR)/src/wrapper/,$(LIBJPEG_TURBO_WRAPPER_SRCS))
LIBJPEG_TURBO_OBJS = $(patsubst $(LIBJPEG_TURBO_DIR)/%.c,$(LIBJPEG_TURBO_BUILD)/obj/%.o,$(LIBJPEG_TURBO_SRCS))
LIBJPEG_TURBO_DEPS = $(LIBJPEG_TURBO_OBJS:.o=.d)

# ---- zlib 交叉构建（libpng 依赖） ----
ZLIB_DIR       = third_party/zlib
ZLIB_VERSION   = 1.3.2
ZLIB_BUILD     = $(BUILD_DIR)/zlib
ZLIB_A         = $(BUILD_DIR)/lib/libz.a
ZLIB_PKG_STAGE = $(ZLIB_BUILD)/pkg
ZLIB_CFLAGS    = -ffreestanding -mno-red-zone -fno-builtin \
                 -fno-asynchronous-unwind-tables -g -O2 \
                 -I$(ZLIB_DIR) -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR) \
                 -DHAVE_UNISTD_H=1 -DHAVE_STDARG_H=1 -MMD -MP $(PREFIX_MAP)
ZLIB_SRCS = \
    adler32.c compress.c crc32.c deflate.c gzclose.c gzlib.c gzread.c \
    gzwrite.c infback.c inffast.c inflate.c inftrees.c trees.c uncompr.c \
    zutil.c
ZLIB_OBJS = $(patsubst %.c,$(ZLIB_BUILD)/obj/%.o,$(ZLIB_SRCS))
ZLIB_DEPS = $(ZLIB_OBJS:.o=.d)

# ---- libpng 交叉构建（依赖 zlib） ----
LIBPNG_DIR       = third_party/libpng
LIBPNG_VERSION   = 1.6.59
LIBPNG_BUILD     = $(BUILD_DIR)/libpng
LIBPNG_A         = $(BUILD_DIR)/lib/libpng.a
LIBPNG_PKG_STAGE = $(LIBPNG_BUILD)/pkg
LIBPNG_CFLAGS    = -ffreestanding -mno-red-zone -fno-builtin \
                   -fno-asynchronous-unwind-tables -g -O2 \
                   -I$(LIBPNG_DIR)/csos -I$(LIBPNG_DIR) -I$(ZLIB_DIR) \
                   -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR) \
                   -MMD -MP $(PREFIX_MAP)
LIBPNG_SRCS = \
    png.c pngerror.c pngget.c pngmem.c pngpread.c pngread.c pngrio.c \
    pngrtran.c pngrutil.c pngset.c pngtrans.c pngwio.c pngwrite.c \
    pngwtran.c pngwutil.c
LIBPNG_OBJS = $(patsubst %.c,$(LIBPNG_BUILD)/obj/%.o,$(LIBPNG_SRCS))
LIBPNG_DEPS = $(LIBPNG_OBJS:.o=.d)

# ---- Redis cross build (csos userland, single-threaded) ----
REDIS_DIR       = third_party/redis
REDIS_SRC       = $(REDIS_DIR)/src
REDIS_CSOS      = $(REDIS_DIR)/csos
REDIS_DEP_DIR   = $(REDIS_DIR)/deps
REDIS_VERSION   = 7.2.17
REDIS_BUILD     = $(BUILD_DIR)/redis
REDIS_PKG_STAGE = $(REDIS_BUILD)/pkg
REDIS_SERVER_ELF = $(BUILD_DIR)/redis-server.elf
REDIS_CLI_ELF   = $(BUILD_DIR)/redis-cli.elf
REDIS_SERVER_DST = /bin/redis-server
REDIS_CLI_DST   = /bin/redis-cli
REDIS_CFLAGS    = -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O2 -std=gnu11 \
                  -I$(REDIS_CSOS) -I$(REDIS_DEP_DIR)/hiredis -I$(REDIS_SRC) \
                  -I$(REDIS_DEP_DIR)/lua/src -I$(REDIS_DEP_DIR)/hdr_histogram \
                  -I$(REDIS_DEP_DIR)/fpconv -I$(REDIS_DEP_DIR)/linenoise \
                  -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR) \
                  -DHAVE_EPOLL=1 -DBYTE_ORDER=1234 -DLITTLE_ENDIAN=1234 -DBIG_ENDIAN=4321 \
                  -DREDIS_STATIC= -MMD -MP $(PREFIX_MAP)
REDIS_LUA_CFLAGS = $(REDIS_CFLAGS) -DLUA_ANSI -DENABLE_CJSON_GLOBAL -DLUA_USE_MKSTEMP
REDIS_SERVER_SRCS = adlist.c quicklist.c ae.c anet.c dict.c server.c sds.c zmalloc.c \
    lzf_c.c lzf_d.c pqsort.c zipmap.c sha1.c ziplist.c release.c networking.c util.c \
    object.c db.c replication.c rdb.c t_string.c t_list.c t_set.c t_zset.c t_hash.c \
    config.c aof.c pubsub.c multi.c debug.c sort.c intset.c syncio.c cluster.c crc16.c \
    endianconv.c slowlog.c eval.c bio.c rio.c rand.c memtest.c syscheck.c crcspeed.c \
    crc64.c bitops.c sentinel.c notify.c setproctitle.c blocked.c hyperloglog.c latency.c \
    sparkline.c redis-check-rdb.c redis-check-aof.c geo.c lazyfree.c module.c evict.c \
    expire.c geohash.c geohash_helper.c childinfo.c defrag.c siphash.c rax.c t_stream.c \
    listpack.c localtime.c lolwut.c lolwut5.c lolwut6.c acl.c tracking.c socket.c tls.c \
    sha256.c timeout.c setcpuaffinity.c monotonic.c mt19937-64.c resp_parser.c call_reply.c \
    script_lua.c script.c functions.c function_lua.c commands.c strl.c connection.c unix.c \
    logreqres.c
REDIS_CLI_SRCS = anet.c adlist.c dict.c redis-cli.c zmalloc.c release.c ae.c \
    redisassert.c crcspeed.c crc64.c siphash.c crc16.c monotonic.c cli_common.c \
    mt19937-64.c strl.c cli_commands.c
REDIS_HIREDIS_SRCS = alloc.c net.c hiredis.c sds.c async.c read.c sockcompat.c
REDIS_LUA_SRCS = lapi.c lcode.c ldebug.c ldo.c ldump.c lfunc.c lgc.c llex.c lmem.c \
    lobject.c lopcodes.c lparser.c lstate.c lstring.c ltable.c ltm.c lundump.c lvm.c \
    lzio.c strbuf.c fpconv.c lauxlib.c lbaselib.c ldblib.c liolib.c lmathlib.c \
    loslib.c ltablib.c lstrlib.c loadlib.c linit.c lua_cjson.c lua_struct.c \
    lua_cmsgpack.c lua_bit.c
REDIS_SERVER_OBJS = $(addprefix $(REDIS_BUILD)/obj/,$(REDIS_SERVER_SRCS:.c=.o)) \
    $(addprefix $(REDIS_BUILD)/hiredis/,$(REDIS_HIREDIS_SRCS:.c=.o)) \
    $(addprefix $(REDIS_BUILD)/lua/,$(REDIS_LUA_SRCS:.c=.o)) \
    $(REDIS_BUILD)/hdr_histogram.o $(REDIS_BUILD)/fpconv_dtoa.o \
    $(REDIS_BUILD)/compat.o
REDIS_CLI_OBJS = $(addprefix $(REDIS_BUILD)/obj/,$(REDIS_CLI_SRCS:.c=.o)) \
    $(addprefix $(REDIS_BUILD)/hiredis/,$(REDIS_HIREDIS_SRCS:.c=.o)) \
    $(REDIS_BUILD)/linenoise.o $(REDIS_BUILD)/compat.o
REDIS_DEPS_ALL = $(REDIS_SERVER_OBJS:.o=.d) $(REDIS_CLI_OBJS:.o=.d)

# ---- OpenSSL libcrypto cross build (static, single-threaded) ----
OPENSSL_DIR       = third_party/openssl
OPENSSL_CSOS      = $(OPENSSL_DIR)/csos
OPENSSL_VERSION   = 3.5.9
OPENSSL_BUILD     = $(BUILD_DIR)/openssl
OPENSSL_A         = $(BUILD_DIR)/lib/libcrypto.a
OPENSSL_PKG_STAGE = $(OPENSSL_BUILD)/pkg
OPENSSL_PKG_STAMP = $(OPENSSL_BUILD)/.pkg-stage
OPENSSL_CONFIGURE_CFLAGS = -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O2 -I$(ROOT_MIXED)/third_party/openssl/csos -I$(ROOT_MIXED)/src -I$(ROOT_MIXED)/src/lib -I$(ROOT_MIXED)/src/inc
OPENSSL_CONFIGURE_CPPFLAGS = -I$(ROOT_MIXED)/third_party/openssl/csos -I$(ROOT_MIXED)/src -I$(ROOT_MIXED)/src/lib -I$(ROOT_MIXED)/src/inc
OPENSSL_COMPAT_CFLAGS = -ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O2 -I$(OPENSSL_CSOS) -I$(SRC_DIR) -I$(LIB_DIR) -I$(INC_DIR)
OPENSSL_CONFIG_ARGS = linux-x86_64 --cross-compile-prefix=x86_64-elf- --prefix=/usr --openssldir=/etc/ssl \
    no-shared no-dso no-threads no-asm no-tests no-apps no-docs no-filenames \
    no-engine no-module no-legacy no-comp no-sock no-srtp no-srp no-ct no-cms \
    no-ocsp no-ts no-whirlpool no-sm2 no-sm3 no-sm4 no-aria no-camellia no-idea \
    no-seed no-bf no-cast no-md2 no-md4 no-mdc2 no-rc2 no-rc4 no-rc5 no-ripemd \
    no-des no-zlib no-quic no-ui-console no-cmp

# ---- OpenSSH cross build (server side, static OpenSSL 3.5.9 libcrypto) ----
OPENSSH_DIR         = third_party/openssh
OPENSSH_VERSION     = 10.6p2
OPENSSH_BUILD       = $(BUILD_DIR)/openssh
OPENSSH_PKG_STAGE   = $(OPENSSH_BUILD)/pkg
OPENSSH_SSHD        = $(OPENSSH_BUILD)/sshd
OPENSSH_SESSION     = $(OPENSSH_BUILD)/sshd-session
OPENSSH_AUTH        = $(OPENSSH_BUILD)/sshd-auth
OPENSSH_KEYGEN      = $(OPENSSH_BUILD)/ssh-keygen
OPENSSH_SSH         = $(OPENSSH_BUILD)/ssh
OPENSSH_SCP         = $(OPENSSH_BUILD)/scp
OPENSSH_BUILD_STAMP = $(OPENSSH_BUILD)/.built
OPENSSH_HOSTKEY_DIR = $(OPENSSH_BUILD)/hostkeys
OPENSSH_HOSTKEY_ED25519 = $(OPENSSH_HOSTKEY_DIR)/ssh_host_ed25519_key
OPENSSH_HOSTKEY_RSA     = $(OPENSSH_HOSTKEY_DIR)/ssh_host_rsa_key
OPENSSH_CONFIG_SRC  = assets/ssh/sshd_config
HOST_SSH_KEYGEN    ?= ssh-keygen




# ---- 包仓库（packages/）与 cpm 安装位置 ----
PACKAGES_DIR      = packages
CPM_DST           = /bin/cpm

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

USER_ELFS = $(INIT_ELF) $(COMP_ELF) $(EXPLORER_ELF) $(TERMINAL_ELF) \
            $(NOTEPAD_ELF) $(SETTINGS_ELF) $(LS_ELF) $(CAT_ELF) $(RM_ELF) \
            $(MKDIR_ELF) $(MV_ELF) $(RMDIR_ELF) $(TOUCH_ELF) $(ARP_ELF) \
            $(PING_ELF) $(NSLOOKUP_ELF) $(DIG_ELF) $(WGET_ELF) $(IFCONFIG_ELF) \
            $(ROUTE_ELF) $(NETSTAT_ELF) $(HOSTS_ELF) $(RESOLVCONF_ELF) $(CPM_ELF) $(SH_ELF) $(SERVICE_ELF) \
            $(USER_CMD_ELFS)

APP_NAMES = init compositor explorer terminal notepad settings ls cat rm mkdir mv rmdir touch arp ping nslookup dig wget ifconfig route netstat hosts resolvconf tinycc cpm sh service services redis id whoami groups su passwd useradd userdel groupadd groupdel usermod
INSTALL_SELECTABLE = $(APP_NAMES) font cjk icons desktop accounts sysroot openssh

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
-include $(EXPLORER_DEPS)
-include $(TERMINAL_DEPS)
-include $(NOTEPAD_DEPS)
-include $(SETTINGS_DEPS)
-include $(LIB_DEPS)
-include $(WIDGET_DEPS)
-include $(CMD_DEPS)
-include $(SQLITE_DEPS)
-include $(LIBJPEG_TURBO_DEPS)
-include $(ZLIB_DEPS)
-include $(LIBPNG_DEPS)
-include $(REDIS_DEPS_ALL)

.PHONY: all kernel clean qemu iso install install-all install-sysroot install-tinycc sysroot vbox tinycc \
        install-init install-compositor install-explorer install-terminal \
        install-notepad install-settings \
        install-font install-cjk install-icons install-desktop install-ls install-cat install-rm install-mkdir \
        install-mv install-rmdir install-touch install-arp install-ping \
        install-nslookup install-dig install-wget install-ifconfig \
        install-route install-netstat install-hosts install-resolvconf install-cpm install-sh install-service install-redis install-services install-accounts install-openssh \
        tinycc-objects sqlite3 package-sqlite3 libjpeg-turbo package-libjpeg-turbo \
        zlib package-zlib libpng package-libpng redis-server redis-cli package-redis libcrypto package-openssl \
        openssh package-openssh package-binutils package-gcc cpm $(APP_NAMES) font cjk icons desktop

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
$(filter-out sysroot tinycc cpm accounts openssh,$(INSTALL_SELECTABLE)):
	@:

install: $(INSTALL_TARGETS)

# ---- TinyCC ----
tinycc: $(TINYCC_ELF) $(TINYCC_LIBTCC1)

# TinyCC 0.9.28rc configure 即使目标是交叉编译，只要 cross_prefix 为空就会尝试
# 用交叉 cc 编译并运行宿主机 conftest（必然找不到宿主机头文件/无法执行）。
# 传一个仅含空格的 cross_prefix 使其走交叉分支跳过 conftest；GNU make 会忽略
# config.mak 中 CC/AR 值前的空格，实际命令仍是 $(CC)/$(AR)。
$(TINYCC_BUILD)/config.h: $(TINYCC_SRC)/configure Makefile | sysroot
	mkdir -p $(TINYCC_BUILD)
	cd $(TINYCC_BUILD) && sh ../../$(TINYCC_SRC)/configure \
		--cc=$(CC) --ar=$(AR) --cpu=x86_64 --targetos=Linux --prefix=/usr \
		--cross-prefix=' ' \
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

# ---- SQLite ----
$(SQLITE_OBJS): $(SQLITE_SRC)/sqlite3.c
	mkdir -p $(dir $@)
	$(CC) $(SQLITE_CFLAGS) -c -o $@ $<

$(SQLITE_SHELL_OBJ): $(SQLITE_SRC)/shell.c
	mkdir -p $(dir $@)
	$(CC) $(SQLITE_CFLAGS) -c -o $@ $<

$(SQLITE_A): $(SQLITE_OBJS)
	mkdir -p $(dir $@)
	$(AR) rcs $@ $(SQLITE_OBJS)

sqlite3: $(SQLITE3_ELF)

$(SQLITE3_ELF): $(SQLITE_SHELL_OBJ) $(SQLITE_A) $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(SQLITE_SHELL_OBJ) -lsqlite3 -T $(USER_LD)

# 把编译好的 ELF 发布到 packages/ 包仓库（生成 meta 并刷新 index）
package-sqlite3: $(SQLITE3_ELF)
	sh tools/mkpkg.sh sqlite3 3.55.0 $(SQLITE3_ELF) /bin/sqlite3 "SQLite 3.55.0 command-line shell"

# ---- libjpeg-turbo ----
$(LIBJPEG_TURBO_BUILD)/obj/%.o: $(LIBJPEG_TURBO_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(LIBJPEG_TURBO_CFLAGS) -c -o $@ $<

$(LIBJPEG_TURBO_A): $(LIBJPEG_TURBO_OBJS)
	mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(LIBJPEG_TURBO_OBJS)

libjpeg-turbo: $(LIBJPEG_TURBO_A)

package-libjpeg-turbo: $(LIBJPEG_TURBO_A)
	rm -rf $(LIBJPEG_TURBO_PKG_STAGE)
	mkdir -p $(LIBJPEG_TURBO_PKG_STAGE)/usr/include $(LIBJPEG_TURBO_PKG_STAGE)/usr/lib
	cp -f $(LIBJPEG_TURBO_DIR)/src/jpeglib.h $(LIBJPEG_TURBO_PKG_STAGE)/usr/include/
	cp -f $(LIBJPEG_TURBO_DIR)/src/jmorecfg.h $(LIBJPEG_TURBO_PKG_STAGE)/usr/include/
	cp -f $(LIBJPEG_TURBO_DIR)/src/jerror.h $(LIBJPEG_TURBO_PKG_STAGE)/usr/include/
	cp -f $(LIBJPEG_TURBO_DIR)/csos/jconfig.h $(LIBJPEG_TURBO_PKG_STAGE)/usr/include/
	cp -f $(LIBJPEG_TURBO_A) $(LIBJPEG_TURBO_PKG_STAGE)/usr/lib/libjpeg.a
	sh tools/mkpkg.sh libjpeg-turbo $(LIBJPEG_TURBO_VERSION) $(LIBJPEG_TURBO_PKG_STAGE) / "libjpeg-turbo 3.2.2 JPEG codec (static libjpeg.a + headers) for CSOS x86_64"

# ---- zlib ----
$(ZLIB_BUILD)/obj/%.o: $(ZLIB_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(ZLIB_CFLAGS) -c -o $@ $<

$(ZLIB_A): $(ZLIB_OBJS)
	mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(ZLIB_OBJS)

zlib: $(ZLIB_A)

package-zlib: $(ZLIB_A)
	rm -rf $(ZLIB_PKG_STAGE)
	mkdir -p $(ZLIB_PKG_STAGE)/usr/include $(ZLIB_PKG_STAGE)/usr/lib
	cp -f $(ZLIB_DIR)/zlib.h $(ZLIB_DIR)/zconf.h $(ZLIB_PKG_STAGE)/usr/include/
	cp -f $(ZLIB_A) $(ZLIB_PKG_STAGE)/usr/lib/libz.a
	sh tools/mkpkg.sh zlib $(ZLIB_VERSION) $(ZLIB_PKG_STAGE) / "zlib 1.3.2 compression library (static libz.a + headers) for CSOS x86_64"

# ---- libpng ----
$(LIBPNG_BUILD)/obj/%.o: $(LIBPNG_DIR)/%.c
	mkdir -p $(dir $@)
	$(CC) $(LIBPNG_CFLAGS) -c -o $@ $<

$(LIBPNG_A): $(LIBPNG_OBJS)
	mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(LIBPNG_OBJS)

libpng: $(LIBPNG_A) $(ZLIB_A)

package-libpng: $(LIBPNG_A) $(ZLIB_A)
	rm -rf $(LIBPNG_PKG_STAGE)
	mkdir -p $(LIBPNG_PKG_STAGE)/usr/include $(LIBPNG_PKG_STAGE)/usr/lib
	cp -f $(LIBPNG_DIR)/png.h $(LIBPNG_DIR)/pngconf.h $(LIBPNG_PKG_STAGE)/usr/include/
	cp -f $(LIBPNG_DIR)/csos/pnglibconf.h $(LIBPNG_PKG_STAGE)/usr/include/
	cp -f $(LIBPNG_A) $(LIBPNG_PKG_STAGE)/usr/lib/libpng.a
	sh tools/mkpkg.sh libpng $(LIBPNG_VERSION) $(LIBPNG_PKG_STAGE) / "libpng 1.6.59 PNG image library (static libpng.a + headers) for CSOS x86_64"

# ---- 自举工具链软件包（来自 build/toolchain 已构建产物） ----
# ---- OpenSSL libcrypto ----
$(OPENSSL_BUILD)/Makefile: $(OPENSSL_DIR)/Configure $(OPENSSL_DIR)/VERSION.dat $(OPENSSL_CSOS)/compat.c
	mkdir -p $(OPENSSL_BUILD)
	cd $(OPENSSL_BUILD) && CFLAGS="$(OPENSSL_CONFIGURE_CFLAGS)" CPPFLAGS="$(OPENSSL_CONFIGURE_CPPFLAGS)" \
		perl ../../third_party/openssl/Configure $(OPENSSL_CONFIG_ARGS)

$(OPENSSL_A): $(OPENSSL_BUILD)/Makefile $(OPENSSL_CSOS)/compat.c
	cd $(OPENSSL_BUILD) && $(MAKE) PERL=perl build_generated
	cd $(OPENSSL_BUILD) && $(MAKE) PERL=perl libcrypto.a
	mkdir -p $(dir $@)
	$(CC) $(OPENSSL_COMPAT_CFLAGS) -c -o $(OPENSSL_BUILD)/compat.o $(OPENSSL_CSOS)/compat.c
	cp -f $(OPENSSL_BUILD)/libcrypto.a $@
	$(AR) rcs $@ $(OPENSSL_BUILD)/compat.o

libcrypto: $(OPENSSL_A)

$(OPENSSL_PKG_STAMP): $(OPENSSL_A)
	rm -rf $(OPENSSL_PKG_STAGE)
	mkdir -p $(OPENSSL_PKG_STAGE)/usr/include/openssl $(OPENSSL_PKG_STAGE)/usr/lib
	cp -f $(OPENSSL_DIR)/include/openssl/*.h $(OPENSSL_PKG_STAGE)/usr/include/openssl/
	cp -f $(OPENSSL_BUILD)/include/openssl/*.h $(OPENSSL_PKG_STAGE)/usr/include/openssl/
	cp -f $(OPENSSL_A) $(OPENSSL_PKG_STAGE)/usr/lib/libcrypto.a
	touch $@

package-openssl: $(OPENSSL_PKG_STAMP)
	sh tools/mkpkg.sh openssl $(OPENSSL_VERSION) $(OPENSSL_PKG_STAGE) / "OpenSSL 3.5.9 libcrypto (static libcrypto.a + headers) for CSOS x86_64"

# ---- OpenSSH ----
$(OPENSSH_BUILD)/Makefile: tools/configure-openssh.sh $(OPENSSH_DIR)/configure $(OPENSSL_PKG_STAMP) $(LIBC_A)
	mkdir -p $(OPENSSH_BUILD)
	sh tools/configure-openssh.sh

$(OPENSSH_BUILD_STAMP): $(OPENSSH_BUILD)/Makefile $(OPENSSL_PKG_STAMP) $(LIBC_A)
	rm -f $(OPENSSH_SSHD) $(OPENSSH_SESSION) $(OPENSSH_AUTH) $(OPENSSH_KEYGEN) $(OPENSSH_SSH) $(OPENSSH_SCP)
	$(MAKE) -C $(OPENSSH_BUILD) sshd sshd-session sshd-auth ssh-keygen ssh scp
	touch $@

openssh: $(OPENSSH_BUILD_STAMP)

$(OPENSSH_HOSTKEY_DIR)/.ready:
	mkdir -p $(OPENSSH_HOSTKEY_DIR)
	$(HOST_SSH_KEYGEN) -q -t ed25519 -N "" -f $(OPENSSH_HOSTKEY_ED25519)
	$(HOST_SSH_KEYGEN) -q -t rsa -b 3072 -N "" -f $(OPENSSH_HOSTKEY_RSA)
	touch $@

install-openssh: $(OPENSSH_BUILD_STAMP) $(OPENSSH_HOSTKEY_DIR)/.ready
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_SSHD) /usr/sbin/sshd --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_SESSION) /usr/libexec/sshd-session --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_AUTH) /usr/libexec/sshd-auth --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_KEYGEN) /usr/bin/ssh-keygen --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_SSH) /usr/bin/ssh --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_SCP) /usr/bin/scp --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_CONFIG_SRC) /etc/ssh/sshd_config --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/services/sshd.service /etc/services/sshd.service --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/ssh/var-empty /var/empty --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/ssh/var-run /var/run --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_HOSTKEY_ED25519) /etc/ssh/ssh_host_ed25519_key --partition $(INIT_PART) --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_HOSTKEY_ED25519).pub /etc/ssh/ssh_host_ed25519_key.pub --partition $(INIT_PART) --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_HOSTKEY_RSA) /etc/ssh/ssh_host_rsa_key --partition $(INIT_PART) --overwrite
	$(CSFS) $(INIT_IMG) cp $(OPENSSH_HOSTKEY_RSA).pub /etc/ssh/ssh_host_rsa_key.pub --partition $(INIT_PART) --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 /usr/sbin/sshd /usr/libexec/sshd-session /usr/libexec/sshd-auth /usr/bin/ssh-keygen /usr/bin/ssh /usr/bin/scp
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 600 /etc/ssh/ssh_host_ed25519_key /etc/ssh/ssh_host_rsa_key
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 644 /etc/services/sshd.service

package-openssh: $(OPENSSH_BUILD_STAMP)
	rm -rf $(OPENSSH_PKG_STAGE)
	mkdir -p $(OPENSSH_PKG_STAGE)/usr/sbin $(OPENSSH_PKG_STAGE)/usr/libexec $(OPENSSH_PKG_STAGE)/usr/bin \
		$(OPENSSH_PKG_STAGE)/etc/ssh $(OPENSSH_PKG_STAGE)/etc/services \
		$(OPENSSH_PKG_STAGE)/var/empty $(OPENSSH_PKG_STAGE)/var/run
	cp -f $(OPENSSH_SSHD) $(OPENSSH_PKG_STAGE)/usr/sbin/sshd
	cp -f $(OPENSSH_SESSION) $(OPENSSH_PKG_STAGE)/usr/libexec/sshd-session
	cp -f $(OPENSSH_AUTH) $(OPENSSH_PKG_STAGE)/usr/libexec/sshd-auth
	cp -f $(OPENSSH_KEYGEN) $(OPENSSH_PKG_STAGE)/usr/bin/ssh-keygen
	cp -f $(OPENSSH_SSH) $(OPENSSH_PKG_STAGE)/usr/bin/ssh
	cp -f $(OPENSSH_SCP) $(OPENSSH_PKG_STAGE)/usr/bin/scp
	cp -f $(OPENSSH_CONFIG_SRC) $(OPENSSH_PKG_STAGE)/etc/ssh/sshd_config
	cp -f assets/services/sshd.service $(OPENSSH_PKG_STAGE)/etc/services/sshd.service
	cp -f assets/ssh/var-empty/README $(OPENSSH_PKG_STAGE)/var/empty/README
	cp -f assets/ssh/var-run/README $(OPENSSH_PKG_STAGE)/var/run/README
	chmod 755 $(OPENSSH_PKG_STAGE)/usr/sbin/sshd $(OPENSSH_PKG_STAGE)/usr/libexec/sshd-session \
		$(OPENSSH_PKG_STAGE)/usr/libexec/sshd-auth $(OPENSSH_PKG_STAGE)/usr/bin/ssh-keygen \
		$(OPENSSH_PKG_STAGE)/usr/bin/ssh $(OPENSSH_PKG_STAGE)/usr/bin/scp
	chmod 644 $(OPENSSH_PKG_STAGE)/etc/ssh/sshd_config $(OPENSSH_PKG_STAGE)/etc/services/sshd.service \
		$(OPENSSH_PKG_STAGE)/var/empty/README $(OPENSSH_PKG_STAGE)/var/run/README
	sh tools/mkpkg.sh openssh $(OPENSSH_VERSION) $(OPENSSH_PKG_STAGE) / "OpenSSH 10.6p2 server and client (sshd, sshd-session, sshd-auth, ssh-keygen, ssh, scp) for CSOS x86_64"

# ---- Redis ----
$(REDIS_BUILD)/obj/%.o: $(REDIS_SRC)/%.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_CFLAGS) -c -o $@ $<

$(REDIS_BUILD)/hiredis/%.o: $(REDIS_DEP_DIR)/hiredis/%.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_CFLAGS) -c -o $@ $<

$(REDIS_BUILD)/lua/%.o: $(REDIS_DEP_DIR)/lua/src/%.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_LUA_CFLAGS) -c -o $@ $<

$(REDIS_BUILD)/hdr_histogram.o: $(REDIS_DEP_DIR)/hdr_histogram/hdr_histogram.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_CFLAGS) -DHDR_MALLOC_INCLUDE=\"hdr_redis_malloc.h\" -c -o $@ $<

$(REDIS_BUILD)/fpconv_dtoa.o: $(REDIS_DEP_DIR)/fpconv/fpconv_dtoa.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_CFLAGS) -c -o $@ $<

$(REDIS_BUILD)/linenoise.o: $(REDIS_DEP_DIR)/linenoise/linenoise.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_CFLAGS) -c -o $@ $<

$(REDIS_BUILD)/compat.o: $(REDIS_CSOS)/compat.c
	mkdir -p $(dir $@)
	$(CC) $(REDIS_CFLAGS) -c -o $@ $<

$(REDIS_SERVER_ELF): $(REDIS_SERVER_OBJS) $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(REDIS_SERVER_OBJS) -T $(USER_LD)

$(REDIS_CLI_ELF): $(REDIS_CLI_OBJS) $(CRT0) $(LIBC_A) $(USER_LD)
	mkdir -p $(dir $@)
	$(LD) -L$(BUILD_DIR)/lib -o $@ $(REDIS_CLI_OBJS) -T $(USER_LD)

redis-server: $(REDIS_SERVER_ELF)
redis-cli: $(REDIS_CLI_ELF)

package-redis: $(REDIS_SERVER_ELF) $(REDIS_CLI_ELF)
	rm -rf $(REDIS_PKG_STAGE)
	mkdir -p $(REDIS_PKG_STAGE)/bin $(REDIS_PKG_STAGE)/etc/services
	cp -f $(REDIS_SERVER_ELF) $(REDIS_PKG_STAGE)/bin/redis-server
	cp -f $(REDIS_CLI_ELF) $(REDIS_PKG_STAGE)/bin/redis-cli
	cp -f assets/services/redis.service $(REDIS_PKG_STAGE)/etc/services/redis.service
	chmod 755 $(REDIS_PKG_STAGE)/bin/redis-server $(REDIS_PKG_STAGE)/bin/redis-cli
	chmod 644 $(REDIS_PKG_STAGE)/etc/services/redis.service
	sh tools/mkpkg.sh redis $(REDIS_VERSION) $(REDIS_PKG_STAGE) / "Redis 7.2.17 (redis-server + redis-cli) for CSOS x86_64"

BINUTILS_PKG_STAGE = build/toolchain/pkg-binutils
GCC_PKG_STAGE      = build/toolchain/pkg-gcc

package-binutils:
	mkdir -p $(BINUTILS_PKG_STAGE)/usr/bin
	cp -f build/toolchain/binutils-build/binutils/ar $(BINUTILS_PKG_STAGE)/usr/bin/ar
	cp -f build/toolchain/binutils-build/binutils/nm-new $(BINUTILS_PKG_STAGE)/usr/bin/nm
	cp -f build/toolchain/binutils-build/gas/as-new $(BINUTILS_PKG_STAGE)/usr/bin/as
	cp -f build/toolchain/binutils-build/ld/ld-new $(BINUTILS_PKG_STAGE)/usr/bin/ld
	sh tools/mkpkg.sh binutils 2.42 $(BINUTILS_PKG_STAGE) / "GNU Binutils 2.42 (as, ld, ar, nm) for CSOS"

package-gcc:
	rm -rf $(GCC_PKG_STAGE)
	mkdir -p $(GCC_PKG_STAGE)/usr/bin \
		$(GCC_PKG_STAGE)/usr/libexec/gcc/x86_64-csos/13.2.0 \
		$(GCC_PKG_STAGE)/usr/lib/gcc/x86_64-csos/13.2.0
	cp -f build/toolchain/gcc-deploy/usr/bin/gcc $(GCC_PKG_STAGE)/usr/bin/gcc
	cp -f build/toolchain/gcc-deploy/usr/bin/cpp $(GCC_PKG_STAGE)/usr/bin/cpp
	cp -f build/toolchain/gcc-deploy/usr/libexec/gcc/x86_64-csos/13.2.0/cc1 $(GCC_PKG_STAGE)/usr/libexec/gcc/x86_64-csos/13.2.0/cc1
	cp -f build/toolchain/gcc-deploy/usr/libexec/gcc/x86_64-csos/13.2.0/collect2 $(GCC_PKG_STAGE)/usr/libexec/gcc/x86_64-csos/13.2.0/collect2
	cp -f build/toolchain/gcc-deploy/usr/libexec/gcc/x86_64-csos/13.2.0/lto-wrapper $(GCC_PKG_STAGE)/usr/libexec/gcc/x86_64-csos/13.2.0/lto-wrapper
	cp -f build/toolchain/gcc-deploy/usr/lib/gcc/x86_64-csos/13.2.0/crtbegin.o $(GCC_PKG_STAGE)/usr/lib/gcc/x86_64-csos/13.2.0/crtbegin.o
	cp -f build/toolchain/gcc-deploy/usr/lib/gcc/x86_64-csos/13.2.0/crtend.o $(GCC_PKG_STAGE)/usr/lib/gcc/x86_64-csos/13.2.0/crtend.o
	cp -f build/toolchain/gcc-deploy/usr/lib/gcc/x86_64-csos/13.2.0/libgcc.a $(GCC_PKG_STAGE)/usr/lib/gcc/x86_64-csos/13.2.0/libgcc.a
	cp -f build/toolchain/gcc-deploy/usr/lib/gcc/x86_64-csos/13.2.0/libgcov.a $(GCC_PKG_STAGE)/usr/lib/gcc/x86_64-csos/13.2.0/libgcov.a
	cp -R build/toolchain/gcc-deploy/usr/lib/gcc/x86_64-csos/13.2.0/include $(GCC_PKG_STAGE)/usr/lib/gcc/x86_64-csos/13.2.0/include
	cp -f build/toolchain/gcc-deploy/usr/bin/gcc $(GCC_PKG_STAGE)/usr/bin/cc
	sh tools/mkpkg.sh gcc 13.2.0 $(GCC_PKG_STAGE) / "GCC 13.2.0 C compiler (gcc/cc, cpp, cc1, libgcc) for CSOS"

# ---- cpm 包管理器 ----
cpm: $(CPM_ELF)

install-cpm: $(CPM_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(CPM_ELF) $(CPM_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(CPM_ELF) qemu/hda-contents/cpm.elf

install-sh: $(SH_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(SH_ELF) $(SH_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(SH_DST)
	cp -f $(SH_ELF) qemu/hda-contents/sh.elf

install-service: $(SERVICE_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(SERVICE_ELF) $(SERVICE_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(SERVICE_DST)
	cp -f $(SERVICE_ELF) qemu/hda-contents/service.elf

install-services:
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp assets/services/sshd.service /etc/services/sshd.service --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/services/redis.service /etc/services/redis.service --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/services/var-log/README /var/log/README --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 644 /etc/services/sshd.service /etc/services/redis.service /var/log/README

install-redis: $(REDIS_SERVER_ELF) $(REDIS_CLI_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(REDIS_SERVER_ELF) $(REDIS_SERVER_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(REDIS_CLI_ELF) $(REDIS_CLI_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/services/redis.service /etc/services/redis.service --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(REDIS_SERVER_DST) $(REDIS_CLI_DST)
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 644 /etc/services/redis.service
	cp -f $(REDIS_SERVER_ELF) qemu/hda-contents/redis-server.elf
	cp -f $(REDIS_CLI_ELF) qemu/hda-contents/redis-cli.elf

# ---- sysroot ----
sysroot: $(SYSROOT_STAMP)

$(SYSROOT_STAMP): $(SYSROOT_HEADER_SRCS) $(CXX_HEADER_SRCS) $(CXX_BITS_HEADER_SRCS) $(CRT0) $(CRTI) $(CRTN) $(LIBC_A) $(LIBSTDCXX_A) $(LIBM_A) $(SQLITE_A) $(SQLITE_SRC)/sqlite3.h
	mkdir -p $(SYSROOT_INC)/sys $(SYSROOT_INC)/bits $(SYSROOT_LIB)
	cp -f $(LIB_HEADER_SRCS) $(SYSROOT_INC)/
	cp -f $(INC_HEADER_SRCS) $(SYSROOT_INC)/
	cp -f $(SYS_HEADER_SRCS) $(SYSROOT_INC)/sys/
	cp -f $(SQLITE_SRC)/sqlite3.h $(SYSROOT_INC)/
	cp -f $(CXX_HEADER_SRCS) $(SYSROOT_INC)/
	cp -f $(CXX_BITS_HEADER_SRCS) $(SYSROOT_INC)/bits/
	cp -f $(CRT0) $(LIBC_A) $(LIBSTDCXX_A) $(LIBM_A) $(SQLITE_A) $(SYSROOT_LIB)/
	cp -f $(CRT0) $(SYSROOT_LIB)/crt1.o
	cp -f $(CRTI) $(SYSROOT_LIB)/crti.o
	cp -f $(CRTN) $(SYSROOT_LIB)/crtn.o
	cp -f $(SRC_DIR)/user-csos.ld $(SYSROOT_LIB)/csos-user.ld
	touch $@

install-sysroot: sysroot
	$(CSFS) $(INIT_IMG) cp $(SYSROOT_INC) /usr/include --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(SYSROOT_LIB) /usr/lib --partition $(INIT_PART) --mkdirs --overwrite

# ---- 全量 OS 安装（应用 + 字体 + sysroot + 启动盘文件） ----
# 所有 install-* 都写同一块磁盘镜像；csfs 不能并发写同一镜像（会互相覆盖位图/目录），
# 用 .WAIT 串行化安装步骤，同时保留前面编译任务的并行。
install-all: $(KERNEL) $(USER_ELFS) tinycc openssh redis-server redis-cli \
	install-init .WAIT install-compositor .WAIT install-explorer .WAIT install-terminal .WAIT install-notepad .WAIT install-settings \
	.WAIT install-font .WAIT install-cjk .WAIT install-icons .WAIT install-desktop .WAIT install-ls .WAIT install-cat .WAIT install-rm .WAIT install-mkdir \
	.WAIT install-mv .WAIT install-rmdir .WAIT install-touch .WAIT install-arp .WAIT install-ping \
	.WAIT install-nslookup .WAIT install-dig .WAIT install-wget .WAIT install-ifconfig \
	.WAIT install-route .WAIT install-netstat .WAIT install-hosts .WAIT install-resolvconf .WAIT install-cpm .WAIT install-sh .WAIT install-service \
	.WAIT install-accounts .WAIT install-id .WAIT install-whoami .WAIT install-groups .WAIT install-su .WAIT install-passwd \
	.WAIT install-useradd .WAIT install-userdel .WAIT install-groupadd .WAIT install-groupdel .WAIT install-usermod \
	.WAIT install-redis .WAIT install-openssh .WAIT install-services .WAIT install-sysroot .WAIT install-tinycc
	mkdir -p qemu/hda-contents/EFI/BOOT
	cp -f $(OVMF_NEW) OVMF.fd
	cp -f $(BOOT_NEW) qemu/hda-contents/EFI/BOOT/BOOTX64.EFI
	cp -f $(KERNEL) qemu/hda-contents/kernel.elf

# 单个应用的安装目标同时更新 ext4 根盘与 FAT 启动盘里的对应 ELF。
install-init: $(INIT_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(INIT_ELF) $(INIT_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(INIT_DST)
	cp -f $(INIT_ELF) qemu/hda-contents/init.elf

install-compositor: $(COMP_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(COMP_ELF) $(COMP_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(COMP_DST)
	cp -f $(COMP_ELF) qemu/hda-contents/compositor.elf

install-explorer: $(EXPLORER_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(EXPLORER_ELF) $(EXPLORER_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(EXPLORER_DST)
	cp -f $(EXPLORER_ELF) qemu/hda-contents/explorer.elf

install-terminal: $(TERMINAL_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(TERMINAL_ELF) $(TERMINAL_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(TERMINAL_DST)
	cp -f $(TERMINAL_ELF) qemu/hda-contents/terminal.elf

install-notepad: $(NOTEPAD_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(NOTEPAD_ELF) $(NOTEPAD_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(NOTEPAD_DST)
	cp -f $(NOTEPAD_ELF) qemu/hda-contents/notepad.elf

install-settings: $(SETTINGS_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(SETTINGS_ELF) $(SETTINGS_DST) --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 755 $(SETTINGS_DST)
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

install-icons:
	$(CSFS) $(INIT_IMG) cp $(APP_ICONS_SRC) $(APP_ICONS_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(APP_ICON_FILES_SRC) $(APP_ICON_FILES_DST) --partition $(INIT_PART) --mkdirs --overwrite

install-desktop:
	$(CSFS) $(INIT_IMG) cp $(DESKTOP_CFG_SRC) $(DESKTOP_CFG_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(DESKTOP_BG_SRC) $(DESKTOP_BG_DST) --partition $(INIT_PART) --mkdirs --overwrite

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

install-nslookup: $(NSLOOKUP_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(NSLOOKUP_ELF) $(NSLOOKUP_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(NSLOOKUP_ELF) qemu/hda-contents/nslookup.elf

install-dig: $(DIG_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(DIG_ELF) $(DIG_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(DIG_ELF) qemu/hda-contents/dig.elf

install-wget: $(WGET_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(WGET_ELF) $(WGET_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(WGET_ELF) qemu/hda-contents/wget.elf

install-ifconfig: $(IFCONFIG_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(IFCONFIG_ELF) $(IFCONFIG_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(IFCONFIG_ELF) qemu/hda-contents/ifconfig.elf

install-route: $(ROUTE_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(ROUTE_ELF) $(ROUTE_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(ROUTE_ELF) qemu/hda-contents/route.elf

install-netstat: $(NETSTAT_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(NETSTAT_ELF) $(NETSTAT_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(NETSTAT_ELF) qemu/hda-contents/netstat.elf

install-hosts: $(HOSTS_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(HOSTS_ELF) $(HOSTS_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(HOSTS_ELF) qemu/hda-contents/hosts.elf

install-resolvconf: $(RESOLVCONF_ELF)
	mkdir -p qemu/hda-contents
	$(CSFS) $(INIT_IMG) cp $(RESOLVCONF_ELF) $(RESOLVCONF_DST) --partition $(INIT_PART) --mkdirs --overwrite
	cp -f $(RESOLVCONF_ELF) qemu/hda-contents/resolvconf.elf

install-accounts:
	$(CSFS) $(INIT_IMG) cp $(ACCOUNTS_PASSWD_SRC) $(ACCOUNTS_PASSWD_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp $(ACCOUNTS_GROUP_SRC) $(ACCOUNTS_GROUP_DST) --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/shadow /etc/shadow --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/users/root /root --partition $(INIT_PART) --mkdirs --overwrite
	$(CSFS) $(INIT_IMG) cp assets/users/home/csos /home/csos --partition $(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 644 /etc/passwd /etc/group
	node tools/csfs-chmod.mjs $(INIT_IMG) $(INIT_PART) 600 /etc/shadow

# ---- 用户管理命令 ----
USER_CMD_NAMES = id whoami groups su passwd useradd userdel groupadd groupdel usermod
USER_CMD_SUID  = su passwd
define USER_CMD_INSTALL_RULE
install-$(1): $$(BUILD_DIR)/$(1).elf
	mkdir -p qemu/hda-contents
	$$(CSFS) $$(INIT_IMG) cp $$(BUILD_DIR)/$(1).elf /bin/$(1) --partition $$(INIT_PART) --mkdirs --overwrite
	node tools/csfs-chmod.mjs $$(INIT_IMG) $$(INIT_PART) $(if $(filter $(1),$(USER_CMD_SUID)),4755,755) /bin/$(1)
	cp -f $$(BUILD_DIR)/$(1).elf qemu/hda-contents/$(1).elf
endef
$(foreach c,$(USER_CMD_NAMES),$(eval $(call USER_CMD_INSTALL_RULE,$(c))))

# ---- 虚拟网卡 ----
NET              ?= user
NET_MODEL        ?= e1000
NET_MAC          ?= 52:54:00:12:34:56
NETDEV_ID        ?= n0
NET_DEV_OPTS     ?= romfile=
NET_TAP_IF       ?= TAP-CSOS
NET_USER_OPTS    ?= ipv6=off

ifeq ($(NET),user)
NET_ARGS  = -netdev user,id=$(NETDEV_ID),$(NET_USER_OPTS) \
            -device $(NET_MODEL),netdev=$(NETDEV_ID),mac=$(NET_MAC),$(NET_DEV_OPTS)
else ifeq ($(NET),tap)
NET_ARGS  = -netdev tap,id=$(NETDEV_ID),ifname="$(NET_TAP_IF)" \
            -device $(NET_MODEL),netdev=$(NETDEV_ID),mac=$(NET_MAC),$(NET_DEV_OPTS)
else
$(error NET 必须是 user 或 tap，当前为 '$(NET)')
endif

# ---- VirtualBox 镜像 ----
VBOX_OUT = qemu/vbox
VBOX_ESP_STAGE = $(VBOX_OUT)/.esp-stage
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

# 当前根盘为单盘 DEXT4.img（hd0p0）；VirtualBox 映射为：
#   IDE  Primary Master : ESP.vhd（UEFI 启动盘，由 hda-contents 打包）
#   SATA port 0         : DEXT4.vdi（唯一数据/根盘，root=hd0p0）
# ESP 生成复用 csos-image build-esp；其 CLI 版本检查仍要求 --qemu 目录含
# DMBR.img/DGPT.img，故在临时 staging 目录放入占位文件避免改动 qemu/。
# 若虚拟机已存在且已关机，会先卸下旧介质再挂载新生成的 ESP.vhd/DEXT4.vdi。
vbox: install-all
	@set -e; \
	VBOX="$(VBOXMANAGE)"; \
	VM="$(VM_NAME)"; \
	OUT="$(VBOX_OUT)"; \
	STAGE="$(VBOX_ESP_STAGE)"; \
	OUT_POSIX="$$(pwd)/$$OUT"; \
	OUT_WIN=$$(cygpath -m "$$OUT_POSIX" 2>/dev/null || printf '%s' "$$OUT_POSIX"); \
	DEXT4_WIN=$$(cygpath -m "$$(pwd)/qemu/DEXT4.img" 2>/dev/null || printf '%s' "$$(pwd)/qemu/DEXT4.img"); \
	trap 'rm -rf "$$STAGE"' EXIT; \
	echo "[vbox] 生成 ESP 启动盘..."; \
	rm -rf "$$STAGE"; \
	mkdir -p "$$STAGE/hda-contents/EFI/BOOT" "$$OUT"; \
	cp -f qemu/hda-contents/EFI/BOOT/BOOTX64.EFI "$$STAGE/hda-contents/EFI/BOOT/"; \
	cp -f qemu/hda-contents/kernel.elf "$$STAGE/hda-contents/"; \
	cp -f qemu/hda-contents/csos.cfg "$$STAGE/hda-contents/"; \
	: > "$$STAGE/DMBR.img"; \
	: > "$$STAGE/DGPT.img"; \
	csos-image build-esp --qemu "$$STAGE" --out "$$OUT" --force; \
	rm -rf "$$STAGE"; \
	VM_EXISTS=0; \
	if "$$VBOX" showvminfo "$$VM" --machinereadable >/dev/null 2>&1; then \
		VM_EXISTS=1; \
		STATE=$$("$$VBOX" showvminfo "$$VM" --machinereadable | tr -d '\r' | sed -n 's/^VMState="\(.*\)"/\1/p'); \
		if [ "$$STATE" != "poweroff" ] && [ "$$STATE" != "aborted" ]; then \
			echo "错误：虚拟机 $$VM 当前状态为 $$STATE，请先关机后重跑 make vbox" >&2; \
			exit 1; \
		fi; \
		echo "[vbox] 卸下旧虚拟机 $$VM 的介质附件..."; \
		for slot in "IDE 0 0" "IDE 0 1" "IDE 1 0" "IDE 1 1" "SATA 0 0" "SATA 1 0"; do \
			set -- $$slot; \
			"$$VBOX" storageattach "$$VM" --storagectl "$$1" --port "$$2" --device "$$3" --type hdd --medium none >/dev/null 2>&1 || true; \
		done; \
	fi; \
	for old in "$$OUT_WIN/ESP.vhd" "$$OUT_WIN/DEXT4.vdi" "$$OUT_WIN/DMBR.vdi" "$$OUT_WIN/DGPT.vdi"; do \
		"$$VBOX" closemedium disk "$$old" >/dev/null 2>&1 || true; \
	done; \
	rm -f "$$OUT/ESP.vhd.new" "$$OUT/DEXT4.vdi.new"; \
	echo "[vbox] 转换 ESP.img -> ESP.vhd 与 DEXT4.img -> DEXT4.vdi..."; \
	"$$VBOX" convertfromraw "$$OUT_WIN/ESP.img" "$$OUT_WIN/ESP.vhd.new" --format VHD --variant Fixed; \
	"$$VBOX" convertfromraw "$$DEXT4_WIN" "$$OUT_WIN/DEXT4.vdi.new" --format VDI; \
	"$$VBOX" closemedium disk "$$OUT_WIN/ESP.vhd.new" >/dev/null 2>&1 || true; \
	"$$VBOX" closemedium disk "$$OUT_WIN/DEXT4.vdi.new" >/dev/null 2>&1 || true; \
	mv -f "$$OUT/ESP.vhd.new" "$$OUT/ESP.vhd"; \
	mv -f "$$OUT/DEXT4.vdi.new" "$$OUT/DEXT4.vdi"; \
	rm -f "$$OUT/DMBR.vdi" "$$OUT/DGPT.vdi" "$$OUT/ESP.vdi" "$$OUT/create-vm.bat"; \
	if [ "$$VM_EXISTS" = 0 ]; then \
		echo "[vbox] 创建虚拟机 $$VM..."; \
		"$$VBOX" createvm --name "$$VM" --ostype "Other_64" --register >/dev/null; \
		"$$VBOX" modifyvm "$$VM" --memory "$(VMEM)" --cpus 1 --firmware efi --chipset piix3 --ioapic on --audio none --boot1 disk --boot2 none --boot3 none --boot4 none --graphicscontroller vboxvga --vram 128 --mouse ps2 --keyboard ps2 --nic1 nat --nictype1 "$(VBOX_NIC)" >/dev/null; \
		"$$VBOX" storagectl "$$VM" --name IDE --add ide >/dev/null; \
		"$$VBOX" storagectl "$$VM" --name SATA --add sata --controller IntelAhci --portcount 2 >/dev/null; \
	else \
		INFO=$$("$$VBOX" showvminfo "$$VM" --machinereadable | tr -d '\r'); \
		echo "$$INFO" | grep -q '^storagecontrollername[0-9]*="IDE"' || "$$VBOX" storagectl "$$VM" --name IDE --add ide >/dev/null; \
		echo "$$INFO" | grep -q '^storagecontrollername[0-9]*="SATA"' || "$$VBOX" storagectl "$$VM" --name SATA --add sata --controller IntelAhci --portcount 2 >/dev/null; \
		"$$VBOX" modifyvm "$$VM" --memory "$(VMEM)" --nictype1 "$(VBOX_NIC)" >/dev/null; \
	fi; \
	"$$VBOX" modifyvm "$$VM" --uart1 0x3F8 4 --uartmode1 file "$$OUT_WIN/serial.log" >/dev/null; \
	"$$VBOX" storageattach "$$VM" --storagectl IDE --port 0 --device 0 --type hdd --medium "$$OUT_WIN/ESP.vhd" >/dev/null; \
	"$$VBOX" storageattach "$$VM" --storagectl SATA --port 0 --device 0 --type hdd --medium "$$OUT_WIN/DEXT4.vdi" >/dev/null; \
	echo "[vbox] 完成：$$VM 已挂载 IDE ESP.vhd + SATA port0 DEXT4.vdi（串口日志 $$OUT/serial.log）"

# ---- ISO 系统镜像 ----
# 混合 ISO：UEFI 通过 El Torito 加载 FAT32 ESP 启动镜像，内核通过 IDE/ATAPI
# 以 512 字节虚拟块读取同一张光盘上的 GPT 分区并挂载 ext4 根文件系统。
ISO ?= build/csos.iso
ISO_BOOT_EFI := $(shell if [ -f "$(BOOT_NEW)" ]; then printf '%s' "$(BOOT_NEW)"; \
	elif [ -f "qemu/hda-contents/EFI/BOOT/BOOTX64.EFI" ]; then printf '%s' "qemu/hda-contents/EFI/BOOT/BOOTX64.EFI"; \
	else printf '%s' "$(BOOT_NEW)"; fi)
ISO_FONTS := $(wildcard qemu/hda-contents/fonts/mono.ttf qemu/hda-contents/fonts/cjk.ttf)

iso: $(ISO)

$(ISO): $(KERNEL) $(USER_ELFS) tinycc sysroot openssh redis-server redis-cli $(OPENSSH_HOSTKEY_DIR)/.ready \
        $(ISO_BOOT_EFI) $(ISO_FONTS) tools/mkiso.mjs \
        $(wildcard assets/icons/*) assets/icons.cfg assets/desktop.cfg assets/pictures/desktop.jpg assets/passwd assets/group \
        assets/ssh/sshd_config assets/services/sshd.service assets/services/redis.service assets/services/var-log/README
	mkdir -p $(dir $@)
	node tools/mkiso.mjs --out $@ --boot-efi $(ISO_BOOT_EFI) --kernel $(KERNEL)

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
