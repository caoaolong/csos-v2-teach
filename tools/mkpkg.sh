#!/bin/sh
# mkpkg.sh - publish a compiled CSOS program or toolchain tree into packages/.
#
# usage: tools/mkpkg.sh <name> <version> <elf-or-dir> <target-path> <description>
#
# Single-file package (elf):
#   target-path is the absolute install path, e.g. /bin/sqlite3
#
# Tree package (directory), target-path must be "/":
#   every file under the directory is installed at "/<relative-path>".
#   An optional <dir>/.links file (not copied into the repository) lists
#   extra symlinks, one per line: "<absolute-link-path> <link-target>".
#
# Layout produced:
#   packages/<name>/<version>/<name>.elf          single-file payload
#   packages/<name>/<version>/files/...           tree payload
#   packages/<name>/<version>/meta                metadata stanza
#   packages/index                                index of all packages
set -eu

if [ "$#" -ne 5 ]; then
    echo "usage: $0 <name> <version> <elf-or-dir> <target-path> <description>" >&2
    exit 1
fi

NAME="$1"
VERSION="$2"
SRC="$3"
TARGET="$4"
DESC="$5"

case "$NAME" in
    ""|*[!A-Za-z0-9._+-]*)
        echo "mkpkg: invalid package name '$NAME'" >&2
        exit 1
        ;;
esac
case "$VERSION" in
    ""|*[!A-Za-z0-9._+-]*)
        echo "mkpkg: invalid version '$VERSION'" >&2
        exit 1
        ;;
esac
case "$TARGET" in
    /*) ;;
    *)
        echo "mkpkg: target path must be absolute: '$TARGET'" >&2
        exit 1
        ;;
esac
if [ ! -e "$SRC" ]; then
    echo "mkpkg: source not found: $SRC" >&2
    exit 1
fi

ROOT="$(cd "$(dirname "$0")/.." && pwd -P)"
PKGDIR="$ROOT/packages"
# Prefer Cygwin/POSIX find: Windows system32\find.exe has incompatible syntax.
if [ -x /usr/bin/find ]; then
    FIND=/usr/bin/find
else
    FIND=find
fi
if [ -x /usr/bin/sort ]; then
    SORT=/usr/bin/sort
else
    SORT=sort
fi
DEST_DIR="$PKGDIR/$NAME/$VERSION"
META="$DEST_DIR/meta"
mkdir -p "$DEST_DIR"

if [ -d "$SRC" ]; then
    if [ "$TARGET" != "/" ]; then
        echo "mkpkg: tree package target must be '/': '$TARGET'" >&2
        exit 1
    fi
    DEST_TREE="$DEST_DIR/files"
    rm -rf "$DEST_TREE"
    mkdir -p "$DEST_TREE"
    cp -R "$SRC/." "$DEST_TREE/"
    if [ -f "$DEST_TREE/.links" ]; then
        cp -f "$DEST_TREE/.links" "$DEST_DIR/.links"
        rm -f "$DEST_TREE/.links"
    fi
    {
        printf 'Package: %s\n' "$NAME"
        printf 'Version: %s\n' "$VERSION"
        printf 'Description: %s\n' "$DESC"
    } > "$META.tmp"
    COUNT=0
    TOTAL=0
    "$FIND" "$DEST_TREE" -type f | LC_ALL=C "$SORT" | tr -d '\r' | while IFS= read -r f; do
        rel="${f#"$DEST_TREE"/}"
        case "$rel" in
            .*|*/.*) continue ;;
        esac
        SIZE="$(wc -c < "$f" | tr -d ' \r\n')"
        SHA="$(sha256sum "$f" | awk '{print $1}')"
        case "$rel" in
            *.h|*.hpp|*.hh|*.inc|*.def|*.o|*.a|*.so|*.txt|*.md) MODE=644 ;;
            *)
                if [ -x "$f" ]; then MODE=755; else MODE=644; fi
                ;;
        esac
        printf 'File: %s/%s/files/%s /%s %s %s %s\n' \
            "$NAME" "$VERSION" "$rel" "$rel" "$SIZE" "$SHA" "$MODE" >> "$META.tmp"
    done
    if [ -f "$DEST_DIR/.links" ]; then
        while read -r linkpath linkto; do
            [ -n "$linkpath" ] || continue
            case "$linkpath" in
                \#*) continue ;;
            esac
            printf 'Link: %s %s\n' "$linkpath" "$linkto" >> "$META.tmp"
        done < "$DEST_DIR/.links"
        rm -f "$DEST_DIR/.links"
    fi
    mv -f "$META.tmp" "$META"
    COUNT="$(grep -c '^File:' "$META" || true)"
    TOTAL="$("$FIND" "$DEST_TREE" -type f | wc -l | tr -d ' \r\n')"
    echo "[mkpkg] published $NAME $VERSION -> packages/$NAME/$VERSION/files ($TOTAL files)"
else
    if [ ! -f "$SRC" ]; then
        echo "mkpkg: not a file or directory: $SRC" >&2
        exit 1
    fi
    rm -rf "$DEST_DIR/files" "$DEST_DIR/.links"
    DEST="$DEST_DIR/$NAME.elf"
    cp -f "$SRC" "$DEST"
    SIZE="$(wc -c < "$DEST" | tr -d ' \r\n')"
    SHA="$(sha256sum "$DEST" | awk '{print $1}')"
    REL="$NAME/$VERSION/$NAME.elf"
    {
        printf 'Package: %s\n' "$NAME"
        printf 'Version: %s\n' "$VERSION"
        printf 'Description: %s\n' "$DESC"
        printf 'Target: %s\n' "$TARGET"
        printf 'File: %s\n' "$REL"
        printf 'Size: %s\n' "$SIZE"
        printf 'SHA256: %s\n' "$SHA"
    } > "$META.tmp"
    mv -f "$META.tmp" "$META"
    echo "[mkpkg] published $NAME $VERSION -> packages/$REL ($SIZE bytes)"
    echo "[mkpkg] sha256 $SHA"
fi

# Rebuild packages/index from every packages/*/*/meta stanza (sorted by glob).
TMP="$PKGDIR/.index.tmp"
: > "$TMP"
for meta in "$PKGDIR"/*/*/meta; do
    [ -f "$meta" ] || continue
    cat "$meta" >> "$TMP"
    printf '\n' >> "$TMP"
done
mv -f "$TMP" "$PKGDIR/index"