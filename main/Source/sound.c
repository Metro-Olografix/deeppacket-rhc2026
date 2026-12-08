// DEEP PACKET, versione badge: il suono. Come nell'originale (audio.go) ogni effetto e il giro di
// musica sono sintetizzati all'avvio, senza file; qui a 22050 Hz mono invece che 44100 stereo.
// Il gioco chiede i suoni dal suo thread (snd_request), il mixer gira in un altro (snd_mix): tra i
// due c'e' solo una piccola coda a un produttore e un consumatore.
#include "sound.h"

#include <math.h>
#include <string.h>

#define SR SND_RATE
#define MASTER 1.15f // sopra 1 i picchi piu' alti vengono tagliati: sull'altoparlante del badge conta di piu' farsi sentire
#define MUSIC_VOL 0.55f
#define VOICES 6

enum { W_SINE, W_SQUARE, W_SAW, W_TRI, W_NOISE };

typedef struct { int16_t* data; int len; } Clip;
typedef struct { const int16_t* data; int len, pos, vol; } Voice;

static Clip clips[DP_SND_COUNT], music;
static Voice voices[VOICES];
static volatile bool ready, music_on;
static int music_pos;
static volatile uint32_t queue[16];
static volatile unsigned q_write, q_read;

static uint32_t noise_state = 0x1234567u;
static float noise(void) {
    noise_state = noise_state * 1664525u + 1013904223u;
    return (float)(int32_t)noise_state / 2147483648.0f;
}

static int sec(float s) { return (int)(s * SR); }

// Una nota che scivola da f0 a f1 e si spegne con exp(-decay*t), sommata in out a partire da at.
// Frequenza e inviluppo avanzano per moltiplicazione: niente pow/exp per campione.
static void tone(float* out, int cap, int at, float f0, float f1, float dur, int wave, float vol, float decay) {
    int n = sec(dur);
    if (n <= 0) return;
    float ratio = powf(f1 / f0, 1.0f / (float)n), fstep = f0 / SR;
    float env_step = expf(-decay / SR), env = 1, phase = 0;
    int attack = sec(0.004f), tail = n - n / 10;
    for (int i = 0; i < n && at + i < cap; i++) {
        phase += fstep;
        if (phase >= 1) phase -= (float)(int)phase;
        float v;
        switch (wave) {
            case W_SQUARE: v = phase < 0.5f ? 1.0f : -1.0f; break;
            case W_SAW: v = 2 * phase - 1; break;
            case W_TRI: v = 4 * fabsf(phase - 0.5f) - 1; break;
            case W_NOISE: v = noise(); break;
            default: v = sinf(6.2831853f * phase);
        }
        float e = env;
        if (i < attack) e *= (float)i / (float)attack;
        if (i > tail) e *= (float)(n - i) / (float)(n - tail);
        out[at + i] += v * vol * e;
        fstep *= ratio;
        env *= env_step;
    }
}

// Filtro passa-basso a un polo, per togliere il sibilo ai colpi di rumore.
static void lowpass(float* buf, int n, float k) {
    float y = 0;
    for (int i = 0; i < n; i++) {
        y += k * (buf[i] - y);
        buf[i] = y;
    }
}

// Un colpo di rumore filtrato, scritto all'inizio di a (che deve essere a zero).
static void noise_burst(float* a, int cap, float dur, float vol, float decay, float k) {
    tone(a, cap, 0, 200, 200, dur, W_NOISE, vol, decay);
    lowpass(a, sec(dur) < cap ? sec(dur) : cap, k);
}

static bool finish(Clip* c, const float* a, int n, void* (*alloc)(size_t)) {
    c->data = alloc((size_t)n * sizeof(int16_t));
    if (!c->data) return false;
    for (int i = 0; i < n; i++) {
        float v = a[i] > 1 ? 1 : a[i] < -1 ? -1 : a[i];
        c->data[i] = (int16_t)(v * 32000);
    }
    c->len = n;
    return true;
}

