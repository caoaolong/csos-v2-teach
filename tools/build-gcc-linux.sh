#!/bin/bash
# Build a Linux-hosted x86_64-csos cross GCC 13.2 (host=x86_64-pc-linux-gnu,
# target=x86_64-csos) inside WSL/Ubuntu.
#
# Prerequisites:
#   - Linux-hosted x86_64-csos binutils installed in /opt/csos
#   - build/toolchain/gcc-13.2.0.tar.xz in the CSOS repository
#   - build-essential, flex, bison, texinfo, libgmp-dev, libmpfr-dev,
#     libmpc-dev, libisl-dev, python3
set -e
ROOT="${CSOS_ROOT:-$(cd "$(dirname "$0")/.." && pwd -P)}"
SRC=/root/gcc-13.2.0
BUILD=/root/csos-gcc-build
PREFIX=/opt/csos
SYSROOT="$ROOT/build/sysroot"
TARBALL="$ROOT/build/toolchain/gcc-13.2.0.tar.xz"

if [ ! -d "$SRC" ]; then
    tar -xJf "$TARBALL" -C /root
fi

python3 - "$SRC" <<'PY'
import pathlib, sys
src = pathlib.Path(sys.argv[1])

def replace_once(rel, old, new):
    p = src / rel
    with p.open("r", encoding="utf-8") as f:
        t = f.read()
    if new in t:
        return
    if old not in t:
        raise SystemExit("pattern not found in %s" % rel)
    with p.open("w", encoding="utf-8") as f:
        f.write(t.replace(old, new, 1))

replace_once(
    "config.sub",
    "\t     | cygwin* | msys* | pe* | moss* | proelf* | rtems* \\\n",
    "\t     | csos* | cygwin* | msys* | pe* | moss* | proelf* | rtems* \\\n",
)
replace_once(
    "gcc/config.gcc",
    "x86_64-*-elf*)\n\ttm_file=\"${tm_file} i386/unix.h i386/att.h elfos.h newlib-stdint.h i386/i386elf.h i386/x86-64.h\"\n\t;;\n",
    "x86_64-*-csos*)\n\ttm_file=\"${tm_file} i386/unix.h i386/att.h elfos.h newlib-stdint.h i386/i386elf.h i386/x86-64.h i386/csos.h\"\n\t;;\nx86_64-*-elf*)\n\ttm_file=\"${tm_file} i386/unix.h i386/att.h elfos.h newlib-stdint.h i386/i386elf.h i386/x86-64.h\"\n\t;;\n",
)
replace_once(
    "libgcc/config.host",
    "x86_64-*-elf* | x86_64-*-rtems*)\n\ttmake_file=\"$tmake_file i386/t-crtstuff t-crtstuff-pic t-libgcc-pic\"\n\tcase ${host} in\n\t  x86_64-*-rtems*)\n\t    extra_parts=\"$extra_parts crti.o crtn.o\"\n\t    ;;\n\tesac\n\t;;\n",
    "x86_64-*-elf* | x86_64-*-rtems* | x86_64-*-csos*)\n\ttmake_file=\"$tmake_file i386/t-crtstuff t-crtstuff-pic t-libgcc-pic\"\n\tcase ${host} in\n\t  x86_64-*-rtems*)\n\t    extra_parts=\"$extra_parts crti.o crtn.o\"\n\t    ;;\n\t  x86_64-*-csos*)\n\t    extra_parts=\"$extra_parts crtbegin.o crtend.o\"\n\t    ;;\n\tesac\n\t;;\n",
)

csos_h = src / "gcc/config/i386/csos.h"
csos_h.write_text("""/* Target definitions for CSOS on x86-64.  */
#ifndef CSOS_X86_64_H
#define CSOS_X86_64_H

#undef TARGET_OS_CPP_BUILTINS
#define TARGET_OS_CPP_BUILTINS() \\
  do { builtin_define ("__csos__"); builtin_define ("__CSOS__"); } while (0)

#undef LINK_SPEC
#define LINK_SPEC "-static -T %R/usr/lib/csos-user.ld"

#undef STARTFILE_SPEC
#define STARTFILE_SPEC "crt0.o%s crtbegin.o%s"

#undef ENDFILE_SPEC
#define ENDFILE_SPEC "crtend.o%s"

#undef LIB_SPEC
#define LIB_SPEC "-lc"

#endif
""")
PY

mkdir -p "$BUILD" "$PREFIX"
cd "$BUILD"
if [ ! -f Makefile ]; then
    "$SRC/configure" \
        --build=x86_64-pc-linux-gnu \
        --host=x86_64-pc-linux-gnu \
        --target=x86_64-csos \
        --prefix="$PREFIX" \
        --with-sysroot="$SYSROOT" \
        --with-as="$PREFIX/bin/x86_64-csos-as" \
        --with-ld="$PREFIX/bin/x86_64-csos-ld" \
        --enable-languages=c,c++ \
        --disable-bootstrap \
        --disable-shared \
        --enable-static \
        --disable-nls \
        --disable-threads \
        --disable-multilib \
        --disable-libgomp \
        --disable-libssp \
        --disable-libquadmath \
        --disable-libstdcxx-pch \
        --disable-libstdcxx \
        --disable-lto \
        --disable-libatomic \
        --disable-libvtv \
        --disable-libsanitizer \
        --disable-fixincludes
fi

make -j"$(nproc)" all-gcc all-target-libgcc
make install-gcc install-target-libgcc
echo "Built: $PREFIX/bin/x86_64-csos-gcc"
