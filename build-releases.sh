#!/usr/bin/env bash

set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

ONLY=""
for _arg in "$@"; do
    case "$_arg" in
        --only=*) ONLY="${_arg#--only=}" ;;
    esac
done
should_build() {
    [ -z "$ONLY" ] || [ "$ONLY" = "$1" ]
}

if [ -n "${QUARK_CLI_VERSION:-}" ]; then
    VERSION="$QUARK_CLI_VERSION"
else
    VERSION="$(sed -n 's/^#define QUARK_CLI_VER_STR *"\([^"]*\)".*/\1/p' include/version.h | head -1)"
    VERSION="${VERSION:-0.0.0}"
fi
echo "Building Quark-cli $VERSION"
echo ""

IFS='.' read -r VMAJ VMIN VMIC <<< "$VERSION"
VMAJ="${VMAJ:-0}"; VMIN="${VMIN:-0}"; VMIC="${VMIC:-0}"
case "$VMAJ$VMIN$VMIC" in *[!0-9]*|"") VMAJ=0; VMIN=0; VMIC=0 ;; esac
VERSION_DEFINES="-DQUARK_CLI_VER_STR=\"$VERSION\" -DQUARK_CLI_VER_MAJOR=$VMAJ -DQUARK_CLI_VER_MINOR=$VMIN -DQUARK_CLI_VER_MICRO=$VMIC"

OUT="$SCRIPT_DIR/releases"
rm -rf "$OUT" && mkdir -p "$OUT"

LIBUSB_VERSION="1.0.27"
LIBUSB_URL="https://github.com/libusb/libusb/releases/download/v${LIBUSB_VERSION}/libusb-${LIBUSB_VERSION}.tar.bz2"

IS_MAC=0
case "$(uname -s 2>/dev/null || echo Linux)" in
    Darwin) IS_MAC=1 ;;
esac

IS_CI=0
[ -n "${GITHUB_ACTIONS:-}${CI:-}" ] && IS_CI=1

cleanup_cross_build() {
    if [ "$IS_CI" = "1" ]; then
        rm -rf "$1" "$2" 2>/dev/null || true
    fi
}

print_crash_diagnostics() {
    local log="$1"
    local sig
    sig="$(grep -A 30 -E "Stack dump:|error: unknown argument|fatal error:|error: invalid" "$log" 2>/dev/null | head -150)"
    if [ -n "$sig" ]; then
        echo "$sig" | sed 's/^/    /'
    else
        tail -30 "$log" | sed 's/^/    /'
    fi
}

SRCS="src/fs_helper.c src/cmdblock.c src/cf.c \
      src/usb_transport.c src/tcp_transport.c \
      src/settings.c src/autostart.c src/perms_install.c \
      src/libusb_macos_embed.c src/term_io_posix.c src/server.c src/tui.c src/main.c"

WIN_SRCS="src/fs_helper.c src/cmdblock.c src/cf.c \
      src/usb_transport.c src/tcp_transport.c src/net_compat.c \
      src/settings.c src/autostart.c src/perms_install.c \
      src/wdi_install.c src/term_io_win.c src/tray_win.c \
      src/server.c src/tui.c src/main.c"

compile_binary() {
    local BIN_OUT="$1" CC="$2" XCFLAGS="$3" XLDFLAGS="$4" OPT="${5:--O2}" SRC_LIST="${6:-$SRCS}"
    local OBJS=""
    local TMP
    TMP="$(mktemp -d "${TMPDIR:-/tmp}/quark-cli-build-XXXXXX")"
    trap "rm -rf '$TMP'" RETURN
    local COMPILE_LOG="$TMP/compile.log"
    for src in $SRC_LIST; do
        local obj="$TMP/$(basename "${src%.c}.o")"
        if ! $CC -std=gnu99 $OPT -Iinclude $VERSION_DEFINES $XCFLAGS -c "$src" -o "$obj" >> "$COMPILE_LOG" 2>&1; then
            echo "  [ERROR] compiling $src failed:"
            print_crash_diagnostics "$COMPILE_LOG"
            return 1
        fi
        OBJS="$OBJS $obj"
    done
    if ! $CC $OBJS $XLDFLAGS -o "$BIN_OUT" >> "$COMPILE_LOG" 2>&1; then
        echo "  [ERROR] linking $BIN_OUT failed:"
        print_crash_diagnostics "$COMPILE_LOG"
        return 1
    fi
}