static bool build_music(float* a, int cap, void* (*alloc)(size_t)) {
    // un giro di otto battute in la minore: basso, arpeggio, cassa e charleston
    static const float roots[8] = {0, 0, -4, -2, 0, 0, 3, -2}; // A A F G A A C G
    static const float arp[8][4] = {{12, 15, 19, 24}, {12, 15, 19, 24}, {8, 12, 15, 20}, {10, 14, 17, 22},
                                    {12, 15, 19, 24}, {12, 16, 19, 24}, {15, 19, 22, 27}, {10, 14, 17, 22}};
    const float step = 60.0f / 126.0f / 4; // un sedicesimo a 126 bpm
    int total = sec(step * 16 * 8);
    if (total > cap) total = cap;
    memset(a, 0, (size_t)total * sizeof(float));
    for (int b = 0; b < 8; b++)
        for (int s = 0; s < 16; s++) {
            int at = sec(step * (float)(b * 16 + s));
            if (s % 2 == 0) {
                float f = 55 * powf(2, roots[b] / 12);
                if (s % 8 == 6) f *= 2;
                tone(a, total, at, f, f, step * 1.7f, W_SAW, 0.17f, 5);
            }
            if (s % 4 != 3) {
                float f = 55 * powf(2, (arp[b][(s + b) % 4] + 12) / 12);
                tone(a, total, at, f, f, step * 0.9f, W_SQUARE, 0.045f, 10);
            }
            if (s % 4 == 0) tone(a, total, at, 150, 42, 0.12f, W_SINE, 0.36f, 14);
            if (s % 4 == 2) tone(a, total, at, 200, 200, 0.03f, W_NOISE, 0.07f, 60);
        }
    lowpass(a, total, 0.8f); // 0.55 a 44100 Hz
    return finish(&music, a, total, alloc);
}

bool snd_build(void* (*alloc)(size_t), void (*release)(void*)) {
    int cap = sec(60.0f / 126.0f / 4 * 16 * 8) + 16; // il pezzo piu' lungo e' la musica
    float* a = alloc((size_t)cap * sizeof(float));
    if (!a) return false;
    bool ok = true;

#define BEGIN(dur) int n = sec(dur); memset(a, 0, (size_t)n * sizeof(float))
#define END(id) ok = ok && finish(&clips[id], a, n, alloc)
    { BEGIN(0.09f); tone(a, n, 0, 1250, 320, 0.09f, W_SQUARE, 0.20f, 16); END(DP_SND_SHOT); }
    { BEGIN(0.07f); noise_burst(a, n, 0.07f, 0.5f, 30, 0.6f); tone(a, n, 0, 520, 260, 0.06f, W_TRI, 0.25f, 20); END(DP_SND_HIT); }
    { BEGIN(0.32f); noise_burst(a, n, 0.32f, 0.9f, 9, 0.33f); tone(a, n, 0, 210, 45, 0.28f, W_SINE, 0.6f, 8); END(DP_SND_BOOM); }
    { BEGIN(1.1f); noise_burst(a, n, 1.1f, 1.0f, 3.2f, 0.17f); tone(a, n, 0, 140, 28, 1.0f, W_SAW, 0.5f, 3); END(DP_SND_BIGBOOM); }
    { BEGIN(0.9f); noise_burst(a, n, 0.9f, 0.9f, 4, 0.26f); tone(a, n, 0, 700, 60, 0.8f, W_SAW, 0.4f, 3.5f); END(DP_SND_DIE); }
    { BEGIN(0.3f); static const float f[4] = {523.25f, 659.25f, 783.99f, 1046.5f};
      for (int i = 0; i < 4; i++) { tone(a, n, sec((float)i * 0.055f), f[i], f[i], 0.12f, W_SQUARE, 0.20f, 9); }
      END(DP_SND_POWER); }
    { BEGIN(0.33f); static const float f[3] = {392, 587.33f, 880};
      for (int i = 0; i < 3; i++) { tone(a, n, sec((float)i * 0.07f), f[i], f[i] * 1.01f, 0.18f, W_TRI, 0.32f, 7); }
      END(DP_SND_SHIELD); }
    { BEGIN(0.9f); noise_burst(a, n, 0.9f, 1.0f, 4, 0.14f); tone(a, n, 0, 90, 30, 0.8f, W_SINE, 0.9f, 3);
      tone(a, n, 0, 1800, 200, 0.35f, W_SAW, 0.22f, 8); END(DP_SND_BOMB); }
    { BEGIN(0.9f); tone(a, n, 0, 180, 1400, 0.9f, W_SAW, 0.16f, 0.2f); END(DP_SND_CHARGE); }
    { BEGIN(0.7f); noise_burst(a, n, 0.7f, 0.28f, 0.8f, 0.75f); tone(a, n, 0, 95, 80, 0.7f, W_SQUARE, 0.26f, 0.6f); END(DP_SND_BEAM); }
    { BEGIN(0.33f); static const float f[3] = {440, 311, 220};
      for (int i = 0; i < 3; i++) { tone(a, n, sec((float)i * 0.09f), f[i], f[i], 0.14f, W_SQUARE, 0.24f, 8); }
      END(DP_SND_LOCK); }
    { BEGIN(0.47f); static const float f[4] = {329.63f, 392, 493.88f, 659.25f};
      for (int i = 0; i < 4; i++) { tone(a, n, sec((float)i * 0.1f), f[i], f[i], 0.16f, W_TRI, 0.30f, 6); }
      END(DP_SND_WAVE); }
    { BEGIN(1.2f); for (int i = 0; i < 6; i++) { float f = i % 2 ? 349.23f : 440.0f; tone(a, n, sec((float)i * 0.2f), f, f, 0.2f, W_SQUARE, 0.20f, 2); } END(DP_SND_ALARM); }
    { BEGIN(0.55f); static const float f[6] = {523.25f, 659.25f, 783.99f, 659.25f, 783.99f, 1046.5f};
      for (int i = 0; i < 6; i++) { tone(a, n, sec((float)i * 0.08f), f[i], f[i], 0.14f, W_SQUARE, 0.18f, 7); }
      END(DP_SND_CLEAR); }
    { BEGIN(0.3f); tone(a, n, 0, 160, 70, 0.3f, W_SAW, 0.35f, 6); END(DP_SND_LEAK); }
    { BEGIN(0.38f); tone(a, n, 0, 880, 880, 0.12f, W_TRI, 0.3f, 6); tone(a, n, sec(0.12f), 1318.5f, 1318.5f, 0.25f, W_TRI, 0.3f, 5); END(DP_SND_EXTRA); }
    { BEGIN(1.25f); static const float f[4] = {392, 329.63f, 261.63f, 196};
      for (int i = 0; i < 4; i++) { tone(a, n, sec((float)i * 0.3f), f[i], f[i] * 0.98f, 0.34f, W_TRI, 0.32f, 3); }
      END(DP_SND_OVER); }
#undef BEGIN
#undef END

    ok = ok && build_music(a, cap, alloc);
    release(a);
    ready = ok;
    return ok;
}

