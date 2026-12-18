#!/bin/bash
# Build GNU Binutils 2.42 gas (as) for CSOS using the Cygwin-hosted
# x86_64-elf toolchain and build/sysroot.
#
# Prerequisite: binutils-2.42.tar.xz under build/toolchain/.
set -e
export PATH="/usr/bin:/bin:$PATH"
# CSOS has no TLS runtime (FS base), so make every sub-configure use plain
# globals for Binutils TLS variables.
export ac_cv_tls=none

ROOT="$(cd "$(dirname "$0")/.." && pwd -P)"
TC="$ROOT/build/toolchain"
VER=2.42
SRC="$TC/binutils-$VER"
OBJ="$TC/binutils-build"
TARBALL="$TC/binutils-$VER.tar.xz"

mkdir -p "$TC"
chmod +x "$ROOT"/tools/x86_64-csos-cc \
         "$ROOT"/tools/x86_64-csos-ar \
         "$ROOT"/tools/x86_64-csos-ranlib \
         "$ROOT"/tools/x86_64-csos-nm

if [ ! -d "$SRC" ]; then
    if [ ! -f "$TARBALL" ]; then
        echo "missing $TARBALL" >&2
        echo "download binutils-$VER.tar.xz and extract it under $TC" >&2
        exit 1
    fi
    tar -xJf "$TARBALL" -C "$TC"
fi

# Teach Binutils about x86_64-csos.  Idempotent.
python3 - "$SRC" <<'PY'
import pathlib
import sys

src = pathlib.Path(sys.argv[1])

def replace_once(rel, old, new):
    path = src / rel
    with path.open("r", encoding="utf-8") as f:
        text = f.read()
    if new in text:
        return
    if old not in text:
        raise SystemExit("pattern not found in %s" % rel)
    with path.open("w", encoding="utf-8") as f:
        f.write(text.replace(old, new, 1))

replace_once(
    "config.sub",
    "\t     | cygwin* | msys* | moss* | proelf* | rtems* \\\n",
    "\t     | csos* | cygwin* | msys* | moss* | proelf* | rtems* \\\n",
)
replace_once(
    "bfd/config.bfd",
    "  x86_64-*-elf* | x86_64-*-rtems* | x86_64-*-fuchsia | x86_64-*-genode*)\n",
    "  x86_64-*-elf* | x86_64-*-rtems* | x86_64-*-fuchsia | x86_64-*-genode* | x86_64-*-csos*)\n",
)
replace_once(
    "gas/configure.tgt",
    "  i386-*-elfiamcu)\t\t\tfmt=elf arch=iamcu ;;\n",
    "  i386-*-csos*)\t\t\t\tfmt=elf ;;\n  i386-*-elfiamcu)\t\t\tfmt=elf arch=iamcu ;;\n",
)
replace_once(
    "ld/configure.tgt",
    "x86_64-*-elf* | x86_64-*-rtems* | x86_64-*-fuchsia* | x86_64-*-genode*)\n",
    "x86_64-*-elf* | x86_64-*-rtems* | x86_64-*-fuchsia* | x86_64-*-genode* | x86_64-*-csos*)\n",
)
PY

if [ ! -f "$OBJ/Makefile" ]; then
    mkdir -p "$OBJ"
    cd "$OBJ"
    # CSOS has no TLS runtime (FS base), so force BFD to use plain globals.
    CFLAGS="-g -O0 -DTLS=" \
    "$SRC/configure" \
        --build=x86_64-pc-cygwin \
        --host=x86_64-csos \
        --target=x86_64-csos \
        --prefix=/usr \
        --disable-nls \
        --disable-werror \
        --disable-shared \
        --disable-gdb \
        --disable-gdbserver \
        --disable-sim \
        --disable-gold \
        --disable-gprof \
        --disable-gprofng \
        --disable-readline \
        --disable-libdecnumber \
        --without-zlib \
        CC="$ROOT/tools/x86_64-csos-cc" \
        CC_FOR_BUILD=/usr/bin/gcc \
        AR="$ROOT/tools/x86_64-csos-ar" \
        RANLIB="$ROOT/tools/x86_64-csos-ranlib" \
        NM="$ROOT/tools/x86_64-csos-nm" \
        CFLAGS="-g -O0 -DTLS="
fi

cd "$OBJ"
make -j8 all-gas all-ld all-binutils \
    MAKEINFO=true TEXI2DVI=true TEXI2PDF=true TEXI2HTML=true INSTALL_INFO=true

echo "Built: $OBJ/gas/as-new $OBJ/ld/ld-new $OBJ/binutils/ar $OBJ/binutils/nm-new"
