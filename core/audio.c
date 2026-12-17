/* audio.c - tres AY (Turbo Sound) y altavoz. Se genera a 218,75 kHz (8 ciclos del reloj del AY) y se filtra a 48 kHz. */
#include "next.h"
#define TICK 128                        /* ciclos de 28 MHz por paso */
#define TAPS 48
#define PH 32                           /* fases del filtro entre dos pasos */
#define PASOS 218750                    /* pasos por segundo */

static int16_t buf[NX_MAX_SAMPLES * 2];
static int count;
static float fir[PH][TAPS];
/* escala logaritmica del AY-3-8910 */
static const uint8_t vol[16] = {0, 3, 4, 5, 8, 12, 16, 27, 32, 52, 75, 95, 126, 162, 205, 255};

int16_t *nx_audio(void) { return buf; }
int nx_audio_count(void) { return count; }

#define PI 3.14159265358979323846
static double sin_(double x) {          /* sin libc: reduccion y serie */
    double t, s; int k;
    while (x > PI) x -= 2 * PI;
    while (x < -PI) x += 2 * PI;
    t = s = x;
    for (k = 1; k < 12; k++) { t *= -x * x / ((2 * k) * (2 * k + 1)); s += t; }
    return s;
}

void nx_audio_reset(void) {
    const double fc = 19000.0 / PASOS;
    int p, i;
    for (p = 0; p < PH; p++) {
        double sum = 0, h[TAPS];
        for (i = 0; i < TAPS; i++) {
            double x = i - TAPS / 2.0 - (double)p / PH + 0.5;
            double w = 0.42 + 0.5 * sin_(PI / 2 + 2 * PI * x / TAPS) + 0.08 * sin_(PI / 2 + 4 * PI * x / TAPS);
            double s = x > -1e-9 && x < 1e-9 ? 2 * fc : sin_(2 * PI * fc * x) / (PI * x);
            if (x < -TAPS / 2.0 || x > TAPS / 2.0) w = 0;
            h[i] = s * w; sum += h[i];
        }
        for (i = 0; i < TAPS; i++) fir[p][i] = (float)(h[i] / sum);
    }
    for (i = 0; i < 3; i++) { N.ay[i].lfsr = 1; N.ay[i].reg[7] = 0xFF; N.aypan[i] = 3; N.ay[i].ehold = 1; }
}

static void envelope(Ay *a) {
    int p = a->reg[11] | a->reg[12] << 8, e = a->reg[13];
    if (a->ehold || ++a->ecnt < (p ? p : 1)) return;
    a->ecnt = 0;
    if (++a->estep >= 32) {
        a->estep = 0;
        if (!(e & 8)) { a->ehold = 1; a->evol = 0; return; }
        if (e & 1) { a->ehold = 1; a->evol = ((e >> 1 ^ e >> 2) & 1) ? 15 : 0; return; }
        if (e & 2) a->eattack ^= 1;
    }
    a->evol = a->eattack ? a->estep >> 1 : 15 - (a->estep >> 1);
}

static void ay_tick(Ay *a, int *c) {
    int i, p, m = a->reg[7];
    for (i = 0; i < 3; i++) {
        p = a->reg[i * 2] | (a->reg[i * 2 + 1] & 15) << 8;
        if (++a->cnt[i] >= (p ? p : 1)) { a->cnt[i] = 0; a->out[i] ^= 1; }
    }
    p = a->reg[6] & 31;
    if (++a->ncnt >= (p ? p : 1) * 2) { a->ncnt = 0; a->lfsr = a->lfsr >> 1 | ((a->lfsr ^ a->lfsr >> 3) & 1) << 16; a->nout = a->lfsr & 1; }
    envelope(a);
    for (i = 0; i < 3; i++) {
        int v = a->reg[8 + i], on = (a->out[i] | (m >> i & 1)) & (a->nout | (m >> (i + 3) & 1));
        c[i] = on ? vol[v & 16 ? a->evol : v & 15] : 0;
    }
}

void nx_ay_write(uint8_t v) {
    Ay *a = &N.ay[N.aysel];
    a->reg[a->sel & 15] = v;
    if ((a->sel & 15) == 13) { a->estep = 0; a->ecnt = 0; a->ehold = 0; a->eattack = v >> 2 & 1; a->evol = a->eattack ? 0 : 15; }
}

void nx_beeper(int lvl) {
    if (lvl == N.au_beep_lvl) return;
    nx_audio_to(N.t);
    N.au_beep_acc += N.au_beep_lvl * (N.t - N.au_beep_t);
    N.au_beep_t = N.t; N.au_beep_lvl = lvl;
}

static int16_t clamp(float v) { return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }

void nx_audio_to(int32_t t) {
#ifdef NX_TRACE
    if (!nx_sound) {                    /* no sound (t_mode): the sound clock moves on the same, generating nothing */
        if (t > N.au_t) N.au_t += (t - N.au_t) / TICK * TICK;
        N.au_beep_acc = 0; N.au_beep_t = N.au_t;
        return;
    }
#endif
    while (N.au_t + TICK <= t) {
        int k, n = N.nr[8] & 2 ? 3 : 1, c[3], l = 0, r = 0, h; float b;
        N.au_t += TICK;
        N.au_beep_acc += N.au_beep_lvl * (N.au_t - N.au_beep_t); N.au_beep_t = N.au_t;
        b = (float)N.au_beep_acc / TICK; N.au_beep_acc = 0;
        for (k = 0; k < n; k++) {
            int cl, cr;
            ay_tick(&N.ay[k], c);
            if (N.nr[9] & (0x20 << k)) cl = cr = c[0] + c[1] + c[2];            /* mono */
            else if (N.nr[8] & 0x20) { cl = c[0] + c[2]; cr = c[1] + c[2]; }    /* ACB */
            else { cl = c[0] + c[1]; cr = c[1] + c[2]; }                        /* ABC */
            if (N.aypan[k] & 2) l += cl;
            if (N.aypan[k] & 1) r += cr;
        }
        h = N.au_hp = (N.au_hp + 1) & 63;
        N.au_hist[0][h] = l + b; N.au_hist[1][h] = r + b;
        N.au_phase += NX_RATE;
        if (N.au_phase >= PASOS) {
            float sl = 0, sr = 0; const float *f; int i;
            N.au_phase -= PASOS;
            f = fir[N.au_phase * PH / NX_RATE];
            for (i = 0; i < TAPS; i++) { int q = (h - i) & 63; sl += f[i] * N.au_hist[0][q]; sr += f[i] * N.au_hist[1][q]; }
            /* quita la continua (altavoz quieto arriba) */
            N.dcl = sl - N.dclx + 0.9985f * N.dcl; N.dclx = sl;
            N.dcr = sr - N.dcrx + 0.9985f * N.dcr; N.dcrx = sr;
            if (count < NX_MAX_SAMPLES) { buf[count * 2] = clamp(N.dcl * 16); buf[count * 2 + 1] = clamp(N.dcr * 16); count++; }
        }
    }
}

void nx_audio_frame(void) { count = 0; }
#ifdef NX_TRACE
void nx_audio_set(int n) { count = n; }
#endif
