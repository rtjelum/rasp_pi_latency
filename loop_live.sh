#!/usr/bin/env bash
#
# USB soundcard (J50) LIVE loopback for Raspberry Pi Zero 2 W
#
# Streams the USB card's mic input straight to its headphone output
# continuously (low-latency monitoring), using alsaloop.
#
set -euo pipefail

# ---- Config -----------------------------------------------------------------
RATE=48000          # sample rate (Hz)
CHANNELS=1          # 1 = mono (J50 mic is mono); use 2 for stereo
FORMAT=S16_LE       # 16-bit signed little-endian
LATENCY_US=50000    # target loop latency in microseconds (50 ms). Lower = tighter
                    # but more risk of xruns on the Zero 2 W. Try 100000 if crackly.

# ALSA device. Leave empty to auto-detect the first USB audio card.
# Or set explicitly, e.g. CARD="plughw:1,0"
CARD=""
# -----------------------------------------------------------------------------

if [[ -z "$CARD" ]]; then
  card_num=$(arecord -l | awk '/card [0-9]+:/{c=$2} /USB/{gsub(":","",c); print c; exit}')
  if [[ -z "${card_num:-}" ]]; then
    echo "ERROR: No USB audio card found. Run 'arecord -l' to inspect." >&2
    exit 1
  fi
  CARD="plughw:${card_num},0"
fi

echo "Live loopback on ALSA device: $CARD"
echo "Latency target: $((LATENCY_US / 1000)) ms   Rate: ${RATE}Hz   Channels: ${CHANNELS}"
echo "Press Ctrl-C to stop."
echo

# Capture (-C) and playback (-P) on the SAME USB card = full-duplex passthrough.
exec alsaloop \
  -C "$CARD" -P "$CARD" \
  -r "$RATE" -c "$CHANNELS" -f "$FORMAT" \
  -t "$LATENCY_US" \
  -S 1                      # sync mode: simple (no clock resampling)