void snd_request(enum DpSound sound, float volume) {
    if (!ready || (unsigned)sound >= DP_SND_COUNT) return;
    unsigned w = q_write;
    if (w - q_read >= 16) return; // coda piena: il suono si perde
    queue[w % 16] = ((uint32_t)sound << 16) | (uint32_t)(volume * 256);
    q_write = w + 1;
}

void snd_music(bool on) { music_on = on; }

bool snd_mix(int16_t* out, int n) {
    if (!ready) {
        memset(out, 0, (size_t)n * sizeof(int16_t));
        return false;
    }
    while (q_read != q_write) {
        uint32_t r = queue[q_read % 16];
        q_read = q_read + 1;
        const Clip* c = &clips[r >> 16];
        int slot = 0, most = -1;
        for (int i = 0; i < VOICES; i++) { // una voce libera, altrimenti quella piu' avanti
            if (!voices[i].data) { slot = i; break; }
            if (voices[i].pos > most) { most = voices[i].pos; slot = i; }
        }
        voices[slot] = (Voice){c->data, c->len, 0, (int)(r & 0xFFFF)};
    }
    bool active = music_on;
    const int music_vol = (int)(MUSIC_VOL * 256), master = (int)(MASTER * 256);
    for (int i = 0; i < n; i++) {
        int32_t acc = 0;
        if (music_on) {
            acc += music.data[music_pos] * music_vol;
            if (++music_pos >= music.len) music_pos = 0;
        }
        for (int v = 0; v < VOICES; v++) {
            Voice* vc = &voices[v];
            if (!vc->data) continue;
            acc += vc->data[vc->pos] * vc->vol;
            if (++vc->pos >= vc->len) vc->data = NULL;
        }
        acc = (acc >> 8) * master >> 8;
        out[i] = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
    }
    for (int v = 0; v < VOICES; v++)
        if (voices[v].data) active = true;
    return active;
}

void snd_release(void (*release)(void*)) {
    ready = false;
    music_on = false;
    for (int i = 0; i < DP_SND_COUNT; i++) {
        if (clips[i].data) release(clips[i].data);
        clips[i].data = NULL;
    }
    if (music.data) release(music.data);
    music.data = NULL;
    memset(voices, 0, sizeof(voices));
}
