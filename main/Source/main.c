// DEEP PACKET per il badge RomHack Camp 2026 (Tactility 0.8.0-dev): la parte che parla col badge.
// Le regole e il disegno stanno in game.c, che non sa niente della piattaforma.
//
// Il badge si tiene ruotato di 90 gradi in senso orario: la croce finisce sotto il display.
// - Schermo: si scrive direttamente sul pannello con display_draw_bitmap(), saltando LVGL (che a
//   schermo intero non supera i 19 fps). L'SPI porta circa 30 schermi interi al secondo, quindi a
//   ogni fotogramma si mandano solo le piastrelle 16x8 diverse dal fotogramma precedente.
// - Tasti: si leggono dall'expander AW9523B (I2C 0x58), perche' il driver di Tactility ne riporta
//   uno solo alla volta.
// - Audio: il thread dell'app (main) sintetizza i suoni e poi fa da pompa: mixa 256 campioni alla
//   volta e li scrive sullo stream audio di Tactility, che blocca e quindi da' il ritmo. Il gioco
//   gira invece nel timer LVGL.
// - LED: i 22 WS2812 sono del servizio NeoPixel del firmware, che non offre niente alle app. Mentre
//   si gioca il piedino dei LED (GPIO3) viene staccato dall'RMT del firmware e pilotato a mano, un
//   bit alla volta a interrupt spenti; all'uscita torna com'era.
// - Uscita: il tasto A e' il "indietro" del firmware, che chiude da solo l'app in primo piano
//   (APP_EVENT_CLOSE). Qui non si esce mai per conto proprio: l'evento arriverebbe anche all'app
//   sottostante, che si chiuderebbe a sua volta.
#include "game.h"
#include "sound.h"

#include <app/event.h>
#include <app/manager.h>
#include <app/scheduler.h>

#include <lvgl_window_manager/window_manager.h>

#include <tactility/check.h>
#include <tactility/device.h>
#include <tactility/drivers/audio_stream.h>
#include <tactility/drivers/display.h>
#include <tactility/drivers/i2c_controller.h>

#include <lvgl.h>

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <soc/gpio_reg.h>
#include <soc/soc.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_NW 320
#define MAX_NH 240
#define TILE_W 16
#define TILE_H 8

#define HI_PATH "/data/deeppacket.hi"

// Tasti dell'expander, come bit di (P1 << 8) | P0 gia' invertiti (1 = premuto).
#define K_B      (1u << 0)
#define K_PLAY   (1u << 1)
#define K_RIGHT  (1u << 2)
#define K_DOWN   (1u << 3)
#define K_LEFT   (1u << 5)
#define K_UP     (1u << 6)
#define K_PREV   (1u << 8)
#define K_A      (1u << 9)
#define K_NEXT   (1u << 16) // non e' sull'expander: e' GPIO0 dell'ESP32, a massa quando premuto

static uint16_t* fb;    // il fotogramma che il gioco disegna
static uint16_t* shown; // quello che c'e' adesso sul pannello
static uint16_t* strip; // RAM interna adatta al DMA dell'SPI: da qui partono i pezzi
static void* game_mem;
static int nw, nh;

static lv_obj_t* window_root; // se NULL la finestra non c'e' e non si disegna
static lv_obj_t* hidden_root;
static lv_timer_t* timer;
static int flush_marker;
static volatile bool lvgl_painted;
static bool force_full;

static uint32_t last_ms, raw_keys, raw_prev;
static uint32_t stat_ms, stat_frames, stat_game_ms, stat_send_ms, stat_tiles;

// ── quello che game.c chiede alla piattaforma ──────────────────────────────

void dp_platform_sound(enum DpSound sound, float volume) { snd_request(sound, volume); }
void dp_platform_music(bool on) { snd_music(on); }

static void* psram_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }

