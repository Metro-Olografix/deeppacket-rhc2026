// DEEP PACKET, versione badge: regole e disegno, senza niente che dipenda dalla piattaforma.
// Lo stesso file gira sul badge (main.c) e sul computer (host/host.c) per le prove.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Campo di gioco in verticale: il badge si tiene ruotato di 90 gradi in senso orario.
#define DP_W 240
#define DP_H 320

// Tasti, gia' tradotti dalla piattaforma.
#define DP_KEY_LEFT  (1u << 0)
#define DP_KEY_RIGHT (1u << 1)
#define DP_KEY_BOMB  (1u << 2)
#define DP_KEY_START (1u << 3)

enum DpSound {
    DP_SND_SHOT, DP_SND_BOOM, DP_SND_BIGBOOM, DP_SND_HIT, DP_SND_BOMB, DP_SND_LEAK, DP_SND_WAVE,
    DP_SND_ALARM, DP_SND_CLEAR, DP_SND_EXTRA, DP_SND_POWER, DP_SND_SHIELD, DP_SND_LOCK,
    DP_SND_CHARGE, DP_SND_BEAM, DP_SND_DIE, DP_SND_OVER, DP_SND_COUNT
};

// fb: nw x nh pixel nativi del pannello (320x240), RGB565 con i byte scambiati.
// mem: memoria di lavoro di dp_mem_size() byte (sul badge sta in PSRAM).
unsigned dp_mem_size(void);
void dp_init(uint16_t* fb, int nw, int nh, void* mem, uint32_t seed, int start_wave, bool demo);
// Avanza il gioco del tempo trascorso (a passi fissi di 1/60 s) e ridisegna tutto fb.
void dp_frame(uint32_t keys, float seconds);
bool dp_paused(void);

// Mostra per un attimo l'indicatore del volume (0..100).
void dp_show_volume(int percent);

// I 22 LED del badge (due file da 11, la seconda a ritroso) seguono il gioco: colore della rete,
// lampi su bombe ed esplosioni, allarme del boss. Valori 0..255 gia' limitati in luminosita'.
#define DP_LEDS 22
void dp_leds(uint8_t rgb[DP_LEDS][3]);

// Fornite dalla piattaforma.
void dp_platform_sound(enum DpSound sound, float volume);
void dp_platform_music(bool on);
int dp_platform_load_hi(void);
void dp_platform_save_hi(int score);
