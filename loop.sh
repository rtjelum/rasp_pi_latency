#!/usr/bin/env bash
#
# USB soundcard (J50) record/playback loop for Raspberry Pi Zero 2 W
#
#   loop:  record 2s  ->  wait 2s  ->  playback 2s  -> repeat
#
# Audio captured from the USB card's mic input is played back to the
# USB card's headphone output.
#
set -euo pipefail

# ---- Config -----------------------------------------------------------------
REC_SECS=2                 # seconds to record
WAIT_SECS=2                # seconds to wait between record and playback
RATE=48000                 # sample rate (Hz) - 48000 is safest for USB cards
CHANNELS=1                 # 1 = mono (J50 mic is mono); use 2 for stereo
FORMAT=S16_LE              # 16-bit signed little-endian
WAV=/tmp/loop_capture.wav  # scratch file for the recording

# ALSA device. Leave empty to auto-detect the first USB audio card.
# Or set explicitly, e.g. CARD="plughw:1,0"
CARD=""
# -----------------------------------------------------------------------------

# Auto-detect the USB sound card if CARD is not set.
if [[ -z "$CARD" ]]; then
  card_num=$(arecord -l | awk '/card [0-9]+:/{c=$2} /USB/{gsub(":","",c); print c; exit}')
  if [[ -z "${card_num:-}" ]]; then
    echo "ERROR: No USB audio card found. Run 'arecord -l' to inspect." >&2
    exit 1
  fi
  # 'plughw' lets ALSA convert rate/format if the card doesn't support it natively.
  CARD="plughw:${card_num},0"
fi

echo "Using ALSA device: $CARD"
echo "Loop: record ${REC_SECS}s -> wait ${WAIT_SECS}s -> playback -> repeat"
echo "Press Ctrl-C to stop."
echo

# Clean up the scratch file on exit.
trap 'rm -f "$WAV"; echo; echo "Stopped."; exit 0' INT TERM

iteration=1
while true; do
  echo "[$(date '+%H:%M:%S')] iteration $iteration: recording ${REC_SECS}s ..."
  arecord -D "$CARD" -f "$FORMAT" -r "$RATE" -c "$CHANNELS" -d "$REC_SECS" "$WAV"

  echo "[$(date '+%H:%M:%S')] waiting ${WAIT_SECS}s ..."
  sleep "$WAIT_SECS"

  echo "[$(date '+%H:%M:%S')] playing back ..."
  aplay -D "$CARD" "$WAV"

  echo
  iteration=$((iteration + 1))
done