int dp_platform_load_hi(void) {
    int v = 0;
    FILE* f = fopen(HI_PATH, "r");
    if (f) {
        char buf[16] = {0};
        if (fgets(buf, sizeof(buf), f)) v = atoi(buf);
        fclose(f);
    }
    return v > 0 ? v : 0;
}

// Il gioco gira nel timer di LVGL, e da li' non si deve scrivere su flash: mentre la flash scrive
// la cache e' spenta, e un thread con la pila in RAM esterna (come puo' essere quello di LVGL) va in
// crash a meta' scrittura, lasciando il filesystem rotto. E' successo: tabella FAT cancellata e mai
// riscritta. Quindi il gioco lascia qui il punteggio e lo scrive il thread dell'app (pila in RAM
// interna), tra un pezzo di audio e l'altro.
static volatile int hi_pending = -1;

void dp_platform_save_hi(int score) { hi_pending = score; }

static void write_pending_hi(void) {
    int score = hi_pending;
    if (score < 0) return;
    hi_pending = -1;
    if (score <= dp_platform_load_hi()) return; // mai abbassare quello che c'e' su disco
    FILE* f = fopen(HI_PATH, "w");
    if (f) {
        fprintf(f, "%d\n", score);
        fclose(f);
        printf("DP hi saved %d\n", score);
    }
}

// ── altoparlante ───────────────────────────────────────────────────────────

// L'amplificatore dell'altoparlante e' spento finche' qualcuno non accende la sua linea di
// alimentazione ("speaker_power" nel firmware: survoltore a 5 V su P1.2 dell'expander, piu'
// shutdown dell'ampli su P0.7 attivo basso). Le funzioni power_rail_* non sono esportate alle app,
// quindi si scrivono gli stessi due bit sull'expander. Il firmware spegne il survoltore per conto
// suo quando spegne i LED, percio' mentre si suona i bit vanno ricontrollati spesso.
#define EXP_ADDR 0x58
#define EXP_OUT_P0 0x02
#define EXP_OUT_P1 0x03
#define EXP_P0_AMP_SHUTDOWN 0x80
#define EXP_P1_BOOST 0x04
#define EXP_P1_NEOPIXEL 0x80

static bool boost_was_ours;
static struct Device* audio_dev; // per il volume, dal timer del gioco
static int volume = -1;

static void speaker(bool on) {
    struct Device* i2c = NULL;
    if (device_get_by_name("i2c_internal", &i2c) != ERROR_NONE) return;
    uint8_t p0 = 0, p1 = 0;
    if (i2c_controller_register8_get(i2c, EXP_ADDR, EXP_OUT_P0, &p0, 100) == ERROR_NONE &&
        i2c_controller_register8_get(i2c, EXP_ADDR, EXP_OUT_P1, &p1, 100) == ERROR_NONE) {
        if (on) {
            if (!(p1 & EXP_P1_BOOST)) {
                i2c_controller_register8_set_bits(i2c, EXP_ADDR, EXP_OUT_P1, EXP_P1_BOOST, 100);
                boost_was_ours = true;
            }
            if (p0 & EXP_P0_AMP_SHUTDOWN) i2c_controller_register8_reset_bits(i2c, EXP_ADDR, EXP_OUT_P0, EXP_P0_AMP_SHUTDOWN, 100);
        } else {
            if (!(p0 & EXP_P0_AMP_SHUTDOWN)) i2c_controller_register8_set_bits(i2c, EXP_ADDR, EXP_OUT_P0, EXP_P0_AMP_SHUTDOWN, 100);
            // Il survoltore si spegne solo se l'abbiamo acceso noi e i LED non lo stanno usando.
            if (boost_was_ours && !(p1 & EXP_P1_NEOPIXEL)) i2c_controller_register8_reset_bits(i2c, EXP_ADDR, EXP_OUT_P1, EXP_P1_BOOST, 100);
            boost_was_ours = false;
        }
    }
    device_put(i2c);
}

// ── LED ────────────────────────────────────────────────────────────────────

