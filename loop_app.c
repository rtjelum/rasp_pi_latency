/*
 * loop_app.c — USB soundcard (J50) record/wait/playback loop for Pi Zero 2 W
 *
 *   record REC_SECS  ->  wait WAIT_SECS  ->  play back  ->  repeat
 *
 * Uses the ALSA PCM API directly (snd_pcm_readi / snd_pcm_writei) to keep
 * internal buffering — and therefore latency — as low as the card allows.
 * Audio is captured into RAM, then written back out on the same USB card.
 *
 * Build:   gcc -O2 -Wall loop_app.c -o loop_app -lasound
 * Run:     ./loop_app [device]
 *          With no arg it auto-detects the latest USB audio card (driver
 *          "USB-Audio"), ignoring HDMI and the onboard jack. Override by
 *          passing a device, e.g. ./loop_app plughw:2,0 (see `arecord -l`).
 */
#include <alsa/asoundlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

/* ---- Config --------------------------------------------------------------- */
#define REC_SECS    2
#define WAIT_SECS   2
#define RATE        48000
#define CHANNELS    1               /* J50 mic is mono; use 2 for stereo      */
#define FORMAT      SND_PCM_FORMAT_S16_LE
#define LATENCY_US  20000           /* target ALSA buffer latency (20 ms)     */

/* Signal gate: don't start the 2s recording until the input rises above a
 * usable level. We read small monitor chunks and trigger on peak amplitude.   */
#define MON_FRAMES  1024            /* monitor chunk size (~21 ms @ 48 kHz)    */
#define SIG_THRESH  2000            /* trigger peak, S16 (full scale 32767;    */
                                    /* 2000 ~= 6% / about -24 dBFS)            */
/* --------------------------------------------------------------------------- */

static volatile sig_atomic_t running = 1;
static void on_signal(int sig) { (void)sig; running = 0; }

/* Configure a PCM handle for our format/rate/channels with a low latency. */
static int configure(snd_pcm_t *pcm, const char *what) {
    int err = snd_pcm_set_params(pcm, FORMAT, SND_PCM_ACCESS_RW_INTERLEAVED,
                                 CHANNELS, RATE,
                                 1 /* allow soft resample */, LATENCY_US);
    if (err < 0)
        fprintf(stderr, "set_params (%s): %s\n", what, snd_strerror(err));
    return err;
}

/* Read exactly `frames` frames into buf, recovering from overruns. */
static int capture(snd_pcm_t *pcm, short *buf, snd_pcm_uframes_t frames) {
    snd_pcm_uframes_t done = 0;
    while (done < frames && running) {
        snd_pcm_sframes_t n = snd_pcm_readi(pcm, buf + done * CHANNELS,
                                            frames - done);
        if (n == -EPIPE) {                       /* overrun */
            snd_pcm_prepare(pcm);
            continue;
        } else if (n == -EAGAIN) {
            continue;
        } else if (n < 0) {
            fprintf(stderr, "readi: %s\n", snd_strerror((int)n));
            return (int)n;
        }
        done += (snd_pcm_uframes_t)n;
    }
    return 0;
}

/* Write exactly `frames` frames from buf, recovering from underruns. */
static int playback(snd_pcm_t *pcm, const short *buf, snd_pcm_uframes_t frames) {
    snd_pcm_uframes_t done = 0;
    while (done < frames && running) {
        snd_pcm_sframes_t n = snd_pcm_writei(pcm, buf + done * CHANNELS,
                                             frames - done);
        if (n == -EPIPE) {                       /* underrun */
            snd_pcm_prepare(pcm);
            continue;
        } else if (n == -EAGAIN) {
            continue;
        } else if (n < 0) {
            fprintf(stderr, "writei: %s\n", snd_strerror((int)n));
            return (int)n;
        }
        done += (snd_pcm_uframes_t)n;
    }
    return 0;
}

/*
 * Monitor the input and block until a usable signal arrives. Reads small
 * chunks, computes the peak amplitude of each, and returns 0 once it crosses
 * SIG_THRESH. Returns -1 on a fatal error or if we were asked to stop.
 * Frames consumed here are discarded; the real recording starts immediately
 * after, on the same running stream, so capture begins right at onset.
 */
static int wait_for_signal(snd_pcm_t *pcm) {
    short chunk[MON_FRAMES * CHANNELS];
    while (running) {
        snd_pcm_sframes_t n = snd_pcm_readi(pcm, chunk, MON_FRAMES);
        if (n == -EPIPE) {                       /* overrun */
            snd_pcm_prepare(pcm);
            continue;
        } else if (n == -EAGAIN) {
            continue;
        } else if (n < 0) {
            fprintf(stderr, "readi (monitor): %s\n", snd_strerror((int)n));
            return -1;
        }
        int peak = 0;
        for (snd_pcm_sframes_t i = 0; i < n * CHANNELS; i++) {
            int a = chunk[i] < 0 ? -chunk[i] : chunk[i];
            if (a > peak) peak = a;
        }
        if (peak >= SIG_THRESH)
            return peak;                         /* triggered */
    }
    return -1;                                   /* stopped */
}

