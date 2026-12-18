#!/bin/bash
# Cross-build GMP, MPFR and MPC for x86_64-csos and install them into
# build/sysroot/usr/{include,lib}.  Required for building a CSOS-hosted GCC.
#
# Run inside WSL (Ubuntu csos-build) after `make sysroot` and after the
# Linux-hosted x86_64-csos GCC toolchain is installed in /opt/csos.
#
# Prerequisite source tarballs (placed in build/toolchain/deps/ on the host):
#   gmp-6.2.1.tar.xz
#   mpfr-4.2.1.tar.xz
#   mpc-1.3.1.tar.gz
set -e
ROOT="${CSOS_ROOT:-$(cd "$(dirname "$0")/.." && pwd -P)}"
SYSROOT="$ROOT/build/sysroot"
CROSS="${CSOS_CROSS_BIN:-/opt/csos/bin}"
DEPS="${CSOS_GCC_DEPS:-/root/deps}"
SRC="$DEPS/src"

if [ ! -x "$CROSS/x86_64-csos-gcc" ] || [ ! -x "$CROSS/x86_64-csos-g++" ]; then
    echo "missing Linux-hosted x86_64-csos-gcc/g++; run tools/build-gcc-linux.sh first" >&2
    exit 1
fi
if [ ! -f "$SYSROOT/usr/lib/crt0.o" ] || [ ! -f "$SYSROOT/usr/lib/libstdc++.a" ]; then
    echo "missing CSOS sysroot C/C++ runtime; run 'make sysroot' (and install sysroot components) first" >&2
    exit 1
fi
mkdir -p "$DEPS" "$SRC"
for f in gmp-6.2.1.tar.xz mpfr-4.2.1.tar.xz mpc-1.3.1.tar.gz; do
    if [ ! -f "$DEPS/$f" ]; then
        if [ -f "$ROOT/build/toolchain/deps/$f" ]; then
            cp -f "$ROOT/build/toolchain/deps/$f" "$DEPS/$f"
        else
            echo "missing $DEPS/$f (copy from build/toolchain/deps or download)" >&2
            exit 1
        fi
    fi
done

export CC="$CROSS/x86_64-csos-gcc"
export CXX="$CROSS/x86_64-csos-g++"
export AR="$CROSS/x86_64-csos-ar"
export RANLIB="$CROSS/x86_64-csos-ranlib"
export NM="$CROSS/x86_64-csos-nm"
export CC_FOR_BUILD=/usr/bin/gcc
export CFLAGS="-g -O0"
cd "$SRC"

for tb in "$DEPS"/*.tar.xz; do
    name=$(basename "$tb" .tar.xz)
    if [ ! -d "$SRC/$name" ]; then
        tar -xJf "$tb" -C "$SRC"
    fi
done
if [ ! -d "$SRC/mpc-1.3.1" ]; then
    tar -xzf "$DEPS/mpc-1.3.1.tar.gz" -C "$SRC"
fi

for d in gmp-6.2.1 mpfr-4.2.1 mpc-1.3.1; do
    find "$SRC/$d" \( -name config.sub -o -name configfsf.sub \) -print | while read -r p; do
        python3 - "$p" <<'PY'
import pathlib, sys
p = pathlib.Path(sys.argv[1])
t = p.read_text(errors='ignore')
if 'csos*' in t:
    raise SystemExit(0)
if 'cygwin*' not in t:
    print('warning: no cygwin pattern in', p)
    raise SystemExit(0)
t = t.replace('cygwin*', 'csos* | cygwin*', 1)
p.write_text(t)
PY
    done
done

if [ ! -f "$SRC/gmp-build/Makefile" ]; then
    rm -rf "$SRC/gmp-build"
    mkdir -p "$SRC/gmp-build"
    cd "$SRC/gmp-build"
    "$SRC/gmp-6.2.1/configure" \
        --build=x86_64-pc-linux-gnu --host=x86_64-csos \
        --prefix=/usr --disable-shared --enable-static --disable-assembly \
        --disable-fft --disable-cxx \
        CC="$CC" AR="$AR" RANLIB="$RANLIB" NM="$NM" \
        CFLAGS="$CFLAGS" CC_FOR_BUILD="$CC_FOR_BUILD"
fi
cd "$SRC/gmp-build"
make -j"$(nproc)"
make DESTDIR="$SYSROOT" install
rm -f "$SYSROOT/usr/lib"/*.la

if [ ! -f "$SRC/mpfr-build/Makefile" ]; then
    rm -rf "$SRC/mpfr-build"
    mkdir -p "$SRC/mpfr-build"
    cd "$SRC/mpfr-build"
    "$SRC/mpfr-4.2.1/configure" \
        --build=x86_64-pc-linux-gnu --host=x86_64-csos \
        --prefix=/usr --disable-shared --enable-static \
        --with-gmp="$SYSROOT/usr" \
        CC="$CC" AR="$AR" RANLIB="$RANLIB" NM="$NM" \
        CFLAGS="$CFLAGS" CC_FOR_BUILD="$CC_FOR_BUILD"
fi
cd "$SRC/mpfr-build"
make -j"$(nproc)"
make DESTDIR="$SYSROOT" install
rm -f "$SYSROOT/usr/lib"/*.la

if [ ! -f "$SRC/mpc-build/Makefile" ]; then
    rm -rf "$SRC/mpc-build"
    mkdir -p "$SRC/mpc-build"
    cd "$SRC/mpc-build"
    "$SRC/mpc-1.3.1/configure" \
        --build=x86_64-pc-linux-gnu --host=x86_64-csos \
        --prefix=/usr --disable-shared --enable-static \
        --with-gmp="$SYSROOT/usr" --with-mpfr="$SYSROOT/usr" \
        CC="$CC" AR="$AR" RANLIB="$RANLIB" NM="$NM" \
        CFLAGS="$CFLAGS" CC_FOR_BUILD="$CC_FOR_BUILD"
fi
cd "$SRC/mpc-build"
make -j"$(nproc)"
make DESTDIR="$SYSROOT" install
rm -f "$SYSROOT/usr/lib"/*.la
echo "Installed GMP/MPFR/MPC for x86_64-csos into $SYSROOT/usr"
