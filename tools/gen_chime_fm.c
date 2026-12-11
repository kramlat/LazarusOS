/*
 * gen_chime_fm.c - renders LazarusOS's startup chime on the YM2612 FM core (tools/fmcore) and writes
 * src/SoundManager/boot_chime_data.h. Host tool; run by hand when the chime changes:
 *
 *     gcc -O2 -o build/gen_chime_fm tools/gen_chime_fm.c tools/fmcore/fm_operator.c tools/fmcore/fm_voice.c -lm
 *     ./build/gen_chime_fm [twang|airy]      (default twang)
 *
 * Like the 68k Macs' start-up chime this is one struck chord, four notes together, with a soft sustained tail.
 * Each note is a 4-operator voice in algorithm 4 (two modulator->carrier pairs), the second pair detuned a touch
 * for a gentle chorus, so the chord has the glassy-but-warm quality of the original rather than a plain sine stack.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fmcore/fm_voice.h"

#define FM_RATE   53267.0                     /* YM2612 output rate: 7670454 / 144 */
#define OUT_RATE  22050

typedef struct { const char *name; double secs, keyoff; double hz[5]; double start[5]; int nvoices; } Style;

static void fnum_of(double hz, uint16_t *fn, uint8_t *block) {
    int b; double f = 0;
    for (b = 0; b < 8; b++) { f = hz * 2097152.0 / (FM_RATE * (double)(1u << b)); if (f < 1800) break; }
    *fn = (uint16_t)(f + 0.5); *block = (uint8_t)b;
}

/* "twang": a strummed, plucked chord - the early PowerPC chime's guitar. Operator 1 feeds back for the pick's edge, the modulators
 * die almost at once so what rings on is the carriers, and each string is struck a few ms after the last. */
static void patch_twang(FMVoice *v, double hz) {
    uint16_t fn; uint8_t blk; fnum_of(hz, &fn, &blk);
    FMVoice_Init(v); FMVoice_LoadAlgorithm(v, 4);
    /*                       dt mul rs ar am d1r d2r d1l rr  tl fb */
    FMOperator_SetParams(&v->ops[0], 0, 1, 2, 31, 0, 26, 6, 10, 9, 30, 6);  /* pick attack: feedback, gone in a flash */
    FMOperator_SetParams(&v->ops[1], 0, 1, 2, 31, 0, 11, 5,  5, 8, 18, 0);  /* string body */
    FMOperator_SetParams(&v->ops[2], 3, 3, 2, 31, 0, 22, 7, 12, 9, 46, 0);  /* upper partial: the twang, fades fast */
    FMOperator_SetParams(&v->ops[3], 5, 2, 2, 31, 0, 12, 5,  6, 8, 30, 0);  /* second string-ish overtone, slightly sharp */
    FMVoice_SetFreq(v, fn, blk);
}

/* "airy": a slow swell of soft, detuned sines in wide open fifths, a shimmer from the channel LFO and an echo behind it. */
static void patch_airy(FMVoice *v, double hz) {
    uint16_t fn; uint8_t blk; fnum_of(hz, &fn, &blk);
    FMVoice_Init(v); FMVoice_LoadAlgorithm(v, 4);
    FMOperator_SetParams(&v->ops[0], 0, 1, 0, 14, 0, 4, 2, 3, 7, 62, 2);    /* barely-there warmth */
    FMOperator_SetParams(&v->ops[1], 1, 1, 0, 13, 1, 3, 2, 2, 7, 20, 0);    /* carrier, slow bloom, tremolo on */
    FMOperator_SetParams(&v->ops[2], 6, 2, 0, 12, 0, 5, 3, 4, 7, 66, 0);
    FMOperator_SetParams(&v->ops[3], 2, 1, 0, 12, 1, 3, 2, 2, 7, 24, 0);    /* detuned partner: slow beating = shimmer */
    FMVoice_SetFreq(v, fn, blk);
    FMVoice_SetAMS(v, 2);
}

