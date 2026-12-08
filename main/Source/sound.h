// DEEP PACKET, versione badge: effetti e musica sintetizzati, piu' il mixer.
#pragma once

#include "game.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SND_RATE 22050 // Hz, mono, 16 bit

// Sintetizza tutti i suoni (qualche decimo di secondo, circa 1,2 MB presi con alloc). Finche' non
// ha finito, le richieste vengono ignorate.
bool snd_build(void* (*alloc)(size_t), void (*release)(void*));
// Dal thread del gioco.
void snd_request(enum DpSound sound, float volume);
void snd_music(bool on);
// Dal thread dell'audio: riempie out con n campioni. Falso se e' tutto silenzio.
bool snd_mix(int16_t* out, int n);
// Alla chiusura, dopo aver fermato il thread dell'audio.
void snd_release(void (*release)(void*));