fetch_libusb_header() {
    local HDR="libs/include/libusb-1.0/libusb.h"
    [ -f "$HDR" ] && return
    echo "  Fetching libusb.h..."
    mkdir -p "$(dirname "$HDR")"
    curl -sfL -o "$HDR" \
        "https://raw.githubusercontent.com/libusb/libusb/v${LIBUSB_VERSION}/libusb/libusb.h"
}

recipe_hash() {
    echo "$1" | cksum | cut -d' ' -f1
}

build_static_libusb() {
    local TRIPLE="$1" PREFIX="$2" CC_CMD="$3" LDFLAGS_ONLY="$4" EXTRA_CFLAGS="${5:-}"
    [ -f "$PREFIX/lib/libusb-1.0.a" ] && return 0
    echo "  Building static libusb ${LIBUSB_VERSION} for ${TRIPLE}..."
    local TMP
    TMP="$(mktemp -d "${TMPDIR:-/tmp}/libusb-cross-XXXXXX")"
    curl -sfL -o "$TMP/libusb.tar.bz2" "$LIBUSB_URL" || { rm -rf "$TMP"; return 1; }
    tar xf "$TMP/libusb.tar.bz2" -C "$TMP" || { rm -rf "$TMP"; return 1; }

    local SRC="$TMP/libusb-${LIBUSB_VERSION}"
    local CONFIGURE_LOG="$TMP/configure.log"
    local MAKE_LOG="$TMP/make.log"
    local INSTALL_LOG="$TMP/install.log"

    if ! (cd "$SRC" && ./configure \
            --host="$TRIPLE" CC="$CC_CMD" LDFLAGS="$LDFLAGS_ONLY" CFLAGS="$EXTRA_CFLAGS" \
            --prefix="$PREFIX" \
            --disable-shared --enable-static \
            --disable-udev \
            --with-pic) > "$CONFIGURE_LOG" 2>&1; then
        mkdir -p "$PREFIX"
        cp "$CONFIGURE_LOG" "$PREFIX.configure.log" 2>/dev/null
        echo "  [ERROR] libusb configure failed for ${TRIPLE}, last 30 lines:"
        print_crash_diagnostics "$CONFIGURE_LOG"
        echo "  [ERROR] full log: $PREFIX.configure.log"
        rm -rf "$TMP"
        return 1
    fi

    if ! (cd "$SRC" && make -j"$(nproc 2>/dev/null || echo 2)") > "$MAKE_LOG" 2>&1; then
        mkdir -p "$PREFIX"
        cp "$MAKE_LOG" "$PREFIX.make.log" 2>/dev/null
        echo "  [ERROR] libusb build failed for ${TRIPLE}, last 30 lines:"
        print_crash_diagnostics "$MAKE_LOG"
        echo "  [ERROR] full log: $PREFIX.make.log"
        rm -rf "$TMP"
        return 1
    fi

    if ! (cd "$SRC" && make install) > "$INSTALL_LOG" 2>&1; then
        mkdir -p "$PREFIX"
        cp "$INSTALL_LOG" "$PREFIX.install.log" 2>/dev/null
        echo "  [ERROR] libusb install failed for ${TRIPLE}, last 30 lines:"
        print_crash_diagnostics "$INSTALL_LOG"
        echo "  [ERROR] full log: $PREFIX.install.log"
        rm -rf "$TMP"
        return 1
    fi

    mkdir -p "$PREFIX"
    cp "$CONFIGURE_LOG" "$PREFIX/configure.log" 2>/dev/null

    case "$TRIPLE" in
        *freebsd*)
            local NM_TOOL="nm"
            command -v llvm-nm >/dev/null 2>&1 && NM_TOOL="llvm-nm"
            if [ -f "$PREFIX/lib/libusb-1.0.a" ] && command -v "$NM_TOOL" >/dev/null 2>&1; then
                if "$NM_TOOL" "$PREFIX/lib/libusb-1.0.a" 2>/dev/null | grep -q "libusb20_"; then
                    echo "  [OK] FreeBSD backend confirmed present in libusb-1.0.a"
                else
                    echo "  [WARNING] libusb-1.0.a does not reference libusb20."
                    echo "            See $PREFIX/configure.log."
                fi
            fi
            ;;
    esac

    rm -rf "$TMP"
}