#define LED_PIN 3
#define LED_PIN_BIT (1u << LED_PIN)
#define GPIO_SIG_PLAIN_OUT 256      // "uscita GPIO semplice" nella matrice dei segnali dell'ESP32-S3
#define GPIO_OEN_FROM_ENABLE_REG (1u << 10)

static uint32_t led_saved_func; // a chi era collegato il piedino (l'RMT del firmware)
static bool led_taken;
static uint32_t cycles_per_us;
static portMUX_TYPE led_mux = portMUX_INITIALIZER_UNLOCKED;

static inline uint32_t ccount(void) {
    uint32_t c;
    __asm__ __volatile__("rsr %0, ccount" : "=a"(c));
    return c;
}

// Il protocollo dei WS2812: per ogni bit il piedino sta alto 0,35 us (zero) o 0,8 us (uno) su un
// periodo di 1,25 us. I tempi si prendono dal contatore di cicli della CPU.
static void __attribute__((noinline)) led_send(const uint8_t* grb, int bytes) {
    uint32_t t0h = cycles_per_us * 35 / 100, t1h = cycles_per_us * 80 / 100, period = cycles_per_us * 125 / 100;
    portENTER_CRITICAL(&led_mux);
    for (int i = 0; i < bytes; i++) {
        uint32_t byte = grb[i];
        for (int bit = 0; bit < 8; bit++, byte <<= 1) {
            uint32_t high = (byte & 0x80) ? t1h : t0h;
            uint32_t start = ccount();
            REG_WRITE(GPIO_OUT_W1TS_REG, LED_PIN_BIT);
            while (ccount() - start < high) {}
            REG_WRITE(GPIO_OUT_W1TC_REG, LED_PIN_BIT);
            while (ccount() - start < period) {}
        }
    }
    portEXIT_CRITICAL(&led_mux);
}

// L'alimentazione dei LED (P1.7 dell'expander, piu' il survoltore a 5 V) la accende e la spegne il
// firmware secondo le sue animazioni: qui si accende soltanto, mai si spegne, per non lasciare il
// firmware con un'idea sbagliata dello stato.
static void led_power_on(void) {
    struct Device* i2c = NULL;
    if (device_get_by_name("i2c_internal", &i2c) != ERROR_NONE) return;
    uint8_t p1 = 0;
    if (i2c_controller_register8_get(i2c, EXP_ADDR, EXP_OUT_P1, &p1, 100) == ERROR_NONE &&
        (p1 & (EXP_P1_NEOPIXEL | EXP_P1_BOOST)) != (EXP_P1_NEOPIXEL | EXP_P1_BOOST))
        i2c_controller_register8_set_bits(i2c, EXP_ADDR, EXP_OUT_P1, EXP_P1_NEOPIXEL | EXP_P1_BOOST, 100);
    device_put(i2c);
}

static void led_show(uint8_t rgb[DP_LEDS][3]) {
    uint8_t grb[DP_LEDS * 3];
    for (int i = 0; i < DP_LEDS; i++) {
        grb[i * 3] = rgb[i][1];
        grb[i * 3 + 1] = rgb[i][0];
        grb[i * 3 + 2] = rgb[i][2];
    }
    led_send(grb, sizeof(grb));
}

