#!/usr/bin/env bash
# Build Linux x86_64 (amd64) & ARM64 (aarch64) Debian/Ubuntu (.deb) + Universal (.tar.gz) packages
set -euo pipefail

ARCH="${1:-amd64}"      # amd64 or arm64
VERSION="${2:-3.9.0}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build/linux-${ARCH}"
DEBROOT="$BUILD/debroot"
DIST="$ROOT/dist"

if [ "$ARCH" = "arm64" ]; then
    CC="${CC_ARM64:-aarch64-linux-gnu-gcc}"
    TAR_ARCH="arm64"
else
    CC="${CC_AMD64:-gcc}"
    TAR_ARCH="x86_64"
fi

rm -rf "$BUILD"
mkdir -p "$BUILD" "$DEBROOT/DEBIAN" "$DEBROOT/usr/bin" \
         "$DEBROOT/usr/lib/systemd/user" "$DEBROOT/usr/share/applications" \
         "$DEBROOT/usr/share/doc/aes67-virtual-soundcard" "$DIST"

echo "[1/4] Compiling aes67-studio & aes67-pcm-feeder for Linux (${ARCH}) with ${CC}..."
$CC -O3 -fno-math-errno -Wall -Wextra -pthread \
    "$ROOT/posix/aes67_posix_daemon.c" \
    "$ROOT/core/aes67_sap.c" \
    "$ROOT/core/aes67_dante_arc.c" \
    -o "$DEBROOT/usr/bin/aes67-studio" -lm

$CC -O3 -Wall -Wextra \
    "$ROOT/linux/aes67_pcm_feeder.c" \
    -o "$DEBROOT/usr/bin/aes67-pcm-feeder"

cp "$ROOT/linux/aes67-pipewire-bridge.sh" "$DEBROOT/usr/bin/aes67-pipewire-bridge"
chmod 755 "$DEBROOT/usr/bin/aes67-studio" "$DEBROOT/usr/bin/aes67-pcm-feeder" "$DEBROOT/usr/bin/aes67-pipewire-bridge"

if [ "$ARCH" = "amd64" ]; then
    echo "[2/4] Running live DSP & Lookahead Anti-Clip self-test on Linux x86_64 runner..."
    "$DEBROOT/usr/bin/aes67-studio" --version
    "$DEBROOT/usr/bin/aes67-studio" --self-test
else
    echo "[2/4] Verifying ELF aarch64 binary header..."
    file "$DEBROOT/usr/bin/aes67-studio"
fi

echo "[3/4] Writing systemd user service, desktop launcher & Debian metadata..."
cat > "$DEBROOT/usr/lib/systemd/user/aes67-studio.service" <<'EOF'
[Unit]
Description=AES67 Virtual Soundcard Studio (Hard-RT Engine & Dante Router)
After=network-online.target pipewire.service pulseaudio.service

[Service]
ExecStart=/usr/bin/aes67-studio
Restart=on-failure
RestartSec=2

[Install]
WantedBy=default.target
EOF

cat > "$DEBROOT/usr/share/applications/aes67-studio.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=AES67 Virtual Soundcard Studio
Name[zh_CN]=AES67 虚拟声卡 Studio
Comment=1-64ch Hard-RT AES67 Virtual Soundcard & Built-in Dante Hardware Router
Exec=/usr/bin/aes67-studio --open-ui
Terminal=false
Categories=AudioVideo;Audio;
EOF

cp "$ROOT/README.md" "$ROOT/LICENSE" "$ROOT/docs/VISION_MPV_API.md" \
   "$DEBROOT/usr/share/doc/aes67-virtual-soundcard/"

cat > "$DEBROOT/DEBIAN/control" <<EOF
Package: aes67-virtual-soundcard
Version: ${VERSION}
Section: sound
Priority: optional
Architecture: ${ARCH}
Depends: libc6
Recommends: pulseaudio-utils, xdg-utils
Maintainer: AES67 Virtual Soundcard Open Source Studio <opensource@github.com>
Homepage: https://github.com/sunweike/aes67-virtual-asio
Description: 1-64ch Hard-RT AES67 Virtual Soundcard & Built-in Dante Router
 Free open-source AES67 / PTPv2 / RTP L24 virtual multi-channel soundcard,
 32-bit float digital preamp with 1.0ms lookahead anti-clip limiter,
 PipeWire/PulseAudio multi-channel bridge, and built-in Dante/AES67 hardware
 router (zero DVS and zero Dante Controller required).
EOF

cat > "$DEBROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v setcap >/dev/null 2>&1; then
    setcap 'cap_net_bind_service,cap_sys_nice=+ep' /usr/bin/aes67-studio 2>/dev/null || true
fi
exit 0
EOF
chmod 755 "$DEBROOT/DEBIAN/postinst"

echo "[4/4] Building .deb & .tar.gz packages for Linux (${ARCH})..."
DEB_OUT="$DIST/aes67-virtual-soundcard_${VERSION}_linux_${ARCH}.deb"
TAR_OUT="$DIST/AES67-Virtual-Soundcard-Studio-v${VERSION}-linux-${TAR_ARCH}.tar.gz"

dpkg-deb --root-owner-group --build "$DEBROOT" "$DEB_OUT"

mkdir -p "$BUILD/portable"
cp "$DEBROOT/usr/bin/aes67-studio" "$DEBROOT/usr/bin/aes67-pcm-feeder" "$DEBROOT/usr/bin/aes67-pipewire-bridge" "$BUILD/portable/"
cp "$DEBROOT/usr/lib/systemd/user/aes67-studio.service" "$BUILD/portable/"
cp "$ROOT/README.md" "$ROOT/LICENSE" "$ROOT/docs/VISION_MPV_API.md" "$BUILD/portable/"
tar -czf "$TAR_OUT" -C "$BUILD/portable" .

ls -lh "$DEB_OUT" "$TAR_OUT"
