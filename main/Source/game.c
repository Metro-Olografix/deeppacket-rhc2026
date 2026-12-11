// DEEP PACKET, versione badge. Traduzione in C di software/deeppacket (Go + Ebiten).
// Sei la sentinella sul firewall: il traffico ostile scende in formazione e si tuffa su di te.
// Quello che passa la linea del firewall costa integrita' della rete.
//
// Differenze dall'originale: campo 240x320 invece di 270x480 (le quote verticali sono a 2/3, le
// velocita' verticali pure, cosi' i tempi restano quelli), niente bagliori, bloom, effetto tubo,
// nebulose e flussi di cifre (su questo schermo ogni pixel che cambia costa tempo di SPI), sprite
// non ruotati, fuoco automatico.
#include "game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W DP_W
#define H DP_H
#define DT (1.0f / 60.0f)
#define PI 3.14159265f
#define FIRE_Y (H - 20)
#define PLAYER_Y (FIRE_Y - 22)
#define GRID_COLS 8
#define GRID_ROWS 5

typedef uint32_t Rgb; // 0xRRGGBB

#define C_WHITE  0xffffffu
#define C_CYAN   0x4fe3ffu
#define C_ICE    0x8de8ffu
#define C_PINK   0xff3df2u
#define C_YELLOW 0xfff36bu
#define C_ORANGE 0xff9d2eu
#define C_RED    0xff4d4du
#define C_GREEN  0x39ff9au
#define C_DIM    0x6f7fb0u
#define C_TEAL   0x1fd4b0u
#define C_MINT   0x8dffc4u

// ── disegno di base ────────────────────────────────────────────────────────

static uint16_t* fb;
static int nw, nh;

// RGB565 con i byte scambiati, come lo vuole il pannello.
static inline uint16_t c565(Rgb h) {
    uint16_t v = (uint16_t)((((h >> 16) & 0xF8) << 8) | (((h >> 8) & 0xFC) << 3) | ((h & 0xFF) >> 3));
    return (uint16_t)((v >> 8) | (v << 8));
}

// Il colore attenuato: lo sfondo e' nero, quindi la trasparenza e' solo meno luce.
static uint16_t ca(Rgb h, float a) {
    if (a >= 1.0f) return c565(h);
    if (a <= 0.0f) return 0;
    uint32_t r = (uint32_t)((float)((h >> 16) & 0xFF) * a);
    uint32_t g = (uint32_t)((float)((h >> 8) & 0xFF) * a);
    uint32_t b = (uint32_t)((float)(h & 0xFF) * a);
    return c565((r << 16) | (g << 8) | b);
}

static Rgb lerp_rgb(Rgb a, Rgb b, float t) {
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
    int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    int r = ar + (int)((float)(br - ar) * t), g = ag + (int)((float)(bg - ag) * t), bl = ab + (int)((float)(bb - ab) * t);
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

// Coordinate di gioco -> pixel nativi: nx = nw-1-y, ny = x.
static inline void px(int x, int y, uint16_t c) {
    if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) fb[x * nw + (nw - 1 - y)] = c;
}

static void rect(int x, int y, int w, int h, uint16_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    for (int i = 0; i < w; i++) {
        uint16_t* p = fb + (x + i) * nw + (nw - (y + h));
        for (int j = 0; j < h; j++) p[j] = c;
    }
}

static inline int rnd(float v) { return (int)floorf(v + 0.5f); }

static void rectf(float x, float y, float w, float h, uint16_t c) {
    rect(rnd(x), rnd(y), rnd(w) < 1 ? 1 : rnd(w), rnd(h) < 1 ? 1 : rnd(h), c);
}

static void disc(float cx, float cy, float r, uint16_t c) {
    if (r <= 0) return;
    int ir = (int)(r + 0.5f), x0 = rnd(cx), y0 = rnd(cy);
    if (ir < 1) { px(x0, y0, c); return; }
    for (int dy = -ir; dy <= ir; dy++) {
        float d2 = r * r - (float)(dy * dy);
        int hw = d2 > 0 ? (int)sqrtf(d2) : 0;
        rect(x0 - hw, y0 + dy, 2 * hw + 1, 1, c);
    }
}

