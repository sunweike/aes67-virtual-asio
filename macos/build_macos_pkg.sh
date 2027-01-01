#!/usr/bin/env bash
# Build macOS Universal2 (Apple Silicon arm64 + Intel x86_64):
#  1) CoreAudio HAL Virtual Soundcard (/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver)
#  2) Hard-RT AES67 + PTPv2 + Dante Router Daemon (/usr/local/bin/aes67-studio)
#  3) AES67 Virtual Soundcard Studio.app (/Applications/AES67 Virtual Soundcard Studio.app)
#  4) Native macOS Installer (.pkg) & Portable Archive (.tar.gz)
set -euo pipefail

VERSION="${1:-3.8.0}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/build/macos"
PKGROOT="$BUILD/pkgroot"
SCRIPTS="$BUILD/scripts"
DIST="$ROOT/dist"

rm -rf "$BUILD"
mkdir -p "$BUILD" "$PKGROOT" "$SCRIPTS" "$DIST"

ARCH_FLAGS="-arch arm64 -arch x86_64 -mmacosx-version-min=12.0"

echo "[1/5] Compiling Universal2 POSIX Hard-RT Daemon (aes67-studio)..."
clang $ARCH_FLAGS -O3 -fno-math-errno -Wall -Wextra -pthread \
    "$ROOT/posix/aes67_posix_daemon.c" \
    "$ROOT/core/aes67_sap.c" \
    "$ROOT/core/aes67_dante_arc.c" \
    -o "$BUILD/aes67-studio"

echo "[2/5] Running live DSP & Lookahead Anti-Clip self-test on macOS runner..."
"$BUILD/aes67-studio" --version
"$BUILD/aes67-studio" --self-test

echo "[3/5] Compiling Universal2 CoreAudio HAL Virtual Soundcard (AES67VirtualSoundcard.driver)..."
DRV_DIR="$PKGROOT/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver/Contents"
mkdir -p "$DRV_DIR/MacOS"
cp "$ROOT/macos/Info.plist" "$DRV_DIR/Info.plist"

clang $ARCH_FLAGS -O3 -Wall -Wextra -bundle \
    -framework CoreAudio -framework CoreFoundation \
    "$ROOT/macos/aes67_coreaudio_hal.c" \
    -o "$DRV_DIR/MacOS/AES67VirtualSoundcard"

codesign --force --deep -s - "$PKGROOT/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver"

echo "[4/5] Building AES67 Virtual Soundcard Studio.app & LaunchAgent..."
mkdir -p "$PKGROOT/usr/local/bin"
cp "$BUILD/aes67-studio" "$PKGROOT/usr/local/bin/aes67-studio"
chmod 755 "$PKGROOT/usr/local/bin/aes67-studio"

APP_DIR="$PKGROOT/Applications/AES67 Virtual Soundcard Studio.app/Contents"
mkdir -p "$APP_DIR/MacOS"
cat > "$APP_DIR/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleExecutable</key>
    <string>AES67StudioLauncher</string>
    <key>CFBundleIdentifier</key>
    <string>org.aes67studio.app</string>
    <key>CFBundleName</key>
    <string>AES67 Virtual Soundcard Studio</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>CFBundleShortVersionString</key>
    <string>${VERSION}</string>
    <key>CFBundleVersion</key>
    <string>${VERSION}</string>
    <key>LSMinimumSystemVersion</key>
    <string>12.0</string>
</dict>
</plist>
EOF

cat > "$APP_DIR/MacOS/AES67StudioLauncher" <<'EOF'
#!/bin/bash
if pgrep -x "aes67-studio" >/dev/null 2>&1; then
    open "http://127.0.0.1:18670/"
else
    nohup /usr/local/bin/aes67-studio --open-ui >/tmp/aes67-studio.log 2>&1 &
fi
EOF
chmod 755 "$APP_DIR/MacOS/AES67StudioLauncher"
codesign --force --deep -s - "$PKGROOT/Applications/AES67 Virtual Soundcard Studio.app"

mkdir -p "$PKGROOT/Library/LaunchAgents"
cat > "$PKGROOT/Library/LaunchAgents/org.aes67studio.daemon.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>org.aes67studio.daemon</string>
    <key>ProgramArguments</key>
    <array>
        <string>/usr/local/bin/aes67-studio</string>
    </array>
    <key>RunAtLoad</key>
    <true/>
    <key>KeepAlive</key>
    <true/>
</dict>
</plist>
EOF

cat > "$SCRIPTS/postinstall" <<'EOF'
#!/bin/bash
chown -R root:wheel "/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver" 2>/dev/null || true
killall coreaudiod 2>/dev/null || launchctl kickstart -kp system/com.apple.audio.coreaudiod 2>/dev/null || true
exit 0
EOF
chmod 755 "$SCRIPTS/postinstall"

echo "[5/5] Packaging macOS Universal2 .pkg Installer & .tar.gz..."
PKG_OUT="$DIST/AES67-Virtual-Soundcard-Studio-v${VERSION}-macos-universal.pkg"
TAR_OUT="$DIST/AES67-Virtual-Soundcard-Studio-v${VERSION}-macos-universal.tar.gz"

pkgbuild \
    --root "$PKGROOT" \
    --scripts "$SCRIPTS" \
    --identifier "org.aes67studio.pkg" \
    --version "$VERSION" \
    --install-location "/" \
    "$PKG_OUT"

mkdir -p "$BUILD/portable"
cp -R "$PKGROOT/Library/Audio/Plug-Ins/HAL/AES67VirtualSoundcard.driver" "$BUILD/portable/"
cp -R "$PKGROOT/Applications/AES67 Virtual Soundcard Studio.app" "$BUILD/portable/"
cp "$BUILD/aes67-studio" "$BUILD/portable/"
cp "$ROOT/README.md" "$ROOT/LICENSE" "$ROOT/docs/VISION_MPV_API.md" "$BUILD/portable/"
tar -czf "$TAR_OUT" -C "$BUILD/portable" .

ls -lh "$PKG_OUT" "$TAR_OUT"