static void led_begin(void) {
    // quanti cicli di CPU in un microsecondo
    int64_t t0 = esp_timer_get_time();
    uint32_t c0 = ccount();
    while (esp_timer_get_time() - t0 < 2000) {}
    cycles_per_us = (ccount() - c0) / 2000;
    if (cycles_per_us < 40 || cycles_per_us > 400) {
        printf("DP leds: odd CPU speed (%u cycles/us), leds off\n", (unsigned)cycles_per_us);
        return;
    }
    uint8_t off[DP_LEDS][3] = {0};
    led_show(off); // un giro a vuoto, col piedino ancora dell'RMT: scalda la cache del codice
    led_saved_func = REG_READ(GPIO_FUNC3_OUT_SEL_CFG_REG);
    REG_WRITE(GPIO_OUT_W1TC_REG, LED_PIN_BIT);
    REG_WRITE(GPIO_ENABLE_W1TS_REG, LED_PIN_BIT);
    REG_WRITE(GPIO_FUNC3_OUT_SEL_CFG_REG, GPIO_SIG_PLAIN_OUT | GPIO_OEN_FROM_ENABLE_REG);
    led_taken = true;
    printf("DP leds: %u cycles/us, pin function was 0x%x\n", (unsigned)cycles_per_us, (unsigned)led_saved_func);
}

static void led_end(void) {
    if (!led_taken) return;
    uint8_t off[DP_LEDS][3] = {0};
    led_show(off);
    REG_WRITE(GPIO_FUNC3_OUT_SEL_CFG_REG, led_saved_func);
    led_taken = false;
}

// ── tasti ──────────────────────────────────────────────────────────────────

static uint32_t read_keys(void) {
    struct Device* i2c = NULL;
    if (device_get_by_name("i2c_internal", &i2c) != ERROR_NONE) return raw_keys;
    uint8_t p0 = 0xFF, p1 = 0xFF;
    bool ok = i2c_controller_read_register(i2c, 0x58, 0x00, &p0, 1, 100) == ERROR_NONE &&
              i2c_controller_read_register(i2c, 0x58, 0x01, &p1, 1, 100) == ERROR_NONE;
    device_put(i2c);
    if (!ok) return raw_keys; // una lettura fallita non deve sembrare un rilascio
    uint32_t next = (REG_READ(GPIO_IN_REG) & 1u) ? 0 : K_NEXT; // il firmware lo tiene in ingresso con pull-up
    return next | (((uint32_t)(uint8_t)~p1) << 8) | (uint8_t)~p0;
}

// ── schermo ────────────────────────────────────────────────────────────────

static bool tile_changed(int tx, int ty) {
    int x = tx * TILE_W, y = ty * TILE_H;
    for (int r = 0; r < TILE_H; r++)
        if (memcmp(fb + (y + r) * nw + x, shown + (y + r) * nw + x, TILE_W * 2) != 0) return true;
    return false;
}

static void present(void) {
    struct Device* display = NULL;
    if (device_get_first_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) return;
    int tile_cols = nw / TILE_W;
    for (int ty = 0; ty * TILE_H < nh; ty++) {
        uint32_t m = 0;
        if (force_full) m = 0xFFFFFFFFu;
        else
            for (int tx = 0; tx < tile_cols; tx++)
                if (tile_changed(tx, ty)) m |= 1u << tx;
        if (m == 0) continue;
        m |= (m << 1) & (m >> 1); // chiude i buchi di una piastrella: meno transazioni SPI
        int y = ty * TILE_H;
        for (int tx = 0; tx < tile_cols;) {
            if (!(m & (1u << tx))) { tx++; continue; }
            int end = tx;
            while (end < tile_cols && (m & (1u << end))) end++;
            int x = tx * TILE_W, w = (end - tx) * TILE_W;
            for (int r = 0; r < TILE_H; r++) {
                memcpy(strip + r * w, fb + (y + r) * nw + x, (size_t)w * 2);
                memcpy(shown + (y + r) * nw + x, fb + (y + r) * nw + x, (size_t)w * 2);
            }
            display_draw_bitmap(display, x, y, x + w, y + TILE_H, strip);
            stat_tiles += (uint32_t)(end - tx);
            tx = end;
        }
    }
    force_full = false;
    device_put(display);
}

