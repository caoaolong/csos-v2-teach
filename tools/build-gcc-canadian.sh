#!/bin/bash
# Build a CSOS-hosted native GCC 13.2 (build=x86_64-pc-linux-gnu,
# host=x86_64-csos, target=x86_64-csos).
#
# Prerequisites (run inside WSL Ubuntu csos-build):
#   1. tools/build-gcc-linux.sh  (extracts/patches /root/gcc-13.2.0 and builds
#      Linux-hosted x86_64-csos-gcc / x86_64-csos-g++ in /opt/csos)
#   2. make sysroot on the host (build/sysroot C/C++ headers and runtime)
#   3. tools/build-gcc-deps-csos.sh (GMP/MPFR/MPC target libraries in sysroot)
set -e
ROOT="${CSOS_ROOT:-$(cd "$(dirname "$0")/.." && pwd -P)}"
SRC="${CSOS_GCC_SRC:-/root/gcc-13.2.0}"
BUILD="${CSOS_CANADIAN_BUILD:-/root/csos-gcc-canadian-build}"
STAGE="${CSOS_CANADIAN_STAGE:-/root/csos-gcc-install}"
SYSROOT="$ROOT/build/sysroot"
CROSS="${CSOS_CROSS_BIN:-/opt/csos/bin}"

if [ ! -f "$SRC/configure" ]; then
    echo "missing patched GCC source $SRC; run tools/build-gcc-linux.sh first" >&2
    exit 1
fi
if [ ! -x "$CROSS/x86_64-csos-g++" ]; then
    echo "missing $CROSS/x86_64-csos-g++; run tools/build-gcc-linux.sh first" >&2
    exit 1
fi
for f in "$SYSROOT/usr/lib/libstdc++.a" "$SYSROOT/usr/lib/libm.a" \
         "$SYSROOT/usr/lib/libgmp.a" "$SYSROOT/usr/lib/libmpfr.a" \
         "$SYSROOT/usr/lib/libmpc.a" "$SYSROOT/usr/include/gmp.h" \
         "$SYSROOT/usr/include/mpfr.h" "$SYSROOT/usr/include/mpc.h"; do
    if [ ! -f "$f" ]; then
        echo "missing $f; run 'make sysroot' and tools/build-gcc-deps-csos.sh first" >&2
        exit 1
    fi
done

mkdir -p "$BUILD"
cd "$BUILD"
if [ ! -f Makefile ]; then
    export ac_cv_c_bigendian=no
    "$SRC/configure" \
        --build=x86_64-pc-linux-gnu \
        --host=x86_64-csos \
        --target=x86_64-csos \
        --prefix=/usr \
        --with-sysroot=/ \
        --with-build-sysroot="$SYSROOT" \
        --with-as=/usr/bin/as \
        --with-ld=/usr/bin/ld \
        --enable-languages=c \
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
        --disable-fixincludes \
        --disable-werror \
        CC="$CROSS/x86_64-csos-gcc" \
        CXX="$CROSS/x86_64-csos-g++" \
        AR="$CROSS/x86_64-csos-ar" \
        RANLIB="$CROSS/x86_64-csos-ranlib" \
        NM="$CROSS/x86_64-csos-nm" \
        CC_FOR_BUILD=/usr/bin/gcc \
        CXX_FOR_BUILD=/usr/bin/g++ \
        AR_FOR_BUILD=/usr/bin/ar \
        RANLIB_FOR_BUILD=/usr/bin/ranlib \
        NM_FOR_BUILD=/usr/bin/nm \
        CC_FOR_TARGET="$CROSS/x86_64-csos-gcc" \
        CXX_FOR_TARGET="$CROSS/x86_64-csos-g++" \
        AR_FOR_TARGET="$CROSS/x86_64-csos-ar" \
        RANLIB_FOR_TARGET="$CROSS/x86_64-csos-ranlib" \
        NM_FOR_TARGET="$CROSS/x86_64-csos-nm" \
        CFLAGS="-g -O0" \
        CXXFLAGS="-g -O0"
fi

if [ "${1:-}" = configure ]; then
    echo "Configured: $BUILD"
    exit 0
fi

make -j"$(nproc)" all-gcc all-target-libgcc
rm -rf "$STAGE"
make install-gcc install-target-libgcc DESTDIR="$STAGE"
echo "Installed CSOS-hosted GCC into: $STAGE"
echo "  driver : $STAGE/usr/bin/gcc"
echo "  cc1    : $STAGE/usr/libexec/gcc/x86_64-csos/13.2.0/cc1"