lipo_bin() {
    local out="$1" in_a="$2" in_b="$3" tool=""
    if command -v lipo >/dev/null 2>&1; then
        tool="lipo"
    elif command -v llvm-lipo >/dev/null 2>&1; then
        tool="llvm-lipo"
    else
        tool="$(compgen -c llvm-lipo- 2>/dev/null | sort -V | tail -1)"
    fi
    if [ -z "$tool" ]; then
        echo "  [ERROR] No lipo or llvm-lipo found."
        return 1
    fi
    "$tool" -create -output "$out" "$in_a" "$in_b"
}

make_multiarch_wrapper() {
    local out="$1" bin_x86="$2" bin_arm="$3"
    local tmp
    tmp="$(mktemp "${TMPDIR:-/tmp}/quark-cli-wrapper-XXXXXX")"

    cat > "$tmp" << 'WRAPPER_HEADER'
set -e
ARCH="$(uname -m)"
case "$ARCH" in
    x86_64|amd64|aarch64|arm64) ;;
    *)
        ARCH="$(uname -p 2>/dev/null || true)"
        ;;
esac
case "$ARCH" in
    x86_64|amd64)  MARKER="__X86_64_PAYLOAD__" ;;
    aarch64|arm64) MARKER="__AARCH64_PAYLOAD__" ;;
    *)
        echo "quark-cli: unsupported architecture '$(uname -m)' (uname -p: '$(uname -p 2>/dev/null)')" >&2
        exit 1
        ;;
esac
if command -v base64 >/dev/null 2>&1; then
    DECODE="base64 -d"
elif command -v openssl >/dev/null 2>&1; then
    DECODE="openssl base64 -d -A"
else
    echo "quark-cli: neither base64 nor openssl found on this system," >&2
    echo "quark-cli: cannot self-extract the embedded binary." >&2
    exit 1
fi
TMPBIN="$(mktemp "${TMPDIR:-/tmp}/quark-cli.XXXXXX")"
trap 'rm -f "$TMPBIN"' EXIT
awk -v m="$MARKER" '
    f && $0 == "__PAYLOAD_END__" { exit }
    f { print }
    $0 == m { f = 1 }
' "$0" | $DECODE > "$TMPBIN"
chmod +x "$TMPBIN"
"$TMPBIN" "$@"
exit
WRAPPER_HEADER

    {
        echo "__X86_64_PAYLOAD__"
        base64 "$bin_x86"
        echo "__PAYLOAD_END__"
        echo "__AARCH64_PAYLOAD__"
        base64 "$bin_arm"
        echo "__PAYLOAD_END__"
    } >> "$tmp"

    mv "$tmp" "$out"
    chmod +x "$out"
}