// Riparo d'emergenza (tasto Next): re-inizializza il pannello. In alcune partite di prova e'
// diventato bianco con il gioco che continuava a girare; la causa non e' stata trovata.
static void repair_display(void) {
    struct Device* display = NULL;
    if (device_get_first_by_type(&DISPLAY_TYPE, &display) != ERROR_NONE) return;
    bool swap = display_get_swap_xy(display), mx = display_get_mirror_x(display), my = display_get_mirror_y(display);
    display_reset(display);
    display_init(display);
    display_swap_xy(display, swap);
    display_mirror(display, mx, my);
    display_disp_on_off(display, true);
    device_put(display);
    force_full = true;
    printf("DP repair\n");
}

// LVGL ha appena scritto sul pannello (barra di stato o altro): ci ha coperti, si rimanda tutto.
static void on_lvgl_flush(lv_event_t* e) {
    (void)e;
    lvgl_painted = true;
}

// ── un fotogramma ──────────────────────────────────────────────────────────

static void tick(lv_timer_t* t) {
    (void)t;
    if (window_root == NULL) return;

    uint32_t now = lv_tick_get();
    uint32_t dt = now - last_ms;
    last_ms = now;
    if (dt > 250) dt = 250;

    raw_prev = raw_keys;
    raw_keys = read_keys();
    if ((raw_keys & K_NEXT) && !(raw_prev & K_NEXT)) repair_display();

    // Con il badge ruotato in senso orario il tasto "su" della croce punta a sinistra.
    uint32_t keys = 0;
    if (raw_keys & K_UP) keys |= DP_KEY_LEFT;
    if (raw_keys & K_DOWN) keys |= DP_KEY_RIGHT;
    // La bomba sta su Prev (riavvolgi), accanto a Play: B e' attaccato ad A, che chiude il gioco.
    if (raw_keys & K_PREV) keys |= DP_KEY_BOMB;
    if (raw_keys & K_PLAY) keys |= DP_KEY_START;

#ifdef DP_TEST_SAVE
    {
        static uint32_t save_ms; static int fake = 1000;
        save_ms += dt;
        if (save_ms >= 2000) { save_ms = 0; fake += 10; dp_platform_save_hi(fake); }
    }
#endif
#ifdef DP_TEST_VOL
    // Prova: simula il tasto del volume tenuto premuto, per riprodurre il crash con la seriale collegata.
    {
        static uint32_t test_ms; static int test_dir = -5;
        test_ms += dt;
        if (test_ms >= 150 && audio_dev != NULL && volume >= 0) {
            test_ms = 0;
            volume += test_dir;
            if (volume <= 60 || volume >= 100) test_dir = -test_dir;
            audio_stream_set_volume(audio_dev, AUDIO_CODEC_DIR_OUTPUT, (float)volume);
            dp_show_volume(volume);
        }
    }
#endif
    // Volume: gli altri due tasti della croce (verso l'alto e verso il basso a badge ruotato).
    // E' il volume di sistema di Tactility, a passi di 5, con ripetizione se si tiene premuto.
    static uint32_t vol_repeat_ms;
    uint32_t vol_keys = raw_keys & (K_RIGHT | K_LEFT);
    if (vol_keys && audio_dev != NULL && volume >= 0) {
        bool fresh = !(raw_prev & vol_keys);
        vol_repeat_ms = fresh ? 0 : vol_repeat_ms + dt;
        if (fresh || vol_repeat_ms >= 140) {
            if (!fresh) vol_repeat_ms = 0;
            volume += (raw_keys & K_RIGHT) ? 5 : -5;
            if (volume < 0) volume = 0;
            if (volume > 100) volume = 100;
            audio_stream_set_volume(audio_dev, AUDIO_CODEC_DIR_OUTPUT, (float)volume);
            dp_show_volume(volume);
        }
    }

    if (lvgl_painted) {
        lvgl_painted = false;
        force_full = true;
    }

    uint32_t t0 = lv_tick_get();
    dp_frame(keys, (float)dt / 1000.0f);
    uint32_t t1 = lv_tick_get();
    present();
    uint32_t t2 = lv_tick_get();

    // Il gioco conta come attivita': senza questo parte il salvaschermo del firmware e ci disegna
    // sopra. In pausa lo si lascia partire.
    if (!dp_paused()) lv_display_trigger_activity(NULL);

    // LED: un fotogramma si' e uno no (ogni invio tiene gli interrupt spenti per 0,7 ms).
    static uint32_t led_frame;
    if (led_taken && (led_frame++ & 1) == 0) {
        uint8_t rgb[DP_LEDS][3];
        dp_leds(rgb);
        led_power_on();
        led_show(rgb);
    }

    stat_frames++;
    stat_ms += dt;
    stat_game_ms += t1 - t0;
    stat_send_ms += t2 - t1;
    if (stat_ms >= 5000) {
        printf("DP fps=%u game_ms=%u send_ms=%u tiles=%u\n", (unsigned)(stat_frames * 1000 / stat_ms),
               (unsigned)(stat_game_ms / stat_frames), (unsigned)(stat_send_ms / stat_frames), (unsigned)(stat_tiles / stat_frames));
        stat_ms = stat_frames = stat_game_ms = stat_send_ms = stat_tiles = 0;
    }
}

