#!/bin/sh
# 在 build/openssh 外部构建目录中配置 OpenSSH（CSOS x86_64 交叉编译）。
# 由顶层 Makefile 的 $(OPENSSH_BUILD)/Makefile 规则调用。
set -eu

# Windows PATH 中常先命中 System32/bash（如 WSL bash），configure 会把它写入
# Makefile 的 SHELL，导致子 make 找不到 Cygwin 环境下的交叉编译器。这里前置
# Cygwin 的 /usr/bin，确保选出可用的 bash/sh 与 sed/awk 等构建工具。
PATH="/usr/bin:/bin:$PATH"
export PATH

ROOT_POSIX=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
ROOT_MIXED=$(cygpath -m "$ROOT_POSIX" 2>/dev/null || printf '%s' "$ROOT_POSIX")
BUILD_DIR="$ROOT_POSIX/build/openssh"
BUILD_DIR_MIXED=$(cygpath -m "$BUILD_DIR" 2>/dev/null || printf '%s' "$BUILD_DIR")
OPENSSL_STAGE="$ROOT_MIXED/build/openssl/pkg/usr"

mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

CC=x86_64-elf-gcc
CFLAGS="-ffreestanding -mno-red-zone -fno-builtin -fno-asynchronous-unwind-tables -g -O2"
CPPFLAGS="-I$OPENSSL_STAGE/include -I$ROOT_MIXED/src -I$ROOT_MIXED/src/lib -I$ROOT_MIXED/src/inc"
LDFLAGS="-nostartfiles -nodefaultlibs -T $ROOT_MIXED/src/user.ld -L$ROOT_MIXED/build/lib -L$OPENSSL_STAGE/lib"
LIBS="-lcrypto -lc -lgcc"
# CSOS 的 termios.h 已声明 tcsendbreak，libc.a 也已实现；显式缓存该结果，
# 避免 configure 误判后让 openbsd-compat 再编译一份同名的 tcsendbreak 桩。
ac_cv_have_decl_tcsendbreak=yes
export CC CFLAGS CPPFLAGS LDFLAGS LIBS ac_cv_have_decl_tcsendbreak

sh ../../third_party/openssh/configure \
	--host=x86_64-elf \
	--build=x86_64-pc-linux-gnu \
	--prefix=/usr \
	--sysconfdir=/etc/ssh \
	--with-privsep-path=/var/empty \
	--with-privsep-user=sshd \
	--with-ssl-dir="$OPENSSL_STAGE" \
	--without-openssl-header-check \
	--without-zlib \
	--without-pam \
	--without-selinux \
	--without-audit \
	--without-libedit \
	--without-ldns \
	--without-wtmpdb \
	--disable-pkcs11 \
	--disable-security-key \
	--disable-lastlog \
	--disable-utmp \
	--disable-utmpx \
	--disable-wtmp \
	--disable-wtmpx \
	--disable-libutil \
	--disable-pututline \
	--disable-pututxline \
	--without-stackprotect \
	--without-hardening \
	--without-retpoline \
	--without-rpath \
	--without-pie \
	--disable-etc-default-login \
	--without-shadow

# configure 生成的 COMPATINCLUDES 默认使用 Cygwin 的 /cygdrive/... 路径；
# x86_64-elf-gcc 是原生 Windows 程序，不识别该路径（会导致找不到
# openbsd-compat/include 下的 sys/queue.h、sys/tree.h 等兼容头文件），
# 这里改写为混合路径（D:/...）。
sed -i "s|^COMPATINCLUDES=.*|COMPATINCLUDES=\"$BUILD_DIR_MIXED/openbsd-compat/include\"|" \
	Makefile openbsd-compat/Makefile
