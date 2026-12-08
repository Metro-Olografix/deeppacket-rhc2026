// Prova del suono sul computer: sintetizza tutto, suona una sequenza e la salva in WAV.
//   cc -O1 -g -fsanitize=address,undefined -Imain/Source host/snd_test.c main/Source/sound.c -lm -o snd_test
//   snd_test out.wav
#include "sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t total;
static void* my_alloc(size_t n) { total += n; return malloc(n); }

int main(int argc, char** argv) {
    if (!snd_build(my_alloc, free)) { printf("build failed\n"); return 1; }
    printf("allocated %zu bytes\n", total);
    int seconds = 24, n = seconds * SND_RATE, peak = 0, clipped = 0;
    int16_t* out = calloc((size_t)n, sizeof(int16_t));
    snd_music(true);
    for (int pos = 0, k = 0; pos < n; pos += 256, k++) {
        if (k % 17 == 0) snd_request(DP_SND_SHOT, 0.32f);
        if (k % 60 == 30) snd_request((enum DpSound)((k / 60) % DP_SND_COUNT), 0.7f);
        if (k % 43 == 7) snd_request(DP_SND_BOOM, 0.42f);
        int len = n - pos < 256 ? n - pos : 256;
        snd_mix(out + pos, len);
    }
    for (int i = 0; i < n; i++) {
        int v = abs(out[i]);
        if (v > peak) peak = v;
        if (v >= 32767) clipped++;
    }
    printf("peak %d, clipped samples %d of %d\n", peak, clipped, n);
    if (argc > 1) {
        FILE* f = fopen(argv[1], "wb");
        uint32_t bytes = (uint32_t)n * 2, u32;
        uint16_t u16;
        fwrite("RIFF", 1, 4, f); u32 = 36 + bytes; fwrite(&u32, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
        u32 = 16; fwrite(&u32, 4, 1, f); u16 = 1; fwrite(&u16, 2, 1, f); fwrite(&u16, 2, 1, f);
        u32 = SND_RATE; fwrite(&u32, 4, 1, f); u32 = SND_RATE * 2; fwrite(&u32, 4, 1, f);
        u16 = 2; fwrite(&u16, 2, 1, f); u16 = 16; fwrite(&u16, 2, 1, f);
        fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(out, 2, (size_t)n, f);
        fclose(f);
    }
    free(out);
    return 0;
}