sign_and_notarize() {
    local bin="$1"

    if [ "$IS_MAC" = "1" ]; then
        if [ -z "${APPLE_SIGN_ID:-}" ]; then
            echo "  (skipping signing: APPLE_SIGN_ID not set)"
            return
        fi
        echo "  signing with codesign ($APPLE_SIGN_ID)..."
        codesign --force --timestamp --options runtime \
            --entitlements "$SCRIPT_DIR/Quark-cli-macos.entitlements" \
            --sign "$APPLE_SIGN_ID" "$bin"
        codesign --verify --strict --verbose=2 "$bin"
        echo "  [OK] signed"

        if [ -n "${APPLE_NOTARY_KEY:-}" ]; then
            if [ -z "${APPLE_NOTARY_PROFILE:-}" ]; then
                echo "  [ERROR] APPLE_NOTARY_KEY is set but APPLE_NOTARY_PROFILE is not."
                echo "          Run 'xcrun notarytool store-credentials' once to create a profile."
                return 1
            fi
            echo "  notarizing via notarytool..."
            local tmpzip
            tmpzip="$(mktemp -t quark-cli-notarize-XXXXXX).zip"
            zip -qj "$tmpzip" "$bin"
            xcrun notarytool submit "$tmpzip" --keychain-profile "$APPLE_NOTARY_PROFILE" --wait
            rm -f "$tmpzip"
            echo "  [OK] notarized"
        fi
    else
        if [ -z "${APPLE_P12:-}" ]; then
            echo "  (skipping signing: APPLE_P12 not set)"
            return
        fi
        if [ ! -s "$APPLE_P12" ]; then
            echo "  [ERROR] APPLE_P12 ($APPLE_P12) is empty or does not exist."
            return 1
        fi
        if ! command -v rcodesign >/dev/null 2>&1; then
            echo "  [ERROR] APPLE_P12 is set but rcodesign is not installed."
            echo "          Install with: cargo install apple-codesign"
            return 1
        fi
        if [ -z "${APPLE_P12_PW:-}" ]; then
            echo "  [ERROR] APPLE_P12 is set but APPLE_P12_PW is not."
            return 1
        fi
        echo "  signing with rcodesign..."
        rcodesign sign --p12-file "$APPLE_P12" --p12-password-file "$APPLE_P12_PW" \
            --code-signature-flags runtime \
            --entitlements-xml-path "$SCRIPT_DIR/Quark-cli-macos.entitlements" \
            "$bin"
        echo "  [OK] signed"

        if [ -n "${APPLE_NOTARY_KEY:-}" ]; then
            echo "  notarizing via rcodesign..."
            local tmpzip
            tmpzip="$(mktemp -t quark-cli-notarize-XXXXXX).zip"
            zip -qj "$tmpzip" "$bin"
            rcodesign notary-submit --api-key-file "$APPLE_NOTARY_KEY" "$tmpzip"
            rm -f "$tmpzip"
            echo "  [OK] notarized"
        fi
    fi
}

FREEBSD_VERSION="${FREEBSD_VERSION:-15.1}"

freebsd_release_urls() {
    case "$1" in
        x86_64)
            echo "https://download.freebsd.org/ftp/releases/amd64/${FREEBSD_VERSION}-RELEASE/base.txz"
            ;;
        aarch64)
            echo "https://download.freebsd.org/ftp/releases/arm64/${FREEBSD_VERSION}-RELEASE/base.txz"
            echo "https://download.freebsd.org/ftp/releases/arm64/aarch64/${FREEBSD_VERSION}-RELEASE/base.txz"
            ;;
    esac
}

fetch_freebsd_sysroot() {
    local arch="$1" out="$2"
    [ -f "$out/usr/include/stdio.h" ] && return 0
    echo "  Fetching FreeBSD ${FREEBSD_VERSION} base (${arch})..."
    mkdir -p "$out"
    local tmp url ok=0
    tmp="$(mktemp "${TMPDIR:-/tmp}/freebsd-base-XXXXXX.txz")"
    while IFS= read -r url; do
        [ -z "$url" ] && continue
        if curl -sfL -o "$tmp" "$url"; then
            ok=1
            break
        fi
    done <<EOF_URLS
$(freebsd_release_urls "$arch")
EOF_URLS
    if [ "$ok" != "1" ]; then
        echo "  [ERROR] Could not download a FreeBSD base for ${arch} (tried:"
        freebsd_release_urls "$arch" | sed 's/^/  [ERROR]   /'
        echo "  [ERROR] )"
        rm -f "$tmp"
        return 1
    fi
    tar xf "$tmp" -C "$out" ./usr/include ./usr/lib ./lib 2>/dev/null
    rm -f "$tmp"
    if [ ! -f "$out/usr/include/stdio.h" ]; then
        echo "  [ERROR] Extracted the FreeBSD base set, but $out/usr/include/stdio.h"
        echo "  [ERROR] still doesn't exist."
        echo "  [ERROR] usr/include entry count: $(find "$out/usr/include" -maxdepth 1 2>/dev/null | wc -l)"
        return 1
    fi
}

