#!/bin/sh

set -e

X86_64="$1"
AARCH64="$2"
OUT="$3"

if [ ! -f "$X86_64" ]; then
    echo "missing: $X86_64" >&2
    exit 1
fi
if [ ! -f "$AARCH64" ]; then
    echo "missing: $AARCH64" >&2
    exit 1
fi

TMP="$(mktemp "${OUT}.XXXXXX")"
trap 'rm -f "$TMP"' EXIT

cat > "$TMP" << 'HEADER'
#!/bin/sh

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

if command -v openssl >/dev/null 2>&1; then
    DECODE="openssl base64 -d"
elif command -v base64 >/dev/null 2>&1; then
    DECODE="base64 -d"
elif command -v b64decode >/dev/null 2>&1; then
    DECODE="sh -c 'printf \"begin 644 -\\n\"; cat; printf \"\\nend\\n\" | b64decode -p'"
else
    echo "quark-cli: no base64 decoder found." >&2
    exit 1
fi

TMPBIN="$(mktemp "${TMPDIR:-/tmp}/quark-cli.XXXXXX")" || {
    echo "quark-cli: could not create temp file in ${TMPDIR:-/tmp}" >&2
    exit 1
}
cleanup() { rm -f "$TMPBIN"; }
trap cleanup EXIT HUP INT TERM

awk -v m="$MARKER" '
    $0 == "__PAYLOAD_END__" { if (f) exit }
    f { print }
    $0 == m { f = 1 }
' "$0" | $DECODE > "$TMPBIN"

if [ ! -s "$TMPBIN" ]; then
    echo "quark-cli: extraction produced an empty file." >&2
    echo "quark-cli: the archive may be corrupt, or the base64" >&2
    echo "quark-cli: decoder ($DECODE) failed to process the payload." >&2
    exit 1
fi

chmod +x "$TMPBIN" || {
    echo "quark-cli: could not mark $TMPBIN executable." >&2
    exit 1
}

"$TMPBIN" "$@"
status=$?
if [ $status -eq 126 ]; then
    echo "quark-cli: could not execute the extracted binary at:" >&2
    echo "quark-cli:   $TMPBIN" >&2
    echo "quark-cli: this usually means \$TMPDIR (currently '${TMPDIR:-/tmp}')" >&2
    echo "quark-cli: is mounted noexec. Retry with a writable, executable" >&2
    echo "quark-cli: directory, e.g.:" >&2
    echo "quark-cli:   TMPDIR=\$HOME/.cache $0 $*" >&2
fi
exit $status
HEADER

{
    echo "__X86_64_PAYLOAD__"
    base64 < "$X86_64"
    echo "__PAYLOAD_END__"
    echo "__AARCH64_PAYLOAD__"
    base64 < "$AARCH64"
    echo "__PAYLOAD_END__"
} >> "$TMP"

chmod +x "$TMP"
mv "$TMP" "$OUT"
trap - EXIT
echo "wrote $OUT"
