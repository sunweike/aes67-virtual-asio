#!/usr/bin/env bash
# Creates a virtual multi-channel PipeWire / PulseAudio soundcard sink ("AES67 Virtual Soundcard Studio")
# and bridges its lossless Float32 monitor output into /tmp/aes67vsc_shm_v6.
set -euo pipefail

CHANNELS="${1:-16}"
RATE="${2:-48000}"
SINK_NAME="AES67_Virtual_Soundcard"

if ! command -v pactl >/dev/null 2>&1 || ! command -v parec >/dev/null 2>&1; then
    echo "Notice: pulseaudio-utils / pipewire-pulse (pactl/parec) not installed; running engine-only mode."
    exit 0
fi

# Unload any stale virtual sink instance
pactl list short modules 2>/dev/null | awk '/sink_name=AES67_Virtual_Soundcard/{print $1}' | while read -r mid; do
    pactl unload-module "$mid" 2>/dev/null || true
done

MOD_ID=$(pactl load-module module-null-sink \
    sink_name="$SINK_NAME" \
    rate="$RATE" \
    channels="$CHANNELS" \
    sink_properties=device.description="AES67_Virtual_Soundcard_Studio")

trap 'pactl unload-module "$MOD_ID" 2>/dev/null || true' EXIT INT TERM

exec parec \
    --device="${SINK_NAME}.monitor" \
    --format=float32le \
    --rate="$RATE" \
    --channels="$CHANNELS" \
    --latency-msec=5 | /usr/bin/aes67-pcm-feeder "$CHANNELS"