static void circle(float cx, float cy, float r, uint16_t c) {
    int x0 = rnd(cx), y0 = rnd(cy), x = (int)(r + 0.5f), y = 0, err = 1 - x;
    if (x <= 0) return;
    if (y0 + x < 0 || y0 - x >= H || x0 + x < 0 || x0 - x >= W) return;
    while (x >= y) {
        px(x0 + x, y0 + y, c); px(x0 - x, y0 + y, c); px(x0 + x, y0 - y, c); px(x0 - x, y0 - y, c);
        px(x0 + y, y0 + x, c); px(x0 - y, y0 + x, c); px(x0 + y, y0 - x, c); px(x0 - y, y0 - x, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

static void line(float fx0, float fy0, float fx1, float fy1, uint16_t c) {
    int x0 = rnd(fx0), y0 = rnd(fy0), x1 = rnd(fx1), y1 = rnd(fy1);
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (int n = 0; n < 800; n++) {
        px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// ── font 5x7 ───────────────────────────────────────────────────────────────

static const struct { char ch; const char* rows; } FONT[] = {
    {'0', "01110/10001/10011/10101/11001/10001/01110"}, {'1', "00100/01100/00100/00100/00100/00100/01110"},
    {'2', "01110/10001/00001/00010/00100/01000/11111"}, {'3', "11110/00001/00001/01110/00001/00001/11110"},
    {'4', "00010/00110/01010/10010/11111/00010/00010"}, {'5', "11111/10000/11110/00001/00001/10001/01110"},
    {'6', "00110/01000/10000/11110/10001/10001/01110"}, {'7', "11111/00001/00010/00100/01000/01000/01000"},
    {'8', "01110/10001/10001/01110/10001/10001/01110"}, {'9', "01110/10001/10001/01111/00001/00010/01100"},
    {'A', "01110/10001/10001/11111/10001/10001/10001"}, {'B', "11110/10001/10001/11110/10001/10001/11110"},
    {'C', "01110/10001/10000/10000/10000/10001/01110"}, {'D', "11100/10010/10001/10001/10001/10010/11100"},
    {'E', "11111/10000/10000/11110/10000/10000/11111"}, {'F', "11111/10000/10000/11110/10000/10000/10000"},
    {'G', "01110/10001/10000/10111/10001/10001/01111"}, {'H', "10001/10001/10001/11111/10001/10001/10001"},
    {'I', "01110/00100/00100/00100/00100/00100/01110"}, {'J', "00111/00010/00010/00010/00010/10010/01100"},
    {'K', "10001/10010/10100/11000/10100/10010/10001"}, {'L', "10000/10000/10000/10000/10000/10000/11111"},
    {'M', "10001/11011/10101/10101/10001/10001/10001"}, {'N', "10001/11001/10101/10011/10001/10001/10001"},
    {'O', "01110/10001/10001/10001/10001/10001/01110"}, {'P', "11110/10001/10001/11110/10000/10000/10000"},
    {'Q', "01110/10001/10001/10001/10101/10010/01101"}, {'R', "11110/10001/10001/11110/10100/10010/10001"},
    {'S', "01111/10000/10000/01110/00001/00001/11110"}, {'T', "11111/00100/00100/00100/00100/00100/00100"},
    {'U', "10001/10001/10001/10001/10001/10001/01110"}, {'V', "10001/10001/10001/10001/10001/01010/00100"},
    {'W', "10001/10001/10001/10101/10101/11011/10001"}, {'X', "10001/10001/01010/00100/01010/10001/10001"},
    {'Y', "10001/10001/01010/00100/00100/00100/00100"}, {'Z', "11111/00001/00010/00100/01000/10000/11111"},
    {'.', "00000/00000/00000/00000/00000/01100/01100"}, {',', "00000/00000/00000/00000/01100/00100/01000"},
    {':', "00000/01100/01100/00000/01100/01100/00000"}, {'!', "00100/00100/00100/00100/00100/00000/00100"},
    {'?', "01110/10001/00001/00010/00100/00000/00100"}, {'-', "00000/00000/00000/11111/00000/00000/00000"},
    {'+', "00000/00100/00100/11111/00100/00100/00000"}, {'/', "00001/00010/00010/00100/01000/01000/10000"},
    {'%', "11001/11010/00010/00100/01000/01011/10011"}, {'x', "00000/00000/10001/01010/00100/01010/10001"},
    {'\'', "00100/00100/01000/00000/00000/00000/00000"}, {'=', "00000/00000/11111/00000/11111/00000/00000"},
};

static uint8_t glyph[128][7];

static void init_font(void) {
    memset(glyph, 0, sizeof(glyph));
    for (unsigned i = 0; i < sizeof(FONT) / sizeof(FONT[0]); i++) {
        const char* r = FONT[i].rows;
        int x = 0, y = 0;
        for (; *r; r++) {
            if (*r == '/') { x = 0; y++; continue; }
            if (*r == '1') glyph[(int)FONT[i].ch][y] |= (uint8_t)(0x10 >> x);
            x++;
        }
    }
}

static int text_w(const char* s, int scale) {
    int n = (int)strlen(s);
    return n ? n * 6 * scale - scale : 0;
}

static void text(const char* s, int x, int y, int scale, uint16_t c) {
    if (c == 0) return;
    for (; *s; s++, x += 6 * scale) {
        int ch = (unsigned char)*s;
        if (ch >= 'a' && ch <= 'z' && ch != 'x') ch -= 32;
        if (ch >= 128) continue;
        for (int j = 0; j < 7; j++) {
            uint8_t row = glyph[ch][j];
            for (int i = 0; row && i < 5; i++)
                if (row & (0x10 >> i)) rect(x + i * scale, y + j * scale, scale, scale, c);
        }
    }
}

static void text_c(const char* s, float cx, float y, int scale, uint16_t c) { text(s, rnd(cx) - text_w(s, scale) / 2, rnd(y), scale, c); }
static void text_r(const char* s, float rx, float y, int scale, uint16_t c) { text(s, rnd(rx) - text_w(s, scale), rnd(y), scale, c); }

// ── sprite ─────────────────────────────────────────────────────────────────

#define SPR_W 16
#define SPR_MAXH 15

typedef struct {
    const char* keys;          // i caratteri della griglia, nell'ordine dei colori
    Rgb col_a[6], col_b[6];    // tavolozze dei due fotogrammi (col_b[0] == 0: uguale ad a)
    const char* a[SPR_MAXH];   // meta' sinistra, il resto e' specchiato
    const char* b[SPR_MAXH];   // secondo fotogramma (b[0] == NULL: uguale ad a)
} SpriteDef;

typedef struct {
    int h;
    uint8_t pix[2][SPR_MAXH][SPR_W];
    uint16_t pal[2][8];
} Sprite;

enum { K_PROBE, K_WORM, K_TROJAN, K_LOCKER, K_BOT, KIND_COUNT };

static const struct { const char* name; int hp, pts; float r; Rgb col; } KINDS[KIND_COUNT] = {
    {"PROBE", 1, 50, 6, 0x39ff9a}, {"WORM", 1, 80, 6, 0xffb02e}, {"TROJAN", 2, 120, 7, 0x4aa8ff},
    {"LOCKER", 3, 200, 7, 0xff3df2}, {"BOT", 1, 40, 5, 0xff4d4d},
};

static const SpriteDef DEF_PLAYER = {
    "CWBDF", {0x18b6d9, 0xe8f6ff, 0x2b6cff, 0xff9d2e, 0xffd34d}, {0},
    {".......C", "......CW", "......CW", ".....CWW", ".....CWB", "....CWWB", "..C.CWBB", "..C.CWWB", ".CCCWWWW", ".CWCWWDW",
     "CWWWWWDW", "CWWCWWWW", "CC..CWWC", "....FF..", ".....F.."},
    {".......C", "......CW", "......CW", ".....CWW", ".....CWB", "....CWWB", "..C.CWBB", "..C.CWWB", ".CCCWWWW", ".CWCWWDW",
     "CWWWWWDW", "CWWCWWWW", "CC..CWWC", ".....F..", "........"},
};

static const SpriteDef DEF_ENEMY[KIND_COUNT] = {
    [K_PROBE] = {"OGLEP", {0x0b6b4a, 0x1fd47e, 0x8dffc4, 0xffffff, 0xff2a55}, {0},
        {"......OO", "....OOGG", "...OGGGG", "..OGGLLL", ".OGGLLEE", ".OGGLEEP", ".OGGLLEE", "..OGGLLL", "...OGGGG", "..O.OOGG", ".O...OOO", "O.....O."},
        {"......OO", "....OOGG", "...OGGGG", "..OGGLLL", ".OGGLLEE", ".OGGLEEP", ".OGGLLEE", "..OGGLLL", "...OGGGG", "...OOOGG", "..O..OOO", "..O...O."}},
    [K_WORM] = {"OYSEP", {0x8a4a00, 0xffb02e, 0xfff09a, 0xffffff, 0x241000}, {0},
        {"....OOOO", "..OOYYYY", ".OYYYYSS", ".OYEEYSS", "OYYEPYYY", "OYYYYYYY", "OYSSYYYY", ".OYYYYOO", ".OOYYO..", "..OOOO..", "...O.O..", "..O...O."},
        {"....OOOO", "..OOYYYY", ".OYYYYSS", ".OYEEYSS", "OYYEPYYY", "OYYYYYYY", "OYSSYYYY", ".OYYYYOO", ".OOYYO..", "..OOOO..", "..O...O.", "...O.O.."}},
    [K_TROJAN] = {"OBLC", {0x12306b, 0x2f7dff, 0x9fd0ff, 0xff3b3b}, {0x12306b, 0x2f7dff, 0x9fd0ff, 0xffd0a0},
        {"...OOOOO", "..OBBBBB", ".OBLLLLL", ".OBLBBBB", ".OBLBBCC", ".OBLBCCC", ".OBLBBCC", ".OBBLBBB", "..OBBLLL", "...OBBBB", "....OOBB", "......OO"},
        {NULL}},
    [K_LOCKER] = {"SOMLK", {0xc9d4e8, 0x6b0d63, 0xe02bd3, 0xff9cf7, 0x2a0528}, {0xffffff, 0x6b0d63, 0xe02bd3, 0xff9cf7, 0xfff36b},
        {"....SSSS", "...SS...", "..SS....", "..SS....", "..SS....", ".OOOOOOO", ".OMMMMMM", ".OMLMMMM", ".OMLMMKK", ".OMLMMKK", ".OMMMMMK", ".OMMMMMM", ".OOOOOOO"},
        {NULL}},
    [K_BOT] = {"ORE", {0x7a1010, 0xff4d4d, 0xfff36b}, {0},
        {"O.....OO", ".O...ORR", "..O.ORRR", "...ORREE", "OOORRREE", "...ORRRR", "..O.ORRR", ".O...OOO", "O......."},
        {"......OO", "O....ORR", ".O..ORRR", "..OORREE", "...ORREE", "OOORRRRR", "...OORRR", "..O..OOO", ".O......"}},
};

static Sprite spr_player, spr_enemy[KIND_COUNT];

static void build_sprite(Sprite* s, const SpriteDef* d) {
    memset(s, 0, sizeof(*s));
    while (s->h < SPR_MAXH && d->a[s->h]) s->h++;
    for (int f = 0; f < 2; f++) {
        const char* const* rows = (f == 1 && d->b[0]) ? d->b : d->a;
        const Rgb* cols = (f == 1 && d->col_b[0]) ? d->col_b : d->col_a;
        for (int k = 0; d->keys[k]; k++) s->pal[f][k + 1] = c565(cols[k]) ? c565(cols[k]) : 1;
        for (int y = 0; y < s->h; y++)
            for (int x = 0; x < 8; x++) {
                uint8_t idx = 0; // strchr non e' tra le funzioni che il firmware esporta alle app
                for (int k = 0; d->keys[k]; k++)
                    if (d->keys[k] == rows[y][x]) idx = (uint8_t)(k + 1);
                s->pix[f][y][x] = idx;
                s->pix[f][y][SPR_W - 1 - x] = idx;
            }
    }
}

// Disegna lo sprite centrato su (cx, cy). white: la sagoma tutta bianca (colpito).
static void sprite(const Sprite* s, int frame, float cx, float cy, bool white) {
    int x0 = rnd(cx) - SPR_W / 2, y0 = rnd(cy) - s->h / 2;
    if (x0 <= -SPR_W || x0 >= W || y0 <= -SPR_MAXH || y0 >= H) return;
    uint16_t wh = 0xFFFF;
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < SPR_W; x++) {
            uint8_t i = s->pix[frame][y][x];
            if (i) px(x0 + x, y0 + y, white ? wh : s->pal[frame][i]);
        }
}

// A meta' grandezza, per le vite rimaste.
static void sprite_half(const Sprite* s, int frame, int cx, int cy) {
    for (int y = 0; y < s->h; y += 2)
        for (int x = 0; x < SPR_W; x += 2) {
            uint8_t i = s->pix[frame][y][x];
            if (i) px(cx - 4 + x / 2, cy - s->h / 4 + y / 2, s->pal[frame][i]);
        }
}

// ── percorsi (Catmull-Rom, percorsi a velocita' costante) ──────────────────

#define PATH_PER 12
#define PATH_MAXPTS 6
#define PATH_N ((PATH_MAXPTS - 1) * PATH_PER + 1)

typedef struct {
    float x[PATH_N], y[PATH_N], cum[PATH_N];
    int n;
    float total;
} Path;

static float catmull(float a, float b, float c, float d, float t) {
    float t2 = t * t, t3 = t2 * t;
    return 0.5f * ((2 * b) + (-a + c) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (-a + 3 * b - 3 * c + d) * t3);
}

static void path_build(Path* p, const float pts[][2], int np) {
    p->n = 0;
    for (int i = 0; i < np - 1; i++) {
        const float* p0 = pts[i > 0 ? i - 1 : 0];
        const float* p1 = pts[i];
        const float* p2 = pts[i + 1];
        const float* p3 = pts[i + 2 < np ? i + 2 : np - 1];
        for (int s = 0; s < PATH_PER; s++) {
            float t = (float)s / PATH_PER;
            p->x[p->n] = catmull(p0[0], p1[0], p2[0], p3[0], t);
            p->y[p->n] = catmull(p0[1], p1[1], p2[1], p3[1], t);
            p->n++;
        }
    }
    p->x[p->n] = pts[np - 1][0];
    p->y[p->n] = pts[np - 1][1];
    p->n++;
    p->cum[0] = 0;
    for (int i = 1; i < p->n; i++) {
        float dx = p->x[i] - p->x[i - 1], dy = p->y[i] - p->y[i - 1];
        p->cum[i] = p->cum[i - 1] + sqrtf(dx * dx + dy * dy);
    }
    p->total = p->cum[p->n - 1];
}

static void path_at(const Path* p, float d, float* ox, float* oy) {
    if (d <= 0) { *ox = p->x[0]; *oy = p->y[0]; return; }
    if (d >= p->total) { *ox = p->x[p->n - 1]; *oy = p->y[p->n - 1]; return; }
    int lo = 0, hi = p->n - 1;
    while (hi - lo > 1) {
        int mid = (lo + hi) / 2;
        if (p->cum[mid] <= d) lo = mid; else hi = mid;
    }
    float span = p->cum[hi] - p->cum[lo];
    float t = span > 0 ? (d - p->cum[lo]) / span : 0;
    *ox = p->x[lo] + (p->x[hi] - p->x[lo]) * t;
    *oy = p->y[lo] + (p->y[hi] - p->y[lo]) * t;
}

// ── stato ──────────────────────────────────────────────────────────────────

enum { ST_TITLE, ST_PLAY, ST_OVER };
enum { E_WAIT, E_ENTER, E_FORM, E_DIVE, E_RETURN };
enum { PW_POWER, PW_SHIELD, PW_BOMB };

typedef struct {
    float x, y, respawn, invuln, cool, locked, lean;
    bool alive, shield;
    int level;
} Player;

typedef struct { float x, y, vx, vy; bool dead; } Shot;

typedef struct {
    bool used, dead;
    int kind, hp, col, row, state, shots, beam;
    float x, y, delay, dist, speed, t, x0, dir, flash, phase;
} Enemy;

typedef struct { float x, y, vx, vy, life, max, drag; int size; Rgb col; } Particle;
typedef struct { float x, y, r, vr, life, max; Rgb col; } Ring;
typedef struct { float x, y, life; char text[20]; Rgb col; int scale; } Popup;
typedef struct { float x, y, t; int kind; bool dead; } Power;
typedef struct { float x, y, speed, b, tw; } Star;

typedef struct {
    bool on;
    float x, y, t, fire_t, burst_t, spawn_t, flash, dying, ang;
    int hp, max_hp, nodes[4], node_max, tier;
} Boss;

#define MAX_SHOTS 24
#define MAX_ESHOTS 96
#define MAX_ENEMIES 56
#define MAX_PARTS 260
#define MAX_RINGS 16
#define MAX_POPUPS 10
#define MAX_POWERS 4
#define MAX_STARS 40

typedef struct {
    int state, tick;
    float time;
    bool demo, paused;

    Player player;
    Shot shots[MAX_SHOTS]; int n_shots;
    Shot eshots[MAX_ESHOTS]; int n_eshots;
    Enemy enemies[MAX_ENEMIES];
    Path paths[MAX_ENEMIES];
    Particle parts[MAX_PARTS]; int n_parts;
    Ring rings[MAX_RINGS]; int n_rings;
    Popup popups[MAX_POPUPS]; int n_popups;
    Power powers[MAX_POWERS]; int n_powers;
    Boss boss;
    Star stars[MAX_STARS];

    int wave, score, hi, lives, bombs, combo, next_life, start_at;
    float integr, combo_t;
    float dive_t, fire_t, banner, banner_d, clear_t, over_t, title_t, shake, flash;
    char banner_a[24], banner_b[24];
    const char* over_why;
    bool boss_banner;

    uint32_t keys, prev_keys;
    float acc;

    int vol;
    float vol_t;
    Rgb led_col;      // l'ultimo evento, per il lampo dei LED
    float led_pulse;
} Game;

static Game* g;

unsigned dp_mem_size(void) { return sizeof(Game); }
bool dp_paused(void) { return g && g->paused; }

static float frand(void) { return (float)(rand() & 0x7FFF) / 32768.0f; }
static int irand(int n) { return n > 0 ? rand() % n : 0; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static float signf(float v) { return v < 0 ? -1.0f : v > 0 ? 1.0f : 0.0f; }
static float hyp(float dx, float dy) { return sqrtf(dx * dx + dy * dy); }
static int imin(int a, int b) { return a < b ? a : b; }

// ── effetti ────────────────────────────────────────────────────────────────

static void add_part(float x, float y, float vx, float vy, float life, int size, float drag, Rgb col) {
    if (g->n_parts >= MAX_PARTS) return;
    g->parts[g->n_parts++] = (Particle){x, y, vx, vy, life, life, drag, size, col};
}

static void burst(float x, float y, int n, Rgb col, float speed, float life) {
    for (int i = 0; i < n; i++) {
        float a = frand() * 2 * PI, v = speed * (0.25f + 0.75f * frand());
        Rgb c = irand(4) == 0 ? C_WHITE : col;
        add_part(x, y, cosf(a) * v, sinf(a) * v, life * (0.5f + 0.5f * frand()), 1 + irand(2), 2.2f, c);
    }
}

static void ring(float x, float y, float vr, float life, Rgb col) {
    if (g->n_rings < MAX_RINGS) g->rings[g->n_rings++] = (Ring){x, y, 2, vr, life, life, col};
}

static void popup(float x, float y, const char* s, Rgb col, int scale) {
    if (g->n_popups >= MAX_POPUPS) {
        memmove(&g->popups[0], &g->popups[1], sizeof(Popup) * (MAX_POPUPS - 1));
        g->n_popups = MAX_POPUPS - 1;
    }
    Popup* p = &g->popups[g->n_popups++];
    *p = (Popup){.x = x, .y = y, .life = 1.1f, .col = col, .scale = scale};
    snprintf(p->text, sizeof(p->text), "%s", s);
}

static void popup_int(float x, float y, const char* fmt, int v, Rgb col, int scale) {
    char buf[20];
    snprintf(buf, sizeof(buf), fmt, v);
    popup(x, y, buf, col, scale);
}

static void explode(float x, float y, Rgb col, bool big) {
    if (big) {
        burst(x, y, 50, col, 170, 0.9f);
        ring(x, y, 130, 0.5f, col);
        ring(x, y, 80, 0.7f, C_WHITE);
        g->shake = fmaxf(g->shake, 0.45f);
        return;
    }
    burst(x, y, 14, col, 105, 0.55f);
    ring(x, y, 75, 0.3f, col);
}

static int combo_mult(void) {
    int m = g->combo <= 0 ? 1 : 1 + (g->combo - 1) / 3;
    return imin(m, 8);
}

static void add_score(int n) {
    g->score += n;
    if (g->score > g->hi) g->hi = g->score;
    if (g->score >= g->next_life) {
        g->next_life += 60000;
        g->lives++;
        dp_platform_sound(DP_SND_EXTRA, 0.7f);
        popup(W / 2, 150, "EXTRA SENTINEL", C_MINT, 1);
    }
}

// ── ondate ─────────────────────────────────────────────────────────────────

static const char* const WAVE_NAMES[] = {"PORT SCAN", "PHISHING RUN", "WORM OUTBREAK", "BOTNET SURGE"};
static const int COL_ORDER[GRID_COLS] = {3, 4, 2, 5, 1, 6, 0, 7}; // una fila si riempie dal centro

// Dove si trova adesso il posto (c, r) della formazione: la griglia ondeggia e respira.
static void slot_pos(int c, int r, float* x, float* y) {
    float sway = sinf(g->time * 0.8f) * 10, breath = 1 + 0.045f * sinf(g->time * 1.6f);
    *x = W / 2 + sway + ((float)c - 3.5f) * 24 * breath;
    *y = 44 + (float)r * 17 + 2.0f * sinf(g->time * 1.6f + (float)c * 0.6f);
}

static Enemy* new_enemy(void) {
    for (int i = 0; i < MAX_ENEMIES; i++)
        if (!g->enemies[i].used) {
            memset(&g->enemies[i], 0, sizeof(Enemy));
            g->enemies[i].used = true;
            return &g->enemies[i];
        }
    return NULL;
}

static Path* path_of(Enemy* e) { return &g->paths[e - g->enemies]; }

static void spawn_boss(void) {
    Boss* b = &g->boss;
    memset(b, 0, sizeof(*b));
    b->on = true;
    b->tier = g->wave / 5;
    b->x = W / 2;
    b->y = -40;
    b->max_hp = 46 + 24 * b->tier;
    b->hp = b->max_hp;
    b->node_max = 5 + 2 * b->tier;
    for (int i = 0; i < 4; i++) b->nodes[i] = b->node_max;
    b->fire_t = 1.5f; b->burst_t = 3; b->spawn_t = 5;
}

static void start_wave(void) {
    g->wave++;
    g->n_eshots = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) g->enemies[i].used = false;
    g->dive_t = 2.8f; g->fire_t = 2.4f;
    g->banner = g->banner_d = 2.4f;
    snprintf(g->banner_a, sizeof(g->banner_a), "WAVE %02d", g->wave);
    g->boss_banner = g->wave % 5 == 0;
    if (g->boss_banner) {
        snprintf(g->banner_b, sizeof(g->banner_b), "C2 UPLINK DETECTED");
        spawn_boss();
        dp_platform_sound(DP_SND_ALARM, 0.6f);
        return;
    }
    snprintf(g->banner_b, sizeof(g->banner_b), "%s", WAVE_NAMES[(g->wave - 1) % 4]);
    dp_platform_sound(DP_SND_WAVE, 0.6f);

    int t = g->wave - 1;
    int counts[GRID_ROWS] = {imin(6, 2 + t / 2), imin(8, 4 + t / 2), imin(8, 6 + (t + 1) / 2), 8, imin(8, 6 + (t + 1) / 2)};
    static const int row_kind[GRID_ROWS] = {K_LOCKER, K_TROJAN, K_WORM, K_PROBE, K_BOT};
    int group = 0;
    for (int r = GRID_ROWS - 1; r >= 0; r--, group++) {
        float side = group % 2 == 1 ? -1.0f : 1.0f;
        for (int i = 0; i < counts[r]; i++) {
            Enemy* e = new_enemy();
            if (!e) return;
            int c = COL_ORDER[i], k = row_kind[r];
            e->kind = k; e->hp = KINDS[k].hp; e->col = c; e->row = r; e->state = E_WAIT;
            e->delay = 0.6f + (float)group * 1.05f + (float)i * 0.13f;
            e->speed = 150;
            float sx = W / 2 + ((float)c - 3.5f) * 24, sy = 44 + (float)r * 17;
            const float pts[6][2] = {
                {W / 2 + side * 150, 20 + (float)r * 8}, {W / 2 + side * 62, 127}, {W / 2 - side * 53, 143},
                {W / 2 - side * 84, 93}, {sx, sy + 23}, {sx, sy},
            };
            path_build(path_of(e), pts, 6);
            path_at(path_of(e), 0, &e->x, &e->y);
            e->phase = frand() * 6;
        }
    }
}

static void to_title(void) {
    g->state = ST_TITLE;
    g->title_t = 0;
    g->demo = false;
    g->paused = false;
    for (int i = 0; i < MAX_ENEMIES; i++) g->enemies[i].used = false;
    g->n_eshots = g->n_shots = g->n_powers = 0;
    g->boss.on = false;
    dp_platform_music(false);
}

static void start_game(bool demo) {
    g->state = ST_PLAY;
    g->demo = demo;
    g->paused = false;
    g->score = 0; g->lives = 3; g->bombs = 2;
    g->integr = 100;
    g->combo = 0; g->combo_t = 0;
    g->next_life = 40000;
    g->wave = g->start_at;
    g->n_eshots = g->n_shots = g->n_powers = g->n_popups = 0;
    g->boss.on = false;
    g->clear_t = g->over_t = 0;
    g->player = (Player){.x = W / 2, .y = PLAYER_Y, .alive = true, .invuln = 2, .level = 1};
    dp_platform_music(!demo);
    start_wave();
}

// ── colpi ──────────────────────────────────────────────────────────────────

static float bullet_speed(void) { return fminf(117, 60 + 3.0f * (float)g->wave); }

static void eshot(float x, float y, float vx, float vy) {
    if (g->n_eshots < MAX_ESHOTS) g->eshots[g->n_eshots++] = (Shot){x, y, vx, vy, false};
}

static void aimed(float x, float y, float spread) {
    float a = atan2f(g->player.y - y, g->player.x - x) + spread, s = bullet_speed();
    eshot(x, y, cosf(a) * s, sinf(a) * s);
}

static void pshot(float x, float y, float vx, float vy) {
    if (g->n_shots < MAX_SHOTS) g->shots[g->n_shots++] = (Shot){x, y, vx, vy, false};
}

static void fire(void) {
    Player* p = &g->player;
    p->cool = 0.2f;
    const float v = -227.0f;
    switch (p->level) {
        case 1: pshot(p->x, p->y - 9, 0, v); break;
        case 2: pshot(p->x - 5, p->y - 6, 0, v); pshot(p->x + 5, p->y - 6, 0, v); break;
        default:
            pshot(p->x, p->y - 9, 0, v);
            pshot(p->x - 6, p->y - 5, -50, v * 0.97f);
            pshot(p->x + 6, p->y - 5, 50, v * 0.97f);
    }
    dp_platform_sound(DP_SND_SHOT, 0.32f);
}

static void kill_enemy(Enemy* e);
static void hurt_boss(int n);

static void bomb(void) {
    Player* p = &g->player;
    g->bombs--;
    dp_platform_sound(DP_SND_BOMB, 0.8f);
    g->flash = 0.7f; g->shake = 0.5f;
    ring(p->x, p->y, 300, 0.7f, C_ICE);
    ring(p->x, p->y, 210, 0.9f, C_WHITE);
    for (int i = 0; i < g->n_eshots; i++) burst(g->eshots[i].x, g->eshots[i].y, 3, C_PINK, 60, 0.4f);
    g->n_eshots = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy* e = &g->enemies[i];
        if (!e->used || e->dead || e->state == E_WAIT) continue;
        e->hp -= 2;
        e->flash = 0.12f;
        if (e->hp <= 0) kill_enemy(e);
    }
    if (g->boss.on && g->boss.dying <= 0) hurt_boss(8);
}

// ── nemici ─────────────────────────────────────────────────────────────────

static void start_dive(Enemy* e) {
    Player* p = &g->player;
    e->state = E_DIVE; e->t = 0; e->shots = 0; e->dist = 0; e->x0 = e->x;
    e->dir = irand(2) == 0 ? -1.0f : 1.0f;
    if (e->kind == K_PROBE) {
        float tx = clampf(p->x, 20, W - 20), d = e->dir;
        const float pts[6][2] = {
            {e->x, e->y}, {e->x - d * 23, e->y - 9}, {e->x - d * 37, e->y + 24},
            {tx, 200}, {tx + d * 32, 267}, {tx + d * 46, H + 15},
        };
        path_build(path_of(e), pts, 6);
        e->speed = fminf(175, 110 + 3.0f * (float)g->wave);
    } else if (e->kind == K_LOCKER) {
        e->beam = 1;
        e->x0 = clampf(p->x, 20, W - 20);
    }
}

static void leak(Enemy* e) {
    int loss = e->kind == K_BOT ? 3 : 5;
    g->integr = fmaxf(0, g->integr - (float)loss);
    popup_int(clampf(e->x, 20, W - 20), FIRE_Y - 12, "-%d%%", loss, C_RED, 1);
    burst(clampf(e->x, 4, W - 4), FIRE_Y, 10, C_RED, 80, 0.5f);
    dp_platform_sound(DP_SND_LEAK, 0.5f);
    g->led_col = C_RED; g->led_pulse = 1;
    g->shake = fmaxf(g->shake, 0.15f);
    if (e->row < 0) { e->dead = true; return; }
    float sx, sy;
    slot_pos(e->col, e->row, &sx, &sy);
    e->x = sx; e->y = -12;
    e->state = E_RETURN;
}

static void update_enemy(Enemy* e) {
    Player* p = &g->player;
    e->phase += DT;
    if (e->flash > 0) e->flash -= DT;
    float sx, sy;
    switch (e->state) {
        case E_WAIT:
            e->delay -= DT;
            if (e->delay <= 0) e->state = E_ENTER;
            break;
        case E_ENTER:
            e->dist += e->speed * DT;
            path_at(path_of(e), e->dist, &e->x, &e->y);
            if (e->dist >= path_of(e)->total) e->state = E_FORM;
            break;
        case E_FORM:
            slot_pos(e->col, e->row, &sx, &sy);
            e->x += (sx - e->x) * 0.2f;
            e->y += (sy - e->y) * 0.2f;
            break;
        case E_RETURN: {
            slot_pos(e->col, e->row, &sx, &sy);
            float dx = sx - e->x, dy = sy - e->y, d = hyp(dx, dy);
            if (d < 3) e->state = E_FORM;
            else {
                float step = fminf(d, 110 * DT);
                e->x += dx / d * step;
                e->y += dy / d * step;
            }
            break;
        }
        case E_DIVE:
            e->t += DT;
            if (g->tick % 3 == 0 && e->kind != K_LOCKER)
                add_part(e->x + (frand() - 0.5f) * 4, e->y - 5, (frand() - 0.5f) * 12, -14, 0.3f, 1, 0, KINDS[e->kind].col);
            switch (e->kind) {
                case K_PROBE:
                    e->dist += e->speed * DT;
                    path_at(path_of(e), e->dist, &e->x, &e->y);
                    if (e->shots == 0 && e->y > 113) { e->shots = 1; aimed(e->x, e->y + 6, 0); }
                    if (e->shots == 1 && e->y > 177 && g->wave >= 3) { e->shots = 2; aimed(e->x, e->y + 6, 0); }
                    if (e->dist >= path_of(e)->total) leak(e);
                    break;
                case K_WORM:
                    e->y += (41 + 1.3f * (float)g->wave) * DT;
                    e->x = clampf(e->x0 + 40 * sinf(e->t * 3.2f) * e->dir, 8, W - 8);
                    break;
                case K_TROJAN:
                    e->y += 31 * DT;
                    if ((e->shots == 0 && e->y > 133) || (e->shots == 1 && e->y > 200 && g->wave >= 4)) {
                        e->shots++;
                        aimed(e->x, e->y + 7, -0.3f); aimed(e->x, e->y + 7, 0); aimed(e->x, e->y + 7, 0.3f);
                    }
                    break;
                case K_BOT:
                    if (e->y < p->y - 8) e->x += clampf(p->x - e->x, -1, 1) * 69 * DT;
                    e->y += (100 + 2.0f * (float)g->wave) * DT;
                    break;
                case K_LOCKER:
                    if (e->beam == 1) {
                        e->x += (e->x0 - e->x) * 0.07f;
                        e->y += (117 - e->y) * 0.07f;
                        if ((fabsf(e->x0 - e->x) < 2 && fabsf(117 - e->y) < 2) || e->t > 1.6f) {
                            e->beam = 2; e->t = 0;
                            dp_platform_sound(DP_SND_CHARGE, 0.45f);
                        }
                    } else if (e->beam == 2) {
                        if (e->t >= 0.9f) {
                            e->beam = 3; e->t = 0; e->shots = 0;
                            dp_platform_sound(DP_SND_BEAM, 0.6f);
                            g->shake = fmaxf(g->shake, 0.12f);
                        }
                    } else if (e->beam == 3) {
                        if (e->shots == 0 && p->alive && p->invuln <= 0 && fabsf(p->x - e->x) < 8) {
                            e->shots = 1;
                            if (p->shield) {
                                p->shield = false; p->invuln = 0.8f;
                                dp_platform_sound(DP_SND_SHIELD, 0.6f);
                                ring(p->x, p->y, 110, 0.4f, C_ICE);
                            } else {
                                p->locked = 4;
                                dp_platform_sound(DP_SND_LOCK, 0.7f);
                                popup(p->x, p->y - 26, "ENCRYPTED!", C_PINK, 1);
                            }
                        }
                        if (e->t >= 0.7f) { e->beam = 0; e->state = E_RETURN; }
                    }
                    break;
            }
            if (e->state == E_DIVE && e->kind != K_PROBE && e->kind != K_LOCKER && e->y > H + 12) leak(e);
            break;
    }
}

static void drop_power(float x, float y) {
    if (g->n_powers >= MAX_POWERS) return;
    int kind, r = irand(10);
    if (r < 5 && g->player.level < 3) kind = PW_POWER;
    else if (r < 8 && !g->player.shield) kind = PW_SHIELD;
    else kind = PW_BOMB;
    g->powers[g->n_powers++] = (Power){clampf(x, 12, W - 12), y, 0, kind, false};
}

static void kill_enemy(Enemy* e) {
    if (e->dead) return;
    e->dead = true;
    int pts = KINDS[e->kind].pts;
    if (e->state == E_DIVE) pts *= 2;
    g->combo++;
    g->combo_t = 2.2f;
    int m = combo_mult();
    add_score(pts * m);
    popup_int(e->x, e->y - 4, "%d", pts * m, KINDS[e->kind].col, 1);
    explode(e->x, e->y, KINDS[e->kind].col, false);
    g->led_col = KINDS[e->kind].col; g->led_pulse = 1;
    dp_platform_sound(DP_SND_BOOM, 0.42f);
    float chance = (e->kind == K_TROJAN || e->kind == K_LOCKER) ? 0.16f : 0.07f;
    if (frand() < chance && g->n_powers < 2) drop_power(e->x, e->y);
}

// ── boss ───────────────────────────────────────────────────────────────────

static void node_pos(const Boss* b, int i, float* x, float* y) {
    float a = b->ang + (float)i * PI / 2;
    *x = b->x + 40 * cosf(a);
    *y = b->y + 26 * sinf(a);
}

static void hurt_boss(int n) {
    Boss* b = &g->boss;
    b->hp -= n;
    b->flash = 0.08f;
    if (b->hp <= 0 && b->dying <= 0) {
        b->hp = 0;
        b->dying = 2.4f;
        g->n_eshots = 0;
        dp_platform_sound(DP_SND_BIGBOOM, 0.9f);
        g->shake = 0.6f;
    }
}

static void update_boss(void) {
    Boss* b = &g->boss;
    b->t += DT;
    if (b->flash > 0) b->flash -= DT;
    if (b->dying > 0) {
        b->dying -= DT;
        if (g->tick % 5 == 0) {
            explode(b->x + (frand() - 0.5f) * 56, b->y + (frand() - 0.5f) * 44, C_PINK, false);
            dp_platform_sound(DP_SND_BOOM, 0.3f);
        }
        if (b->dying <= 0) {
            explode(b->x, b->y, C_WHITE, true);
            explode(b->x, b->y, C_PINK, true);
            g->flash = 0.8f;
            dp_platform_sound(DP_SND_BIGBOOM, 1);
            int pts = 5000 * b->tier;
            add_score(pts);
            popup_int(b->x, b->y, "%d", pts, C_YELLOW, 2);
            g->n_powers = 0;
            g->powers[g->n_powers++] = (Power){b->x - 18, b->y, 0, PW_POWER, false};
            g->powers[g->n_powers++] = (Power){b->x + 18, b->y, 0, PW_BOMB, false};
            b->on = false;
        }
        return;
    }
    bool phase2 = b->hp * 2 < b->max_hp;
    if (b->y < 64) {
        b->y += 28 * DT;
        b->ang += DT;
        return;
    }
    b->x = W / 2 + 70 * sinf(b->t * 0.55f);
    b->ang += DT * (phase2 ? 2.3f : 1.3f);

    b->fire_t -= DT;
    if (b->fire_t <= 0) {
        b->fire_t = phase2 ? 0.9f : 1.3f;
        aimed(b->x, b->y + 16, -0.24f); aimed(b->x, b->y + 16, 0); aimed(b->x, b->y + 16, 0.24f);
    }
    b->burst_t -= DT;
    if (b->burst_t <= 0) {
        int n = phase2 ? 16 : 12;
        b->burst_t = phase2 ? 2.1f : 2.9f;
        float s = bullet_speed() * 0.8f;
        for (int i = 0; i < n; i++) {
            float a = b->t + (float)i * 2 * PI / (float)n;
            eshot(b->x, b->y, cosf(a) * s, sinf(a) * s);
        }
        ring(b->x, b->y, 120, 0.35f, C_PINK);
    }
    b->spawn_t -= DT;
    if (b->spawn_t <= 0) {
        b->spawn_t = phase2 ? 4 : 5.5f;
        for (int k = 0; k < 2; k++) {
            float d = k == 0 ? -1.0f : 1.0f;
            Enemy* e = new_enemy();
            if (!e) break;
            e->kind = K_BOT; e->hp = 1; e->x = b->x + d * 27; e->y = b->y + 10; e->row = -1; e->state = E_DIVE; e->dir = d;
        }
    }
}

// ── il giocatore ───────────────────────────────────────────────────────────

static void game_over(const char* why) {
    if (g->state == ST_OVER) return;
    g->state = ST_OVER; g->over_t = 0; g->over_why = why;
    dp_platform_music(false);
    dp_platform_sound(DP_SND_OVER, 0.8f);
    if (!g->demo) dp_platform_save_hi(g->hi);
}

static void hit_player(void) {
    Player* p = &g->player;
    if (!p->alive || p->invuln > 0) return;
    if (p->shield) {
        p->shield = false; p->invuln = 1;
        dp_platform_sound(DP_SND_SHIELD, 0.6f);
        ring(p->x, p->y, 110, 0.4f, C_ICE);
        burst(p->x, p->y, 12, C_ICE, 110, 0.5f);
        return;
    }
    p->alive = false;
    g->lives--;
    g->combo = 0; p->level = 1; p->locked = 0;
    explode(p->x, p->y, C_ICE, true);
    explode(p->x, p->y, 0xffb02e, false);
    dp_platform_sound(DP_SND_DIE, 0.9f);
    g->flash = 0.5f;
    if (g->lives <= 0) game_over("SENTINEL LOST");
    else p->respawn = 1.7f;
}

// La modalita' dimostrativa: schiva quello che sta per colpire, altrimenti si allinea sotto il
// bersaglio piu' basso.
static void ai(float* mx, bool* do_bomb) {
    Player* p = &g->player;
    float push = 0;
    int near = 0;
    for (int i = 0; i < g->n_eshots; i++) {
        Shot* s = &g->eshots[i];
        float tx = s->x + s->vx * 0.25f, dy = p->y - s->y;
        if (dy > -6 && dy < 55 && fabsf(tx - p->x) < 13) push += tx >= p->x ? -1.0f : 1.0f;
        if (hyp(s->x - p->x, s->y - p->y) < 45) near++;
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy* e = &g->enemies[i];
        if (!e->used || e->dead || e->state != E_DIVE) continue;
        float dy = p->y - e->y;
        if (dy > -6 && dy < 70 && fabsf(e->x - p->x) < 18) push += e->x >= p->x ? -1.0f : 1.0f;
        if (e->kind == K_LOCKER && e->beam >= 2 && fabsf(e->x - p->x) < 14) {
            push += signf(p->x - e->x) * 2;
            if (push == 0) push = 1;
        }
    }
    *mx = 0;
    if (push != 0) *mx = signf(push);
    else {
        float tx = p->x, ty = -1;
        for (int i = 0; i < MAX_ENEMIES; i++) {
            Enemy* e = &g->enemies[i];
            if (e->used && !e->dead && e->state != E_WAIT && e->y > ty && e->y < p->y - 20) { tx = e->x; ty = e->y; }
        }
        if (g->boss.on) tx = g->boss.x;
        for (int i = 0; i < g->n_powers; i++)
            if (g->powers[i].y > 170) tx = g->powers[i].x;
        if (fabsf(tx - p->x) > 3) *mx = signf(tx - p->x);
    }
    if (p->x < 16 && *mx < 0) *mx = 1;
    if (p->x > W - 16 && *mx > 0) *mx = -1;
    *do_bomb = near >= 6 && g->bombs > 0 && g->tick % 20 == 0;
}

static void collect(int kind) {
    Player* p = &g->player;
    switch (kind) {
        case PW_POWER:
            if (p->level < 3) { p->level++; popup(p->x, p->y - 24, "POWER UP", C_YELLOW, 1); }
            else { add_score(500); popup(p->x, p->y - 24, "500", C_YELLOW, 1); }
            dp_platform_sound(DP_SND_POWER, 0.6f);
            break;
        case PW_SHIELD:
            p->shield = true;
            popup(p->x, p->y - 24, "SHIELD", C_ICE, 1);
            dp_platform_sound(DP_SND_SHIELD, 0.6f);
            break;
        case PW_BOMB:
            g->bombs = imin(5, g->bombs + 1);
            popup(clampf(p->x, 42, W - 42), p->y - 24, "NULL ROUTE +1", C_ORANGE, 1);
            dp_platform_sound(DP_SND_POWER, 0.6f);
            break;
    }
    ring(p->x, p->y, 90, 0.35f, C_WHITE);
    g->led_col = C_YELLOW; g->led_pulse = 1;
}

static void collide(void) {
    Player* p = &g->player;
    Boss* b = &g->boss;
    for (int i = 0; i < g->n_shots; i++) {
        Shot* s = &g->shots[i];
        if (s->dead) continue;
        if (b->on && b->dying <= 0) {
            bool hit_node = false;
            for (int n = 0; n < 4; n++) {
                if (b->nodes[n] <= 0) continue;
                float nx, ny;
                node_pos(b, n, &nx, &ny);
                if (hyp(s->x - nx, s->y - ny) < 9) {
                    s->dead = true; hit_node = true;
                    b->nodes[n]--;
                    burst(s->x, s->y, 3, C_ICE, 70, 0.3f);
                    if (b->nodes[n] <= 0) {
                        explode(nx, ny, C_ICE, false);
                        add_score(300);
                        popup(nx, ny, "300", C_ICE, 1);
                        dp_platform_sound(DP_SND_BOOM, 0.5f);
                    } else dp_platform_sound(DP_SND_HIT, 0.35f);
                    break;
                }
            }
            if (hit_node) continue;
            if (hyp(s->x - b->x, s->y - b->y) < 22) {
                s->dead = true;
                burst(s->x, s->y, 4, C_PINK, 80, 0.3f);
                dp_platform_sound(DP_SND_HIT, 0.35f);
                hurt_boss(1);
                continue;
            }
        }
        for (int k = 0; k < MAX_ENEMIES; k++) {
            Enemy* e = &g->enemies[k];
            if (!e->used || e->dead || e->state == E_WAIT) continue;
            if (hyp(s->x - e->x, s->y - e->y) < KINDS[e->kind].r + 3) {
                s->dead = true;
                e->hp--;
                e->flash = 0.09f;
                if (e->hp <= 0) kill_enemy(e);
                else {
                    burst(s->x, s->y, 4, KINDS[e->kind].col, 70, 0.3f);
                    dp_platform_sound(DP_SND_HIT, 0.4f);
                }
                break;
            }
        }
    }
    if (!p->alive || p->invuln > 0) return;
    for (int i = 0; i < g->n_eshots; i++) {
        Shot* s = &g->eshots[i];
        if (!s->dead && hyp(s->x - p->x, s->y - p->y) < 5.5f) {
            s->dead = true;
            hit_player();
            return;
        }
    }
    for (int k = 0; k < MAX_ENEMIES; k++) {
        Enemy* e = &g->enemies[k];
        if (!e->used || e->dead || e->state == E_WAIT) continue;
        if (hyp(e->x - p->x, e->y - p->y) < KINDS[e->kind].r + 6) {
            explode(e->x, e->y, KINDS[e->kind].col, false);
            e->dead = true;
            hit_player();
            return;
        }
    }
    if (b->on && b->dying <= 0 && hyp(b->x - p->x, b->y - p->y) < 28) hit_player();
}

static int sweep_shots(Shot* a, int n) {
    int m = 0;
    for (int i = 0; i < n; i++)
        if (!a[i].dead) a[m++] = a[i];
    return m;
}

// ── un passo del gioco ─────────────────────────────────────────────────────

static void update_play(bool bomb_pressed) {
    Player* p = &g->player;
    float mx = 0;
    bool do_bomb = false;
    if (g->demo) ai(&mx, &do_bomb);
    else {
        if (g->keys & DP_KEY_LEFT) mx -= 1;
        if (g->keys & DP_KEY_RIGHT) mx += 1;
        do_bomb = bomb_pressed;
    }

    if (p->alive) {
        p->x = clampf(p->x + mx * 135 * DT, 10, W - 10);
        p->lean += (mx - p->lean) * 0.2f;
        if (p->cool > 0) p->cool -= DT;
        if (p->locked > 0) p->locked -= DT;
        if (p->invuln > 0) p->invuln -= DT;
        if (p->cool <= 0 && p->locked <= 0 && g->state == ST_PLAY) fire(); // fuoco automatico
        if (do_bomb && g->bombs > 0) bomb();
        if (g->tick % 3 == 0)
            add_part(p->x + (frand() - 0.5f) * 4, p->y + 8, (frand() - 0.5f) * 10, 40 + frand() * 27, 0.25f, 1, 0, 0xffb02e);
    } else if (g->state == ST_PLAY) {
        p->respawn -= DT;
        if (p->respawn <= 0) *p = (Player){.x = W / 2, .y = PLAYER_Y, .alive = true, .invuln = 2.2f, .level = 1};
    }

    for (int i = 0; i < g->n_shots; i++) {
        Shot* s = &g->shots[i];
        s->x += s->vx * DT; s->y += s->vy * DT;
        if (s->y < -8 || s->x < -8 || s->x > W + 8) s->dead = true;
    }
    for (int i = 0; i < g->n_eshots; i++) {
        Shot* s = &g->eshots[i];
        s->x += s->vx * DT; s->y += s->vy * DT;
        if (s->y > FIRE_Y + 2 || s->y < -12 || s->x < -8 || s->x > W + 8) s->dead = true;
    }

    // chi si tuffa, chi spara dalla formazione
    Enemy* formed[MAX_ENEMIES];
    int n_formed = 0, divers = 0, alive = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy* e = &g->enemies[i];
        if (!e->used) continue;
        update_enemy(e);
        if (e->dead) continue;
        if (e->state == E_FORM) formed[n_formed++] = e;
        if (e->state == E_DIVE) divers++;
    }
    if (g->banner <= 0 && n_formed > 0 && p->alive) {
        g->dive_t -= DT;
        if (g->dive_t <= 0) {
            g->dive_t = fmaxf(0.45f, 1.7f - 0.09f * (float)g->wave) * (0.7f + 0.6f * frand());
            if (divers < imin(7, 2 + g->wave / 2)) start_dive(formed[irand(n_formed)]);
        }
        g->fire_t -= DT;
        if (g->fire_t <= 0) {
            g->fire_t = fmaxf(0.5f, 2.3f - 0.12f * (float)g->wave) * (0.6f + 0.8f * frand());
            Enemy* e = formed[irand(n_formed)];
            eshot(e->x, e->y + 7, 0, bullet_speed() * 0.85f);
        }
    }
    if (g->boss.on) update_boss();

    collide();

    for (int i = 0; i < g->n_powers; i++) {
        Power* pw = &g->powers[i];
        pw->t += DT;
        pw->y += 28 * DT;
        if (pw->y > FIRE_Y) pw->dead = true;
        if (!pw->dead && p->alive && hyp(pw->x - p->x, pw->y - p->y) < 13) {
            pw->dead = true;
            collect(pw->kind);
        }
    }

    if (g->combo_t > 0) {
        g->combo_t -= DT;
        if (g->combo_t <= 0) g->combo = 0;
    }
    if (g->banner > 0) g->banner -= DT;

    // via i morti
    g->n_shots = sweep_shots(g->shots, g->n_shots);
    g->n_eshots = sweep_shots(g->eshots, g->n_eshots);
    for (int i = 0; i < MAX_ENEMIES; i++) {
        Enemy* e = &g->enemies[i];
        if (e->used && e->dead) e->used = false;
        if (e->used) alive++;
    }
    int m = 0;
    for (int i = 0; i < g->n_powers; i++)
        if (!g->powers[i].dead) g->powers[m++] = g->powers[i];
    g->n_powers = m;

    if (g->state != ST_PLAY) return;
    if (g->integr <= 0) {
        explode(W / 2, FIRE_Y, C_RED, true);
        game_over("NETWORK BREACHED");
        return;
    }
    if (!g->boss.on && alive == 0 && g->clear_t <= 0) {
        g->clear_t = 1.9f;
        g->integr = fminf(100, g->integr + 10);
        int bonus = 250 * g->wave;
        add_score(bonus);
        popup(W / 2, 132, "SEGMENT SECURED", C_MINT, 2);
        popup_int(W / 2, 152, "+%d", bonus, C_YELLOW, 1);
        dp_platform_sound(DP_SND_CLEAR, 0.6f);
    }
    if (g->clear_t > 0) {
        g->clear_t -= DT;
        if (g->clear_t <= 0) start_wave();
    }
}

// Sfondo ed effetti non si fermano mai, in nessuno stato.
static void update_fx(void) {
    for (int i = 0; i < MAX_STARS; i++) {
        Star* s = &g->stars[i];
        s->y += s->speed * DT;
        if (s->y > FIRE_Y) { s->y -= FIRE_Y; s->x = frand() * W; }
    }
    int m = 0;
    for (int i = 0; i < g->n_parts; i++) {
        Particle p = g->parts[i];
        p.life -= DT;
        if (p.life <= 0) continue;
        p.x += p.vx * DT; p.y += p.vy * DT;
        p.vx -= p.vx * p.drag * DT; p.vy -= p.vy * p.drag * DT;
        g->parts[m++] = p;
    }
    g->n_parts = m;
    m = 0;
    for (int i = 0; i < g->n_rings; i++) {
        Ring r = g->rings[i];
        r.life -= DT;
        if (r.life <= 0) continue;
        r.r += r.vr * DT;
        g->rings[m++] = r;
    }
    g->n_rings = m;
    m = 0;
    for (int i = 0; i < g->n_popups; i++) {
        Popup p = g->popups[i];
        p.life -= DT;
        if (p.life <= 0) continue;
        p.y -= 11 * DT;
        g->popups[m++] = p;
    }
    g->n_popups = m;
    if (g->shake > 0) g->shake = fmaxf(0, g->shake - DT * 1.6f);
    if (g->flash > 0) g->flash = fmaxf(0, g->flash - DT * 2.2f);
    if (g->led_pulse > 0) g->led_pulse = fmaxf(0, g->led_pulse - DT * 3.5f);
}

static void step(bool start, bool bomb_pressed) {
    g->tick++;
    g->time += DT;
    switch (g->state) {
        case ST_TITLE:
            g->title_t += DT;
            if (start || bomb_pressed) start_game(false);
            else if (g->title_t > 10) start_game(true);
            break;
        case ST_PLAY:
            if (g->demo && (start || bomb_pressed)) { to_title(); break; }
            if (!g->demo && start) {
                g->paused = !g->paused;
                dp_platform_music(!g->paused);
            }
            if (!g->paused) update_play(bomb_pressed);
            break;
        case ST_OVER:
            g->over_t += DT;
            update_play(false); // il campo continua a muoversi dietro la scritta
            if ((g->over_t > 1.4f && (start || bomb_pressed)) || g->over_t > 9) to_title();
            break;
    }
    if (!g->paused) update_fx();
}

// ── disegno ────────────────────────────────────────────────────────────────

static void draw_background(void) {
    for (int i = 0; i < MAX_STARS; i++) {
        Star* s = &g->stars[i];
        float a = s->b * (0.65f + 0.35f * sinf(g->time * s->tw + s->x));
        int x = (int)s->x, y = (int)s->y;
        if (s->speed > 20) {
            rect(x, y - 2, 1, 2, ca(C_ICE, a * 0.35f));
            rect(x, y, 1, 2, ca(C_WHITE, a));
        } else px(x, y, ca(C_WHITE, a));
    }
}

static void draw_firewall(void) {
    float k = (g->state == ST_PLAY || g->state == ST_OVER) ? g->integr / 100 : 1;
    Rgb col = lerp_rgb(C_RED, C_CYAN, k);
    rect(0, FIRE_Y - 1, W, 3, ca(col, 0.25f));
    rect(0, FIRE_Y, W, 1, ca(col, 0.95f));
    for (int i = 0; i < 4; i++) {
        float x = fmodf(g->time * 70 + (float)i * 95, W + 40) - 20;
        rect(rnd(x) - 3, FIRE_Y - 1, 7, 3, ca(col, 0.7f));
        rect(rnd(x) - 1, FIRE_Y, 3, 1, 0xFFFF);
    }
    if (k < 0.35f && g->tick % 30 < 15) rect(0, FIRE_Y - 3, W, 2, ca(C_RED, 0.35f));
}

static void draw_beam(const Enemy* e) {
    int top = rnd(e->y) + 7, h = FIRE_Y - top;
    if (e->beam == 2) { // avviso: una riga sottile che lampeggia dove cadra' il raggio
        float a = 0.25f + 0.5f * e->t / 0.9f;
        if (g->tick % 4 < 2) a *= 0.55f;
        rect(rnd(e->x), top, 1, h, ca(C_YELLOW, a));
        return;
    }
    int w = 8 + (g->tick % 4 < 2 ? 1 : 0);
    rect(rnd(e->x) - w, top, w * 2, h, ca(C_PINK, 0.22f));
    rect(rnd(e->x) - w / 2, top, w, h, ca(C_PINK, 0.55f));
    rect(rnd(e->x) - 1, top, 3, h, 0xFFFF);
}

static void draw_enemy(const Enemy* e) {
    if (e->state == E_WAIT) return;
    const Sprite* spr = &spr_enemy[e->kind];
    int frame = (int)(e->phase * 3) % 2;
    if (e->kind == K_LOCKER) {
        frame = 0;
        if (e->beam >= 2) frame = e->beam == 3 ? 1 : (int)(e->phase * 14) % 2;
    } else if (e->kind == K_TROJAN) frame = (int)(e->phase * 1.6f) % 2;

    if (e->kind == K_WORM && e->state == E_DIVE) { // il corpo che segue la testa
        for (int s = 3; s >= 1; s--) {
            float t = e->t - (float)s * 0.085f;
            float x = clampf(e->x0 + 40 * sinf(t * 3.2f) * e->dir, 8, W - 8), y = e->y - (float)s * 6;
            disc(x, y, 5.2f - (float)s, c565(0x8a4a00));
            disc(x, y, 4.2f - (float)s, c565(0xffb02e));
        }
    }
    if (e->kind == K_LOCKER && e->beam >= 2) draw_beam(e);
    sprite(spr, frame, e->x, e->y, e->flash > 0);
}

static void draw_boss(void) {
    const Boss* b = &g->boss;
    bool phase2 = b->hp * 2 < b->max_hp;
    Rgb core = phase2 ? 0xff5a3d : C_PINK;
    float pulse = 0.5f + 0.5f * sinf(b->t * 5);

    for (int i = 0; i < 4; i++) { // i nodi dello scudo e i loro cavi
        if (b->nodes[i] <= 0) continue;
        float nx, ny;
        node_pos(b, i, &nx, &ny);
        line(b->x, b->y, nx, ny, ca(C_ICE, 0.35f));
        disc(nx, ny, 7, c565(0x0d3550));
        circle(nx, ny, 7, c565(C_ICE));
        disc(nx, ny, 3.2f * (float)b->nodes[i] / (float)b->node_max + 0.8f, 0xFFFF);
    }

    uint16_t body = b->flash > 0 ? 0xFFFF : c565(0x2a0b3d);
    // uno scafo a sei lati: tre lastre impilate
    rectf(b->x - 26, b->y - 9, 52, 18, body);
    rectf(b->x - 20, b->y - 17, 40, 34, body);
    rectf(b->x - 12, b->y - 23, 24, 46, body);
    for (int i = 0; i < 6; i++) {
        float a0 = (float)i * PI / 3 + PI / 6, a1 = a0 + PI / 3;
        line(b->x + 27 * cosf(a0), b->y + 25 * sinf(a0), b->x + 27 * cosf(a1), b->y + 25 * sinf(a1), c565(core));
    }
    for (int i = 0; i < 6; i++) { // i raggi che girano
        float a = -b->ang * 0.7f + (float)i * PI / 3;
        line(b->x + 10 * cosf(a), b->y + 10 * sinf(a), b->x + 19 * cosf(a), b->y + 19 * sinf(a), ca(core, 0.8f));
    }
    circle(b->x, b->y, 19, ca(core, 0.6f));
    Rgb eye = phase2 ? C_WHITE : C_YELLOW;
    disc(b->x, b->y, 9 + 1.5f * pulse, c565(0x12021c));
    disc(b->x, b->y, 6 + 1.2f * pulse, c565(eye));
    disc(b->x + clampf((g->player.x - b->x) * 0.03f, -2.5f, 2.5f), b->y + 2, 2.6f, c565(0x12021c));

    // barra della vita
    int bw = 120;
    rect(W / 2 - bw / 2 - 1, 14, bw + 2, 5, c565(0x1b2140));
    rect(W / 2 - bw / 2, 15, bw * b->hp / b->max_hp, 3, c565(core));
    text_c("C2 CORE", W / 2, 4, 1, ca(core, 0.9f));
}

static void draw_player(void) {
    const Player* p = &g->player;
    if (!p->alive) return;
    if (p->invuln > 0 && g->tick % 6 < 3) return;
    sprite(&spr_player, (g->tick / 4) % 2, p->x, p->y, false);
    int x = rnd(p->x), y = rnd(p->y);
    if (p->level >= 2) { // le canne in piu'
        rect(x - 6, y - 5, 1, 4, c565(C_YELLOW));
        rect(x + 5, y - 5, 1, 4, c565(C_YELLOW));
    }
    if (p->level >= 3) {
        rect(x - 9, y - 1, 1, 4, c565(C_YELLOW));
        rect(x + 8, y - 1, 1, 4, c565(C_YELLOW));
    }
    if (p->shield) circle(p->x, p->y, 13, ca(C_ICE, 0.55f + 0.25f * sinf(g->time * 6)));
    if (p->locked > 0) {
        if (g->tick % 20 < 14) text_c("ENCRYPTED", clampf(p->x, 30, W - 30), p->y - 24, 1, c565(C_PINK));
        rect(x - 12, y - 14, (int)(24 * p->locked / 4), 1, c565(C_PINK));
        circle(p->x, p->y, 11, ca(C_PINK, 0.7f));
    }
}

static void draw_power(const Power* pw) {
    Rgb col = C_YELLOW;
    const char* ch = "P";
    if (pw->kind == PW_SHIELD) { col = C_ICE; ch = "S"; }
    else if (pw->kind == PW_BOMB) { col = C_ORANGE; ch = "B"; }
    int x = rnd(pw->x), y = rnd(pw->y + sinf(pw->t * 6) * 1.5f);
    uint16_t c = c565(col);
    rect(x - 6, y - 6, 12, 12, c565(0x0a0d1e));
    rect(x - 6, y - 6, 12, 1, c);
    rect(x - 6, y + 5, 12, 1, c);
    rect(x - 6, y - 6, 1, 12, c);
    rect(x + 5, y - 6, 1, 12, c);
    text(ch, x - 2, y - 3, 1, c);
}

static void draw_hud(void) {
    char buf[32];
    snprintf(buf, sizeof(buf), "SCORE %07d", g->score);
    text(buf, 4, 4, 1, 0xFFFF);
    snprintf(buf, sizeof(buf), "HI %07d", g->hi);
    text_r(buf, W - 4, 4, 1, c565(C_DIM));
    if (!g->boss.on) {
        snprintf(buf, sizeof(buf), "WAVE %02d", g->wave);
        text_c(buf, W / 2 + 12, 4, 1, c565(C_CYAN));
    }
    int m = combo_mult();
    if (m > 1 && g->combo_t > 0) {
        snprintf(buf, sizeof(buf), "x%d", m);
        text_c(buf, W / 2, 18, 2, ca(C_YELLOW, fminf(1, g->combo_t / 0.5f)));
    }

    // sotto il firewall: vite a sinistra, integrita' al centro, bombe a destra
    for (int i = 0; i < g->lives - 1 && i < 4; i++) sprite_half(&spr_player, 1, 9 + i * 11, H - 9);
    float k = g->integr / 100;
    Rgb col = lerp_rgb(C_RED, C_GREEN, k);
    int bw = 80;
    rect(W / 2 - bw / 2 - 1, H - 17, bw + 2, 5, c565(0x1b2140));
    rect(W / 2 - bw / 2, H - 16, (int)((float)bw * k), 3, c565(col));
    snprintf(buf, sizeof(buf), "INTEGRITY %d%%", (int)g->integr);
    text_c(buf, W / 2, H - 10, 1, ca(col, 0.9f));
    for (int i = 0; i < g->bombs; i++) {
        int x = W - 9 - i * 11;
        rect(x - 4, H - 13, 9, 9, ca(C_ORANGE, 0.25f));
        text("B", x - 2, H - 12, 1, c565(C_ORANGE));
    }
}

static void draw_banner(void) {
    if (g->banner <= 0 || g->state != ST_PLAY) return;
    float t = g->banner_d - g->banner;
    float a = fminf(1, t / 0.25f) * fminf(1, g->banner / 0.4f);
    if (g->boss_banner) {
        if (g->tick % 16 < 10) text_c("WARNING", W / 2, 118, 4, ca(C_RED, a));
        text_c(g->banner_b, W / 2, 156, 1, ca(C_YELLOW, a));
        return;
    }
    text_c(g->banner_a, W / 2 + 1, 125, 3, ca(C_PINK, a * 0.8f));
    text_c(g->banner_a, W / 2, 124, 3, ca(C_WHITE, a));
    text_c(g->banner_b, W / 2, 152, 1, ca(C_CYAN, a));
}

static void draw_title(void) {
    static const struct { int kind; const char* note; } rows[5] = {
        {K_PROBE, "SCANS AND SHOOTS"}, {K_WORM, "WEAVES DOWN"}, {K_TROJAN, "ARMOURED, FIRES IN FANS"},
        {K_LOCKER, "ITS BEAM JAMS YOUR GUNS"}, {K_BOT, "RAMS YOU"},
    };
    static const char* const title[2] = {"DEEP", "PACKET"};
    char buf[32];
    float bob = sinf(g->title_t * 1.4f) * 3;
    for (int i = 0; i < 2; i++) {
        float y = 26 + (float)i * 42 + bob;
        text_c(title[i], W / 2 + 2, y + 2, 5, ca(C_PINK, 0.9f));
        text_c(title[i], W / 2, y, 5, c565(lerp_rgb(C_ICE, C_WHITE, 0.35f + 0.25f * sinf(g->title_t * 3 + (float)i))));
    }
    text_c("HOLD THE FIREWALL", W / 2, 116, 1, c565(C_YELLOW));

    for (int i = 0; i < 5; i++) { // chi sta arrivando
        int y = 142 + i * 20, k = rows[i].kind;
        sprite(&spr_enemy[k], (g->tick / 20) % 2, 20, (float)y, false);
        text(KINDS[k].name, 36, y - 8, 1, c565(KINDS[k].col));
        text(rows[i].note, 36, y + 1, 1, c565(C_DIM));
        snprintf(buf, sizeof(buf), "%d", KINDS[k].pts);
        text_r(buf, W - 6, y - 8, 1, ca(C_WHITE, 0.9f));
    }

    text_c("LEFT/RIGHT MOVE   UP/DOWN VOLUME", W / 2, 240, 1, c565(C_DIM));
    text_c("PREV NULL ROUTE  PLAY START  A EXIT", W / 2, 251, 1, c565(C_DIM));
    if (g->tick % 50 < 34) text_c("PRESS PLAY", W / 2, 266, 2, 0xFFFF);
    snprintf(buf, sizeof(buf), "HI SCORE %07d", g->hi);
    text_c(buf, W / 2, 287, 1, c565(C_YELLOW));
    text_c("NEURO / METRO OLOGRAFIX", W / 2, H - 13, 1, ca(C_DIM, 0.8f));
}

static void draw_over(void) {
    char buf[32];
    float a = fminf(1, g->over_t / 0.6f);
    rect(20, 92, W - 40, 180, 0);
    text_c("GAME", W / 2 + 2, 102, 5, ca(C_PINK, a * 0.8f));
    text_c("GAME", W / 2, 100, 5, ca(C_WHITE, a));
    text_c("OVER", W / 2 + 2, 144, 5, ca(C_PINK, a * 0.8f));
    text_c("OVER", W / 2, 142, 5, ca(C_WHITE, a));
    text_c(g->over_why, W / 2, 188, 1, ca(C_RED, a));
    snprintf(buf, sizeof(buf), "SCORE %07d", g->score);
    text_c(buf, W / 2, 204, 2, ca(C_YELLOW, a));
    snprintf(buf, sizeof(buf), "WAVE %02d", g->wave);
    text_c(buf, W / 2, 226, 1, ca(C_CYAN, a));
    if (g->score >= g->hi && g->score > 0 && !g->demo) text_c("NEW HI SCORE", W / 2, 240, 1, ca(C_GREEN, a));
    if (g->over_t > 1.4f && g->tick % 50 < 34) text_c("PRESS PLAY", W / 2, 258, 1, 0xFFFF);
}

static void draw_world(void) {
    // Lo sfondo e' nero; il lampo (bomba, morte, boss) lo schiarisce per qualche fotogramma.
    if (g->flash > 0.25f) {
        uint16_t c = ca(C_WHITE, (g->flash - 0.25f) * 0.5f);
        for (int i = 0; i < nw * nh; i++) fb[i] = c;
    } else memset(fb, 0, (size_t)nw * (size_t)nh * 2);

    draw_background();
    draw_firewall();

    if (g->state == ST_TITLE) draw_title();
    else {
        for (int i = 0; i < g->n_powers; i++) draw_power(&g->powers[i]);
        for (int i = 0; i < MAX_ENEMIES; i++)
            if (g->enemies[i].used) draw_enemy(&g->enemies[i]);
        if (g->boss.on) draw_boss();
        for (int i = 0; i < g->n_eshots; i++) {
            int x = rnd(g->eshots[i].x), y = rnd(g->eshots[i].y);
            rect(x - 2, y - 1, 4, 2, c565(C_PINK));
            rect(x - 1, y - 2, 2, 4, c565(C_PINK));
            rect(x - 1, y - 1, 2, 2, 0xFFFF);
        }
        for (int i = 0; i < g->n_shots; i++) {
            int x = rnd(g->shots[i].x), y = rnd(g->shots[i].y);
            rect(x - 1, y + 3, 2, 5, ca(C_CYAN, 0.45f));
            rect(x - 1, y - 4, 2, 7, 0xFFFF);
        }
        draw_player();
    }

    for (int i = 0; i < g->n_parts; i++) {
        const Particle* p = &g->parts[i];
        rect((int)p->x, (int)p->y, p->size, p->size, ca(p->col, p->life / p->max));
    }
    for (int i = 0; i < g->n_rings; i++) {
        const Ring* r = &g->rings[i];
        float a = r->life / r->max;
        uint16_t c = ca(r->col, a * 0.8f);
        circle(r->x, r->y, r->r, c);
        if (a > 0.5f) circle(r->x, r->y, r->r - 1, c);
    }
    for (int i = 0; i < g->n_popups; i++) {
        const Popup* p = &g->popups[i];
        int sc = p->scale ? p->scale : 1;
        float half = (float)text_w(p->text, sc) / 2 + 2;
        text_c(p->text, clampf(p->x, half, W - half), p->y, sc, ca(p->col, fminf(1, p->life / 0.4f)));
    }

    if (g->state != ST_TITLE) {
        draw_hud();
        draw_banner();
    }
    if (g->state == ST_OVER) draw_over();
    if (g->paused) {
        rect(40, 128, W - 80, 56, 0);
        text_c("PAUSED", W / 2, 136, 3, 0xFFFF);
        text_c("PLAY TO RESUME", W / 2, 168, 1, c565(C_DIM));
    }
    if (g->demo && g->state == ST_PLAY && g->tick % 60 < 40) text_c("DEMO - PRESS PLAY", W / 2, 262, 1, ca(C_WHITE, 0.9f));
    if (g->vol_t > 0) {
        char buf[16];
        float a = fminf(1, g->vol_t / 0.3f);
        rect(W / 2 - 66, 26, 132, 13, 0);
        text("VOL", W / 2 - 62, 29, 1, ca(C_DIM, a));
        rect(W / 2 - 40, 30, 80, 5, ca(0x1b2140, a));
        rect(W / 2 - 40, 30, 80 * g->vol / 100, 5, ca(C_CYAN, a));
        snprintf(buf, sizeof(buf), "%d", g->vol);
        text_r(buf, W / 2 + 62, 29, 1, ca(C_WHITE, a));
    }
}

// ── interfaccia ────────────────────────────────────────────────────────────

void dp_init(uint16_t* framebuffer, int native_w, int native_h, void* mem, uint32_t seed, int start_wave_no, bool demo) {
    fb = framebuffer;
    nw = native_w;
    nh = native_h;
    g = mem;
    memset(g, 0, sizeof(*g));
    srand(seed);
    init_font();
    build_sprite(&spr_player, &DEF_PLAYER);
    for (int k = 0; k < KIND_COUNT; k++) build_sprite(&spr_enemy[k], &DEF_ENEMY[k]);

    static const float speed[3] = {5, 11, 26}, bright[3] = {0.35f, 0.6f, 0.95f};
    for (int i = 0; i < MAX_STARS; i++)
        g->stars[i] = (Star){frand() * W, frand() * FIRE_Y, speed[i % 3], bright[i % 3], 1 + frand() * 4};

    g->hi = dp_platform_load_hi();
    if (g->hi < 0) g->hi = 0;
    g->start_at = start_wave_no > 1 ? start_wave_no - 1 : 0;
    to_title();
    if (demo) start_game(true);
}

void dp_frame(uint32_t keys, float seconds) {
    // prev_keys e' lo stato all'ultimo passo eseguito: una pressione non va persa se in questo
    // fotogramma non c'e' tempo per nessun passo.
    g->keys = keys;
    bool start = (keys & DP_KEY_START) && !(g->prev_keys & DP_KEY_START);
    bool bomb_pressed = (keys & DP_KEY_BOMB) && !(g->prev_keys & DP_KEY_BOMB);

    if (g->vol_t > 0) g->vol_t -= seconds; // anche in pausa
    g->acc += seconds;
    if (g->acc > 5 * DT) g->acc = 5 * DT; // dopo un intoppo non si rincorre il tempo perso
    while (g->acc >= DT) {
        g->acc -= DT;
        step(start, bomb_pressed);
        start = bomb_pressed = false;
        g->prev_keys = keys;
    }
    draw_world();
}

void dp_show_volume(int percent) {
    g->vol = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    g->vol_t = 1.6f;
}

// ── LED ────────────────────────────────────────────────────────────────────

#define LED_MAX 0.22f // tetto di luminosita': 22 LED accesi a pieno sono troppi, per gli occhi e per la batteria

void dp_leds(uint8_t rgb[DP_LEDS][3]) {
    static const Rgb chase[6] = {C_PINK, C_CYAN, C_YELLOW, C_GREEN, C_ORANGE, C_ICE};
    float t = g->time;
    float sweep = 5 + 5 * sinf(t * 3);
    for (int i = 0; i < DP_LEDS; i++) {
        int pos = i < 11 ? i : 21 - i; // la seconda fila corre a ritroso: cosi' le due file vanno insieme
        Rgb base = 0;
        float lvl = 0;
        if (g->paused) {
            lvl = 0;
        } else if (g->state == ST_TITLE) {
            base = chase[(pos + (int)(t * 5)) % 6];
            lvl = 0.3f;
        } else if (g->state == ST_OVER) {
            base = C_RED;
            lvl = 0.15f + 0.25f * (0.5f + 0.5f * sinf(t * 2.5f));
        } else {
            // il colore della rete (dal ciano al rosso con l'integrita') e uno scanner che va e viene
            base = lerp_rgb(C_RED, C_CYAN, g->integr / 100);
            float d = fabsf((float)pos - sweep);
            lvl = 0.07f + (d < 1.6f ? 0.4f * (1 - d / 1.6f) : 0);
            if (g->boss.on) {
                base = g->boss.hp * 2 < g->boss.max_hp ? 0xff5a3d : C_PINK;
                lvl += 0.2f * (0.5f + 0.5f * sinf(t * 8));
            }
            if (g->boss_banner && g->banner > 0) { // allarme: rosso che lampeggia
                base = C_RED;
                lvl = g->tick % 16 < 8 ? 0.8f : 0.0f;
            }
            if (g->player.locked > 0 && g->tick % 10 < 5) {
                base = C_PINK;
                lvl = 0.6f;
            }
        }
        float c[3] = {(float)((base >> 16) & 0xFF) * lvl, (float)((base >> 8) & 0xFF) * lvl, (float)(base & 0xFF) * lvl};
        if (!g->paused) {
            float p = g->led_pulse * 0.7f, f = g->flash * 255;
            c[0] += (float)((g->led_col >> 16) & 0xFF) * p + f;
            c[1] += (float)((g->led_col >> 8) & 0xFF) * p + f;
            c[2] += (float)(g->led_col & 0xFF) * p + f;
        }
        for (int k = 0; k < 3; k++) {
            float v = (c[k] > 255 ? 255 : c[k]) * LED_MAX;
            rgb[i][k] = (uint8_t)v;
        }
    }
}
