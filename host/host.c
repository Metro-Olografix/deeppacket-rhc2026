// Banco di prova sul computer: fa girare il gioco senza badge e salva fotogrammi in PPM.
//   cc -O1 -g -fsanitize=address,undefined -Imain/Source host/host.c main/Source/game.c -lm -o dp_host
//   dp_host <cartella> <onda iniziale> <demo 0|1> <fotogrammi> <ogni quanti salvare> [fps]
#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int sounds[DP_SND_COUNT];
void dp_platform_sound(enum DpSound s, float v) { (void)v; sounds[s]++; }
void dp_platform_music(bool on) { (void)on; }
int dp_platform_load_hi(void) { return 12340; }
void dp_platform_save_hi(int s) { printf("save hi %d\n", s); }

#define NW 320
#define NH 240
static uint16_t fb[NW * NH], prev[NW * NH];

static void save(const char* dir, int n) {
    char path[512];
    snprintf(path, sizeof(path), "%s/f%05d.ppm", dir, n);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", DP_W, DP_H);
    for (int y = 0; y < DP_H; y++)
        for (int x = 0; x < DP_W; x++) {
            uint16_t v = fb[x * NW + (NW - 1 - y)];
            v = (uint16_t)((v >> 8) | (v << 8));
            unsigned char rgb[3] = {(unsigned char)((v >> 11) << 3), (unsigned char)(((v >> 5) & 0x3F) << 2), (unsigned char)((v & 0x1F) << 3)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}

int main(int argc, char** argv) {
    if (argc < 6) return 2;
    const char* dir = argv[1];
    int wave = atoi(argv[2]), demo = atoi(argv[3]), frames = atoi(argv[4]), every = atoi(argv[5]);
    float fps = argc > 6 ? (float)atof(argv[6]) : 36.0f;
    void* mem = malloc(dp_mem_size());
    printf("mem %u bytes\n", dp_mem_size());
    dp_init(fb, NW, NH, mem, 42, wave, demo);
    long tiles = 0;
    for (int i = 1; i <= frames; i++) {
        uint32_t keys = 0;
        if (!demo) { // un giocatore finto: parte, va avanti e indietro, ogni tanto una bomba
            if (i == 20) keys |= DP_KEY_START;
            if ((i / 50) % 2) keys |= DP_KEY_LEFT; else keys |= DP_KEY_RIGHT;
            if (i % 400 == 399) keys |= DP_KEY_BOMB;
        }
        dp_frame(keys, 1.0f / fps);
        for (int ty = 0; ty < NH / 8; ty++) // quante piastrelle 16x8 cambiano: il costo sul badge
            for (int tx = 0; tx < NW / 16; tx++)
                for (int r = 0; r < 8; r++)
                    if (memcmp(&fb[(ty * 8 + r) * NW + tx * 16], &prev[(ty * 8 + r) * NW + tx * 16], 32)) { tiles++; break; }
        memcpy(prev, fb, sizeof(fb));
        if (every && i % every == 0) save(dir, i);
    }
    printf("avg changed tiles/frame: %ld of 600\n", tiles / frames);
    free(mem);
    return 0;
}