/*
 * Find the latest USB audio card, ignoring HDMI and onboard outputs.
 * USB Audio Class devices use the ALSA driver id "USB-Audio"; HDMI uses
 * "vc4-hdmi" and the onboard jack uses "bcm2835 *". We keep scanning and
 * remember the highest-numbered USB card (the most recently enumerated one)
 * so a freshly plugged dongle wins.  Returns 0 on success.
 */
static int find_usb_card(char *out, size_t outlen) {
    snd_ctl_card_info_t *info;
    snd_ctl_card_info_alloca(&info);

    int card = -1, best = -1;
    while (snd_card_next(&card) == 0 && card >= 0) {
        char ctlname[32];
        snprintf(ctlname, sizeof ctlname, "hw:%d", card);

        snd_ctl_t *ctl;
        if (snd_ctl_open(&ctl, ctlname, 0) < 0)
            continue;
        if (snd_ctl_card_info(ctl, info) == 0) {
            const char *drv = snd_ctl_card_info_get_driver(info);
            if (drv && strcmp(drv, "USB-Audio") == 0)
                best = card;          /* highest USB card = latest */
        }
        snd_ctl_close(ctl);
    }
    if (best < 0)
        return -1;
    snprintf(out, outlen, "plughw:%d,0", best);
    return 0;
}

/*
 * Block until the USB audio device is present and successfully opened for both
 * capture and playback, polling once a second. `forced` is an explicit device
 * (argv[1]) or NULL to auto-detect the latest USB card each attempt — so a
 * card that re-enumerates with a new number after replug is still found.
 * On success returns 0 with the cap/play handles open and the device in outdev.
 * Returns -1 only if interrupted (Ctrl-C) before a device came up.
 */
static int open_loopback(snd_pcm_t **cap, snd_pcm_t **play,
                         const char *forced, char *outdev, size_t outlen) {
    int announced = 0;
    while (running) {
        char detected[32];
        const char *device = forced;
        if (!device && find_usb_card(detected, sizeof detected) == 0)
            device = detected;

        if (device) {
            snd_pcm_t *c = NULL, *p = NULL;
            if (snd_pcm_open(&c, device, SND_PCM_STREAM_CAPTURE, 0) == 0 &&
                snd_pcm_open(&p, device, SND_PCM_STREAM_PLAYBACK, 0) == 0 &&
                configure(c, "capture") == 0 && configure(p, "playback") == 0) {
                snprintf(outdev, outlen, "%s", device);
                *cap = c;
                *play = p;
                return 0;
            }
            if (c) snd_pcm_close(c);
            if (p) snd_pcm_close(p);
        }

        if (!announced) {           /* announce the wait only once per outage */
            printf("Waiting for USB audio device ...\n");
            fflush(stdout);
            announced = 1;
        }
        sleep(1);
    }
    return -1;
}

/*
 * Run record/wait/playback cycles until interrupted or the device errors out
 * (e.g. unplugged -> -ENODEV). Returns when the inner loop should end; the
 * caller decides whether to reopen (device lost) or quit (Ctrl-C).
 */
static void run_loop(snd_pcm_t *cap, snd_pcm_t *play,
                     short *buf, snd_pcm_uframes_t frames) {
    while (running) {
        /* Flush any stale capture data so we monitor a fresh stream. */
        snd_pcm_drop(cap);
        snd_pcm_prepare(cap);

        if (wait_for_signal(cap) < 0) return;
        if (capture(cap, buf, frames) < 0) return;

        sleep(WAIT_SECS);
        if (!running) return;

        snd_pcm_prepare(play);
        if (playback(play, buf, frames) < 0) return;
        snd_pcm_drain(play);           /* let the last samples flush out */
    }
}

int main(int argc, char **argv) {
    const char *forced = (argc > 1) ? argv[1] : NULL;  /* NULL = auto-detect */

    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);

    const snd_pcm_uframes_t frames  = (snd_pcm_uframes_t)RATE * REC_SECS;
    const size_t            samples = (size_t)frames * CHANNELS;

    short *buf = malloc(samples * sizeof(short));
    if (!buf) { fprintf(stderr, "out of memory\n"); return 1; }

    /* Outer loop: (re)acquire the device, run until it's lost, repeat. */
    while (running) {
        snd_pcm_t *cap = NULL, *play = NULL;
        char device[32];
        if (open_loopback(&cap, &play, forced, device, sizeof device) < 0)
            break;                                  /* interrupted while waiting */

        printf("Device: %s   %d Hz  %d ch   record %ds / wait %ds / playback\n",
               device, RATE, CHANNELS, REC_SECS, WAIT_SECS);
        printf("Latency target: %d ms.  Press Ctrl-C to stop.\n\n",
               LATENCY_US / 1000);

        run_loop(cap, play, buf, frames);

        snd_pcm_close(cap);
        snd_pcm_close(play);
        /* If we got here because the device vanished (not Ctrl-C), the outer
         * loop falls back to open_loopback() and waits for it to return. */
    }

    printf("\nStopped.\n");
    free(buf);
    return 0;
}