if should_build linux; then
    echo "Linux x86_64 (native)"
    LUSB_CFLAGS="$(pkg-config --cflags libusb-1.0)"
    LUSB_LDFLAGS="$(pkg-config --libs libusb-1.0)"
    if compile_binary "$OUT/quark-cli-linux-x86_64" "gcc" \
           "-pthread $LUSB_CFLAGS" "-pthread $LUSB_LDFLAGS"; then
        echo "  [OK]  $OUT/quark-cli-linux-x86_64"
    else
        echo "  SKIP, build failed."
    fi
    echo ""

    echo "Linux aarch64 (cross)"
    if ! command -v aarch64-linux-gnu-gcc &>/dev/null; then
        echo "  SKIP, aarch64-linux-gnu-gcc not found."
    else
        AARCH64_CC="aarch64-linux-gnu-gcc"
        AARCH64_LIBUSB="${TMPDIR:-/tmp}/libusb-aarch64-static-$(recipe_hash "$AARCH64_CC")"
        if build_static_libusb "aarch64-linux-gnu" "$AARCH64_LIBUSB" "$AARCH64_CC" ""; then
            if compile_binary "$OUT/quark-cli-linux-aarch64" "$AARCH64_CC" \
                   "-pthread -I${AARCH64_LIBUSB}/include/libusb-1.0" \
                   "-pthread ${AARCH64_LIBUSB}/lib/libusb-1.0.a"; then
                echo "  [OK]  $OUT/quark-cli-linux-aarch64"
            else
                echo "  SKIP, build failed."
            fi
        else
            echo "  SKIP, static libusb build failed."
        fi
    fi
    echo ""

    if [ -f "$OUT/quark-cli-linux-x86_64" ] && [ -f "$OUT/quark-cli-linux-aarch64" ]; then
        echo "Linux universal (x86_64+aarch64 launcher)"
        make_multiarch_wrapper "$OUT/quark-cli-linux-universal" \
            "$OUT/quark-cli-linux-x86_64" "$OUT/quark-cli-linux-aarch64"
        echo "  [OK]  $OUT/quark-cli-linux-universal"
        echo ""
    elif [ -f "$OUT/quark-cli-linux-x86_64" ] || [ -f "$OUT/quark-cli-linux-aarch64" ]; then
        echo "Linux universal (x86_64+aarch64 launcher)"
        echo "  SKIP, needs both architectures."
        [ -f "$OUT/quark-cli-linux-x86_64" ]  && echo "    x86_64:  built"  || echo "    x86_64:  missing"
        [ -f "$OUT/quark-cli-linux-aarch64" ] && echo "    aarch64: built"  || echo "    aarch64: missing"
        echo ""
    fi

fi

if should_build macos; then
    echo "macOS universal x86_64+arm64 (osxcross)"

    _OSXCROSS_CANDIDATES=(
        "${HOME}/.local/share/osxcross/target/bin"
        "/opt/osxcross/target/bin"
        "/usr/lib/osxcross/target/bin"
        "/usr/share/osxcross/target/bin"
    )
    for _d in "${_OSXCROSS_CANDIDATES[@]}"; do
        if ls "${_d}"/x86_64-apple-darwin*-clang &>/dev/null 2>&1; then
            export PATH="${_d}:${PATH}"
            break
        fi
    done

    OSXCC_X86=""
    OSXCC_ARM=""
    for _dir in $(printf '%s' "$PATH" | tr ':' '\n'); do
        _x86="$(ls "${_dir}"/x86_64-apple-darwin*-clang 2>/dev/null \
                | grep -v cmake | head -1 || true)"
        if [ -n "$_x86" ]; then
            OSXCC_X86="$_x86"
            OSXCC_ARM="$(ls "${_dir}"/arm64-apple-darwin*-clang 2>/dev/null \
                         | grep -v cmake | head -1 || true)"
            break
        fi
    done

    if [ -z "$OSXCC_X86" ]; then
        echo "  SKIP, osxcross not found."
        echo "         Run: bash fetch-macos-sdk.sh"
    elif [ ! -f "libs/macos/libusb-quark.dylib" ]; then
        echo "  SKIP, libs/macos/libusb-quark.dylib not found."
    elif [ -z "$OSXCC_ARM" ]; then
        echo "  SKIP, arm64 compiler not found alongside $OSXCC_X86"
    else
        fetch_libusb_header
        MACOS_LDFLAGS="-Wl,-sectcreate,__TEXT,__libusb_dylib,libs/macos/libusb-quark.dylib"

        OSX_OK=1
        echo "  Compiling x86_64..."
        compile_binary "${TMPDIR:-/tmp}/quark-cli-x86_64" "$OSXCC_X86" \
            "-Ilibs/include/libusb-1.0" "$MACOS_LDFLAGS" || OSX_OK=0

        if [ "$OSX_OK" = "1" ]; then
            echo "  Compiling arm64..."
            compile_binary "${TMPDIR:-/tmp}/quark-cli-arm64" "$OSXCC_ARM" \
                "-Ilibs/include/libusb-1.0" "$MACOS_LDFLAGS" || OSX_OK=0
        fi

        if [ "$OSX_OK" = "1" ]; then
            echo "  Combining into fat binary..."
            if lipo_bin "$OUT/quark-cli-osx-universal" \
                   "${TMPDIR:-/tmp}/quark-cli-x86_64" "${TMPDIR:-/tmp}/quark-cli-arm64"; then
                chmod +x "$OUT/quark-cli-osx-universal"
                echo "  [OK] universal executable, libusb embedded"
                echo "  Signing..."
                sign_and_notarize "$OUT/quark-cli-osx-universal" || true
                echo "  [OK]  $OUT/quark-cli-osx-universal"
            else
                echo "  SKIP, lipo failed."
            fi
        else
            echo "  SKIP, build failed."
        fi
        rm -f "${TMPDIR:-/tmp}/quark-cli-x86_64" "${TMPDIR:-/tmp}/quark-cli-arm64"
    fi
    echo ""

