# rasp_pi_latency

A small audio record/playback loop for a **Raspberry Pi Zero 2 W** with a USB
sound card. It captures audio from the card's mic input and plays it back out
the card's headphone output, with as little internal buffering (latency) as the
card allows.

Source is authored on a Mac, but everything **builds and runs on the Pi**
(Linux / ALSA).

## What it does

The canonical app waits for a signal, then runs this cycle:

```
wait for signal  ->  record 2s  ->  wait 2s  ->  play back  ->  repeat
```

A level gate holds off recording until the mic input rises above a usable level,
so it doesn't capture silence/ambient noise. The recording is buffered in RAM
and written straight back to the same USB card.

## Hardware / setup

- **Raspberry Pi Zero 2 W**, 32-bit (armv7l).
- A **USB sound card** (developed against a Jabra Evolve2 50 headset). The mic is
  mono; the app uses `plughw:` so ALSA resamples the 48 kHz/mono config to
  whatever the card supports natively.
- The app **auto-detects the latest USB audio card** (ALSA driver `USB-Audio`,
  highest card number), ignoring HDMI (`vc4-hdmi`) and the onboard jack
  (`bcm2835`). Override by passing a device explicitly.

## Build

On the Pi:

```sh
sudo apt-get install -y libasound2-dev build-essential
make            # builds ./loop_app
```

## Run

```sh
./loop_app              # auto-detect the latest USB card
./loop_app plughw:2,0   # or force a device (see `arecord -l`)
make run                # build and run
```

Press **Ctrl-C** to stop.

The app is **resilient to USB unplug/replug**: it waits for the card at startup
and re-acquires it after a device error, so only Ctrl-C exits.

### If the card is "busy"

PipeWire/PulseAudio may hold the USB card, causing raw-ALSA open to fail with
"Device or resource busy". Release the card's profile first, run, then restore:

```sh
# release (substitute your card name from `pactl list cards short`)
pactl set-card-profile alsa_card.usb-..._00 off

./loop_app

# restore
pactl set-card-profile alsa_card.usb-..._00 output:analog-stereo+input:mono-fallback
```

## Configuration

Defaults live at the top of [`loop_app.c`](loop_app.c):

| Macro        | Default     | Meaning                                              |
|--------------|-------------|------------------------------------------------------|
| `REC_SECS`   | `2`         | seconds to record                                    |
| `WAIT_SECS`  | `2`         | pause between record and playback                    |
| `RATE`       | `48000`     | sample rate (Hz)                                     |
| `CHANNELS`   | `1`         | mono (mic is mono); set `2` for stereo               |
| `LATENCY_US` | `20000`     | target ALSA buffer latency (µs); raise on xruns      |
| `SIG_THRESH` | `2000`      | trigger peak (S16, ~ -24 dBFS); raise to ignore noise |

## Files

- **`loop_app.c`** + `Makefile` — the canonical C app. Uses the ALSA PCM API
  directly (`snd_pcm_readi` / `snd_pcm_writei`) for minimal latency.
- `loop.sh` — shell fallback with the same timed cycle via `arecord`/`aplay`.
- `loop_live.sh` — continuous live passthrough via `alsaloop` (no record/wait
  phases), kept as an alternative.