int main(int argc, char **argv) {
    const char *which = argc > 1 ? argv[1] : "twang";
    int airy = !strcmp(which, "airy");
    /* twang: an open G chord, low to high, strummed; airy: G, D, B, F# (Gmaj7), wide, entering one after another like a swell */
    static const Style tw = { "twang", 3.0, 1.6, { 196.00, 246.94, 293.66, 392.00, 493.88 }, { 0.00, 0.028, 0.056, 0.084, 0.112 }, 5 };
    static const Style ar = { "airy",  4.2, 1.9,  { 196.00, 293.66, 493.88, 739.99, 0 },       { 0.00, 0.22, 0.45, 0.70, 0 }, 4 };
    const Style *st = airy ? &ar : &tw;
    FMVoice v[5];
    for (int i = 0; i < st->nvoices; i++) (airy ? patch_airy : patch_twang)(&v[i], st->hz[i]);
    int n = (int)(st->secs * FM_RATE), keyoff = (int)(st->keyoff * FM_RATE);
    double *fm = calloc(n, sizeof *fm);
    for (int i = 0; i < n; i++) {
        double t = i / FM_RATE;
        for (int k = 0; k < st->nvoices; k++) {
            if (i == (int)(st->start[k] * FM_RATE)) FMVoice_KeyOn(&v[k]);
            if (i == keyoff + (int)(st->start[k] * FM_RATE)) FMVoice_KeyOff(&v[k]);
        }
        float lfo = airy ? (float)(0.5 + 0.5 * sin(6.2831853 * 4.2 * t)) : 0.0f;
        double s = 0; for (int k = 0; k < st->nvoices; k++) s += FMVoice_Clock(&v[k], lfo);
        fm[i] = s;
    }
    if (airy) {                                                   /* a two-tap echo for space */
        int d1 = (int)(0.19 * FM_RATE), d2 = (int)(0.37 * FM_RATE);
        double *dry = calloc(n, sizeof *dry); for (int i = 0; i < n; i++) dry[i] = fm[i];
        for (int i = 0; i < n; i++) fm[i] = dry[i] + (i >= d1 ? 0.38 * dry[i - d1] : 0) + (i >= d2 ? 0.22 * dry[i - d2] : 0);
        free(dry);
    }
    const double SECONDS = st->secs;
    /* resample to the system rate: average the FM samples each output sample spans (a box filter), then normalise */
    int m = (int)(SECONDS * OUT_RATE); double *o = calloc(m, sizeof *o), peak = 1;
    for (int j = 0; j < m; j++) {
        double a = j * FM_RATE / OUT_RATE, b = (j + 1) * FM_RATE / OUT_RATE, acc = 0, w = 0;
        for (int i = (int)a; i < (int)b + 1 && i < n; i++) { double lo = i > a ? i : a, hi = i + 1 < b ? i + 1 : b; if (hi > lo) { acc += fm[i] * (hi - lo); w += hi - lo; } }
        o[j] = w > 0 ? acc / w : 0; if (fabs(o[j]) > peak) peak = fabs(o[j]);
    }
    FILE *f = fopen("src/SoundManager/boot_chime_data.h", "w");
    if (!f) { perror("boot_chime_data.h"); return 1; }
    fprintf(f, "/* Generated by tools/gen_chime_fm.c: the startup chime, a G chord (%s) played on the YM2612 FM core (16-bit mono PCM). Do not edit. */\n#pragma once\n#include <stdint.h>\n\n", st->name);
    fprintf(f, "#define BOOT_CHIME_SAMPLE_RATE %d\n#define BOOT_CHIME_CHANNELS 1\n#define BOOT_CHIME_BITS_PER_SAMPLE 16\n#define BOOT_CHIME_DATA_SIZE %d\nstatic const uint8_t gBootChimePCM[%d] = {\n", OUT_RATE, m * 2, m * 2);
    for (int j = 0; j < m; j++) {
        double fade = j > m - 220 ? (double)(m - j) / 220.0 : 1.0;           /* a few ms of fade so the end never clicks */
        int s = (int)lrint(o[j] / peak * 0.85 * 32767.0 * fade);
        fprintf(f, "%s0x%02x, 0x%02x,%s", j % 8 == 0 ? "    " : " ", s & 0xFF, (s >> 8) & 0xFF, j % 8 == 7 ? "\n" : "");
    }
    fprintf(f, "\n};\n");
    fclose(f); printf("chime: %d samples, FM peak %.0f\n", m, peak);
    return 0;
}