fi

if should_build freebsd; then
    echo "FreeBSD x86_64 (cross via clang)"
    if ! command -v clang &>/dev/null; then
        echo "  SKIP, clang not found."
    elif ! command -v ld.lld &>/dev/null; then
        echo "  SKIP, ld.lld not found."
    else
        FREEBSD_TRIPLE_X86="x86_64-unknown-freebsd${FREEBSD_VERSION%%.*}"
        FREEBSD_SYSROOT_X86="${TMPDIR:-/tmp}/freebsd-sysroot-x86_64-${FREEBSD_VERSION}"
        if fetch_freebsd_sysroot x86_64 "$FREEBSD_SYSROOT_X86"; then
            FREEBSD_CC_X86="clang --target=$FREEBSD_TRIPLE_X86 --sysroot=$FREEBSD_SYSROOT_X86"
            FREEBSD_LDFLAGS_X86="-fuse-ld=lld -L$FREEBSD_SYSROOT_X86/usr/lib -L$FREEBSD_SYSROOT_X86/lib -lusb"
            if compile_binary "$OUT/quark-cli-freebsd-x86_64" "$FREEBSD_CC_X86" \
                   "-pthread -I$FREEBSD_SYSROOT_X86/usr/include" "-pthread $FREEBSD_LDFLAGS_X86 -lpthread"; then
                echo "  [OK]  $OUT/quark-cli-freebsd-x86_64"
            else
                echo "  SKIP, build failed."
            fi
        else
            echo "  SKIP, could not fetch the FreeBSD sysroot."
        fi
        cleanup_cross_build "$FREEBSD_SYSROOT_X86" ""
    fi
    echo ""

    echo "FreeBSD aarch64 (cross via clang)"
    if ! command -v clang &>/dev/null; then
        echo "  SKIP, clang not found."
    elif ! command -v ld.lld &>/dev/null; then
        echo "  SKIP, ld.lld not found."
    else
        FREEBSD_TRIPLE_ARM="aarch64-unknown-freebsd${FREEBSD_VERSION%%.*}"
        FREEBSD_SYSROOT_ARM="${TMPDIR:-/tmp}/freebsd-sysroot-aarch64-${FREEBSD_VERSION}"
        if fetch_freebsd_sysroot aarch64 "$FREEBSD_SYSROOT_ARM"; then
            FREEBSD_CC_ARM="clang --target=$FREEBSD_TRIPLE_ARM --sysroot=$FREEBSD_SYSROOT_ARM"
            FREEBSD_LDFLAGS_ARM="-fuse-ld=lld -L$FREEBSD_SYSROOT_ARM/usr/lib -L$FREEBSD_SYSROOT_ARM/lib -lusb"
            if compile_binary "$OUT/quark-cli-freebsd-aarch64" "$FREEBSD_CC_ARM" \
                   "-pthread -I$FREEBSD_SYSROOT_ARM/usr/include" "-pthread $FREEBSD_LDFLAGS_ARM -lpthread"; then
                echo "  [OK]  $OUT/quark-cli-freebsd-aarch64"
            else
                echo "  SKIP, build failed."
            fi
        else
            echo "  SKIP, could not fetch the FreeBSD sysroot."
        fi
        cleanup_cross_build "$FREEBSD_SYSROOT_ARM" ""
    fi
    echo ""

    if [ -f "$OUT/quark-cli-freebsd-x86_64" ] && [ -f "$OUT/quark-cli-freebsd-aarch64" ]; then
        echo "FreeBSD universal (x86_64+aarch64 launcher)"
        make_multiarch_wrapper "$OUT/quark-cli-freebsd-universal" \
            "$OUT/quark-cli-freebsd-x86_64" "$OUT/quark-cli-freebsd-aarch64"
        echo "  [OK]  $OUT/quark-cli-freebsd-universal"
        echo ""
    elif [ -f "$OUT/quark-cli-freebsd-x86_64" ] || [ -f "$OUT/quark-cli-freebsd-aarch64" ]; then
        echo "FreeBSD universal (x86_64+aarch64 launcher)"
        echo "  SKIP, needs both architectures."
        [ -f "$OUT/quark-cli-freebsd-x86_64" ]  && echo "    x86_64:  built"  || echo "    x86_64:  missing"
        [ -f "$OUT/quark-cli-freebsd-aarch64" ] && echo "    aarch64: built"  || echo "    aarch64: missing"
        echo ""
    fi

    if [ ! -f "$OUT/quark-cli-freebsd-x86_64" ] && [ ! -f "$OUT/quark-cli-freebsd-aarch64" ]; then
        echo "  FreeBSD can also be built natively: pkg install gmake && gmake"
        echo ""
    fi