static void create_widgets(lv_obj_t* parent, void* user_data) {
    (void)user_data;
    lv_obj_set_style_pad_all(parent, 0, 0);
    lv_obj_set_style_border_width(parent, 0, 0);
    lv_obj_set_style_bg_color(parent, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    // Si usa tutto il pannello. L'albero LVGL sotto lo schermo si nasconde (barra di stato
    // compresa): un oggetto nascosto non viene invalidato, quindi LVGL smette di scrivere sul
    // pannello mentre si gioca. Se scrive comunque, on_lvgl_flush() ci fa rimandare tutto.
    lv_display_t* disp = lv_display_get_default();
    lv_display_add_event_cb(disp, on_lvgl_flush, LV_EVENT_FLUSH_FINISH, &flush_marker);
    hidden_root = parent;
    for (lv_obj_t* up = lv_obj_get_parent(hidden_root); up && lv_obj_get_parent(up); up = lv_obj_get_parent(up)) hidden_root = up;
    lv_obj_add_flag(hidden_root, LV_OBJ_FLAG_HIDDEN);

    force_full = true;
    last_ms = lv_tick_get();
    raw_keys = raw_prev = read_keys();
    window_root = parent;
#ifndef DP_TEST_NOLED
    led_begin();
#endif
    timer = lv_timer_create(tick, 5, NULL);
}

static void destroy_widgets(void* user_data) {
    (void)user_data;
    if (hidden_root) lv_obj_remove_flag(hidden_root, LV_OBJ_FLAG_HIDDEN);
    hidden_root = NULL;
    if (timer) lv_timer_delete(timer);
    led_end();
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(), on_lvgl_flush, &flush_marker);
    timer = NULL;
    window_root = NULL;
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    AppInstanceId app_instance_id = app_scheduler_current_app_id();

    nw = MAX_NW;
    nh = MAX_NH;
    fb = heap_caps_malloc(MAX_NW * MAX_NH * 2, MALLOC_CAP_SPIRAM);
    shown = heap_caps_malloc(MAX_NW * MAX_NH * 2, MALLOC_CAP_SPIRAM);
    game_mem = heap_caps_malloc(dp_mem_size(), MALLOC_CAP_SPIRAM);
    strip = heap_caps_malloc(MAX_NW * TILE_H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (fb == NULL || shown == NULL || game_mem == NULL || strip == NULL) {
        printf("DP out of memory\n");
        free(fb); free(shown); free(game_mem); free(strip);
        return 1;
    }
    memset(fb, 0, MAX_NW * MAX_NH * 2);
    memset(shown, 0, MAX_NW * MAX_NH * 2);
#ifdef DP_RESTORE_HI
    hi_pending = DP_RESTORE_HI; // una tantum: rimette un record andato perso
    write_pending_hi();
#endif
    dp_init(fb, nw, nh, game_mem, lv_tick_get() * 2654435761u, 0, false);

    struct TaskEventGroup event_group = {0};
    task_event_group_construct(&event_group);

    struct AppEventSubscription sub = {0};
    check(app_event_subscribe(&sub, &event_group) == ERROR_NONE);

    WindowId window = window_manager_create_ext(app_instance_id, create_widgets, destroy_widgets, NULL);

    // Audio. Se lo stream non si apre (per esempio lo sta usando il lettore musicale) si gioca muti.
    struct Device* audio = NULL;
    AudioStreamHandle out = NULL;
    uint32_t t0 = lv_tick_get();
    if (!snd_build(psram_alloc, free)) printf("DP sound: out of memory\n");
    else if (device_get_first_active_by_type(&AUDIO_STREAM_TYPE, &audio) != ERROR_NONE) printf("DP sound: no audio device\n");
    else {
        struct AudioStreamConfig config = {.sample_rate = SND_RATE, .bits_per_sample = 16, .channels = 1};
        error_t error = audio_stream_open_output(audio, &config, &out);
        if (error != ERROR_NONE) {
            printf("DP sound: open failed (%d)\n", (int)error);
            out = NULL;
        }
    }
    float system_volume = -1;
    bool muted = false;
    if (audio != NULL) {
        audio_stream_get_volume(audio, AUDIO_CODEC_DIR_OUTPUT, &system_volume);
        audio_stream_get_mute(audio, AUDIO_CODEC_DIR_OUTPUT, &muted);
        volume = (int)(system_volume + 0.5f);
        audio_dev = audio;
    }
    printf("DP sound ready in %u ms, output %s, volume %d%%, muted %d\n", (unsigned)(lv_tick_get() - t0),
           out ? "open" : "closed", volume, (int)muted);
    if (out != NULL) speaker(true);

    static int16_t mix[256];
    uint32_t chunks = 0, chunk_ms = lv_tick_get();
    bool should_close = false;
    while (!should_close) {
        // Con qualcosa da suonare non si aspetta sugli eventi: e' la scrittura sullo stream a
        // bloccare. Nel silenzio non si scrive niente e si dorme sugli eventi.
        TickType_t wait = pdMS_TO_TICKS(20);
        if (out != NULL && snd_mix(mix, 256)) {
            size_t written = 0;
            error_t error = audio_stream_write(out, mix, sizeof(mix), &written, pdMS_TO_TICKS(200));
            wait = (error == ERROR_NONE && written > 0) ? 0 : pdMS_TO_TICKS(20);
            if (chunks % 4 == 0) speaker(true); // il firmware puo' aver spento il survoltore
            chunks++;
            if (lv_tick_get() - chunk_ms >= 5000) { // attesi ~86 pezzi al secondo
                printf("DP audio chunks/s=%u\n", (unsigned)(chunks / 5));
                chunks = 0;
                chunk_ms = lv_tick_get();
            }
        }
        task_event_group_wait_any(&event_group, NULL, wait);
        write_pending_hi();

        struct AppEvent event;
        while (app_event_poll(&sub, &event) == ERROR_NONE) {
            if (event.type == APP_EVENT_CLOSE) {
                should_close = true;
                break;
            }
        }
    }

    // Prima via la finestra (e con lei il timer del gioco), poi l'audio.
    window_manager_remove(window);
    write_pending_hi();
    audio_dev = NULL;
    if (out != NULL) speaker(false);
    if (out != NULL) audio_stream_close(out);
    if (audio != NULL) device_put(audio);
    check(app_event_unsubscribe(&sub) == ERROR_NONE);
    task_event_group_destruct(&event_group);
    free(fb);
    free(shown);
    free(game_mem);
    free(strip);
    snd_release(free); // dopo window_manager_remove: il gioco non chiede piu' suoni

    return 0;
}
