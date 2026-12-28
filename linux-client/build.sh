#!/bin/bash
# build.sh -- compiles freakdisplay-client and packages it as a .deb.
#
# Run this ON the target Lubuntu machine (or any Debian/Ubuntu x86_64
# system) rather than relying only on a .deb built elsewhere: this script
# auto-detects the correct runtime library package versions for whichever
# Ubuntu/Lubuntu release it's running on (SDL2/FFmpeg/PulseAudio sonames
# differ between e.g. 22.04, 23.10 and 24.04), so the .deb it produces
# always has a correct Depends: line for the machine that built it.
#
# First-time setup (one-liner, copy/paste):
#   sudo apt-get update && sudo apt-get install -y build-essential cmake \
#     pkg-config libsdl2-dev libavcodec-dev libavutil-dev libavformat-dev \
#     libva-dev libpulse-dev dpkg-dev fakeroot
#
# Then:
#   ./build.sh
#
# Output: dist/freakdisplay-client_1.0.0_amd64.deb
#   Install with: sudo apt install ./dist/freakdisplay-client_1.0.0_amd64.deb
#   (using `apt install ./file.deb`, not `dpkg -i`, lets apt pull in any
#   missing Depends automatically)

set -e
cd "$(dirname "$0")"

VERSION="1.0.0"
PKG="freakdisplay-client"
ARCH="amd64"

echo "== 1/4: configurando e compilando =="
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

if [ ! -f "build/${PKG}" ]; then
    echo "Build falhou: binário não encontrado em build/${PKG}" >&2
    exit 1
fi
file "build/${PKG}" | grep -q "x86-64" || { echo "ERRO: binário não é x86_64/AMD64." >&2; exit 1; }

echo "== 2/4: detectando dependências de runtime =="
resolve_pkg() {
    # $1 = soname substring to look for in ldd output, $2 = fallback package name
    local soname pkg
    soname=$(ldd "build/${PKG}" | grep -m1 "$1" | awk '{print $1}')
    if [ -n "$soname" ]; then
        # dpkg -S can print a "local diversion from/to ..." note instead of
        # (or in addition to) a real "pkgname: /path" line on systems with
        # diverted packages -- only trust output that looks like a plain
        # "pkgname: ..." line, otherwise fall back to the known-good default.
        pkg=$(dpkg -S "$soname" 2>/dev/null | grep -E '^[a-z0-9][a-z0-9+.-]*:' | head -1 | cut -d: -f1)
    fi
    if [ -n "$pkg" ]; then echo "$pkg"; else echo "$2"; fi
}

SDL2_PKG=$(resolve_pkg "libSDL2-2\.0\.so" "libsdl2-2.0-0")
AVCODEC_PKG=$(resolve_pkg "libavcodec\.so" "libavcodec60")
AVUTIL_PKG=$(resolve_pkg "libavutil\.so" "libavutil58")
PULSE_PKG=$(resolve_pkg "libpulse\.so" "libpulse0")

DEPENDS="libc6, libstdc++6, ${SDL2_PKG}, ${AVCODEC_PKG}, ${AVUTIL_PKG}, ${PULSE_PKG}"
echo "Depends detectado: ${DEPENDS}"

echo "== 3/4: montando a árvore do pacote =="
PKGROOT="debian/pkgroot"
rm -rf "$PKGROOT"
mkdir -p "$PKGROOT/DEBIAN" "$PKGROOT/usr/bin" "$PKGROOT/usr/share/applications" "$PKGROOT/usr/share/doc/${PKG}"

install -m 755 "build/${PKG}" "$PKGROOT/usr/bin/${PKG}"
install -m 644 "debian/${PKG}.desktop" "$PKGROOT/usr/share/applications/"
install -m 755 "debian/postinst" "$PKGROOT/DEBIAN/postinst"
cp ../README.md "$PKGROOT/usr/share/doc/${PKG}/README" 2>/dev/null || true

INSTALLED_SIZE=$(du -sk "$PKGROOT/usr" | cut -f1)

sed \
    -e "s/^Version:.*/Version: ${VERSION}/" \
    -e "s/^Depends:.*/Depends: ${DEPENDS}/" \
    debian/control > "$PKGROOT/DEBIAN/control"
echo "Installed-Size: ${INSTALLED_SIZE}" >> "$PKGROOT/DEBIAN/control"

echo "== 4/4: gerando o .deb =="
mkdir -p dist
DEB_PATH="dist/${PKG}_${VERSION}_${ARCH}.deb"
fakeroot dpkg-deb --build --root-owner-group "$PKGROOT" "$DEB_PATH"

echo
echo "Pronto: ${DEB_PATH}"
echo "Instalar com: sudo apt install ./${DEB_PATH}"

if command -v lintian >/dev/null 2>&1; then
    echo
    echo "-- lintian --"
    lintian "$DEB_PATH" || true
fi