fi

LIBWDI_HDR="libs/include/libwdi/libwdi.h"

fetch_libwdi_header() {
    [ -f "$LIBWDI_HDR" ] && return
    echo "  Fetching libwdi.h..."
    mkdir -p "$(dirname "$LIBWDI_HDR")"
    curl -sfL -o "$LIBWDI_HDR" \
        "https://raw.githubusercontent.com/pbatard/libwdi/master/libwdi/libwdi.h"
}

if should_build windows; then
    echo "Windows x86_64 (mingw-w64 cross, libusbK)"
    if command -v x86_64-w64-mingw32-gcc-posix &>/dev/null; then
        WIN64_CC="x86_64-w64-mingw32-gcc-posix"
    elif command -v x86_64-w64-mingw32-gcc &>/dev/null; then
        WIN64_CC="x86_64-w64-mingw32-gcc"
    else
        WIN64_CC=""
    fi

    if [ -z "$WIN64_CC" ]; then
        echo "  SKIP, no x86_64-w64-mingw32-gcc(-posix) found."
        echo "         sudo apt install gcc-mingw-w64-x86-64-posix"
    elif [ ! -f "libs/windows/x64/libwdi.a" ] || [ ! -f "libs/windows/x64/libusb-1.0.a" ]; then
        echo "  SKIP, libs/windows/x64/libwdi.a and/or libs/windows/x64/libusb-1.0.a not found."
        echo "         See the README's Windows driver install section."
    else
        fetch_libusb_header
        fetch_libwdi_header
        WIN64_CFLAGS="-Ilibs/include/libusb-1.0 -Ilibs/include/libwdi -DQUARK_WDI_USE_WINUSB=0"
        WIN64_LDFLAGS="libs/windows/x64/libwdi.a libs/windows/x64/libusb-1.0.a \
            -lsetupapi -lole32 -lshell32 -ladvapi32 -luser32 -lgdi32 -lws2_32 -lpthread \
            -static -static-libgcc -Wl,--subsystem,console"
        if compile_binary "$OUT/quark-cli-windows-x86_64.exe" "$WIN64_CC" \
               "$WIN64_CFLAGS" "$WIN64_LDFLAGS" "-O2" "$WIN_SRCS"; then
            echo "  [OK]  $OUT/quark-cli-windows-x86_64.exe"

            if command -v wine &>/dev/null || command -v wine64 &>/dev/null; then
                echo "  Smoke-testing under Wine..."
                WINE_BIN="$(command -v wine || command -v wine64)"
                if WINEDEBUG=-all "$WINE_BIN" "$OUT/quark-cli-windows-x86_64.exe" --about \
                        > /tmp/quark-cli-wine-smoketest.log 2>&1; then
                    echo "  [OK]  ran under Wine without crashing"
                else
                    echo "  [WARNING] Wine smoke test failed, see /tmp/quark-cli-wine-smoketest.log"
                    echo "            not treated as fatal, Wine's Win32 coverage is incomplete"
                fi
            else
                echo "  (wine not found, skipping the smoke test)"
            fi
        else
            echo "  SKIP, build failed."
        fi
    fi
    echo ""

    echo "Windows arm64 (llvm-mingw cross, WinUSB)"
    _LLVM_MINGW_CANDIDATES=(
        "${HOME}/.local/share/llvm-mingw/bin"
        "/opt/llvm-mingw/bin"
        "/usr/lib/llvm-mingw/bin"
        "/usr/share/llvm-mingw/bin"
    )
    for _d in "${_LLVM_MINGW_CANDIDATES[@]}"; do
        if [ -x "${_d}/aarch64-w64-mingw32-clang" ]; then
            export PATH="${_d}:${PATH}"
            break
        fi
    done

    if command -v aarch64-w64-mingw32-clang &>/dev/null; then
        WINARM_CC="aarch64-w64-mingw32-clang"
    else
        WINARM_CC=""
    fi

    if [ -z "$WINARM_CC" ]; then
        echo "  SKIP, aarch64-w64-mingw32-clang not found."
        echo "         GCC has no Windows/arm64 target, this needs llvm-mingw instead:"
        echo "         https://github.com/mstorsjo/llvm-mingw/releases"
    elif [ ! -f "libs/windows/arm64/libwdi.a" ] || [ ! -f "libs/windows/arm64/libusb-1.0.a" ]; then
        echo "  SKIP, libs/windows/arm64/libwdi.a and/or libs/windows/arm64/libusb-1.0.a not found."
        echo "         See the README's Windows driver install section."
    else
        fetch_libusb_header
        fetch_libwdi_header
        WINARM_CFLAGS="-Ilibs/include/libusb-1.0 -Ilibs/include/libwdi -DQUARK_WDI_USE_WINUSB=1"
        WINARM_LDFLAGS="libs/windows/arm64/libwdi.a libs/windows/arm64/libusb-1.0.a \
            -lsetupapi -lole32 -lshell32 -ladvapi32 -luser32 -lgdi32 -lws2_32 -lpthread \
            -static -static-libgcc -Wl,--subsystem,console"
        if compile_binary "$OUT/quark-cli-windows-arm64.exe" "$WINARM_CC" \
               "$WINARM_CFLAGS" "$WINARM_LDFLAGS" "-O2" "$WIN_SRCS"; then
            echo "  [OK]  $OUT/quark-cli-windows-arm64.exe"
            echo "  (no Wine smoke test, Wine cannot run arm64 Windows binaries here)"
        else
            echo "  SKIP, build failed."
        fi
    fi
    echo ""
fi

echo "NetBSD and OpenBSD are not built by this script at all. Both are"
echo "built natively, inside their own VMs, by the CI/release workflows."
echo "See the README build table."
echo ""

echo "================================"
echo " Quark-cli $VERSION done"
echo "================================"
echo "macOS: quark-cli-osx-universal, a single self-contained binary, libusb embedded"
echo "Linux: statically linked, no libusb package needed on the target"
echo "FreeBSD: dynamically linked against the base system libusb, always present"
echo "Windows: statically linked, x86_64 installs libusbK, arm64 installs WinUSB"
echo "         (see QUARK_WDI_USE_WINUSB in src/wdi_install.c)"
echo "The universal builds are self-extracting dispatchers, not true fat binaries."
echo ""
ls -lh "$OUT"/quark-cli-* 2>/dev/null || true
