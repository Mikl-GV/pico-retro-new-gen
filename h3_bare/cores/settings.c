#include <string.h>
#include <stdio.h>
#include "fb_text.h"
#include "fat.h"
#include "sd.h"
#include "systems.h"
#include "uart.h"
#include "usb_kbd.h"
#include "sega_pad.h"
#include "remap.h"
#include "h3_hs_timer.h"
#include "wifi_layer.h"
#include "net_ftp.h"
#include "h3_sdc.h"   /* struct h3_wifi_ap, scan_ap_get */
#include "i2s.h"      /* r898: громкость (i2s_volume/i2s_volume_pct) + тест-тон */
extern int printf(const char* fmt, ...);

// r118: SRAM A1 почта калибровки тача (определена в tft_drv.c — дублируем
// адреса). .coherent между ядрами на этой плате не работает, поэтому запуск
// и результат калибровки идут через некэшируемую SRAM A1.
#define CAL_CMD (*(volatile uint32_t*)0x34u)   // core0→CPU1: 1 = калибровка
#define CAL_OK  (*(volatile uint32_t*)0x38u)   // CPU1→core0: 1 = OK
#define CAL_RX  ((volatile uint32_t*)0x3Cu)    // CPU1→core0: rx4[5]
#define CAL_RY  ((volatile uint32_t*)0x50u)    // CPU1→core0: ry4[5]

// r135: меню настроек на TFT (слоты, см. tft_drv.c)
#define SET_CMD   (*(volatile uint32_t*)0x78u) // core0→CPU1: 1 = режим настроек
#define SET_EV    (*(volatile uint32_t*)0x80u) // CPU1→core0: тап (0..7, 8=Back)
#define SET_EPOCH (*(volatile uint32_t*)0x84u) // core0→CPU1: перерисовать
#define SET_MODE  (*(volatile uint32_t*)0x88u) // core0→CPU1: подрежим (0=список,1=partition,2=confirm,3=result)
#define SET_INFO  (*(volatile uint32_t*)0x8Cu) // core0→CPU1: результат подрежима (create-счётчики)

uint16_t emu_period_us = 16667;   // 60 Гц по умолчанию
uint8_t  a2600_diff_expert = 0;   // Novice по умолчанию
uint8_t  a2600_tv_mode    = 2;   // A2600 TV-режим: 0 = NTSC, 1 = PAL, 2 = Auto (автодетект Stella)
// r1184: развертка Atari 5200 и 7800 — отдельные пункты меню.
// A5200: 0 = NTSC (60 Гц, дефолт — так идут почти все картриджи), 1 = PAL (50 Гц).
uint8_t  a5200_tv_pal     = 0;
// A7800: 0 = NTSC, 1 = PAL, 2 = Auto (по байту региона в заголовке картриджа).
uint8_t  a7800_tv_mode    = 2;
extern int g_video_vsync;   // r1647: двойная буферизация (emu.c), 0 = выкл.

#define PHYS_W 1024
#define PHYS_H 600

#define FOOTER_Y (PHYS_H - 30)

static void sega_pad_test_run(void);   // прототип — определён ниже
static int input_wait(void);           // определена ниже — для touch_cal_run

// r112: калибровка тача — вызов из меню настроек
// r118: команда и результат — через SRAM-почту (TFT_CMD/CAL_*). CPU1 рисует
// мишени, кладёт результат в CAL_OK/CAL_RX/CAL_RY и снимает CAL_CMD=0.
static void touch_cal_run(void) {
    fb_clear();
    fb_puts_s(60, 150, "Touch calibration...", 2, 0x00FFAA00);
    fb_puts_s(60, 200, "tap 5 TFT targets (1-4-C)", 1, 0x00FFFFFF);
    fb_puts_s(60, 225, "ESC - cancel", 1, 0x00888888);
    fb_flush();

    CAL_OK = 0;    // r119: чистим результат перед запуском (SRAM не zero-инициализируется)
    CAL_CMD = 1;

    // ждём завершения калибровки: CPU1 выходит сам по 5 тапам (снимет
    // CAL_CMD в 0), либо прерываем по ESC с клавиатуры/геймпада, либо
    // r0.417 (L11): таймаут ~30 с — CPU1 не стартовал / тач молчит: не висеть.
    int cancelled = 0;
    int timeout = 0;
    while (CAL_CMD == 1) {
        int k = usb_input_poll();
        if (k == 41) {              // ESC — прервать калибровку
            cancelled = 1;
            CAL_CMD = 0;
            break;
        }
        for (int j = 0; j < 1000; j++) udelay(100);   // ~100 мс
        if (++timeout > 300) { CAL_CMD = 0; break; }  // ~30 с
    }

    int calok = (int)CAL_OK;

    fb_clear();
    if (cancelled) {
        fb_puts_s(60, 100, "Cancelled", 2, 0x00FFAA00);
        fb_puts_s(60, 150, "Calibration not changed", 1, 0x00FFFFFF);
    } else if (calok) {
        fb_puts_s(60, 100, "OK", 2, 0x0000FF00);
        fb_puts_s(60, 150, "Touch calibrated!", 2, 0x00FFAA00);
    } else {
        fb_puts_s(60, 100, "NOT OK", 2, 0x00FF4444);
        fb_puts_s(60, 150, "Repeat calibration", 1, 0x00FFFFFF);
    }
    for (int i = 0; i < 5; i++) {
        char buf[64];
        snprintf(buf, 64, "pt%d rx=%d ry=%d", i + 1,
                 (int)(int32_t)CAL_RX[i], (int)(int32_t)CAL_RY[i]);
        fb_puts_s(60, 180 + i * 20, buf, 1, 0x00AAAAAA);
    }
    fb_puts_s(60, 300, "Press any key", 1, 0x00888888);
    fb_flush();
    input_wait();
}

static const char* key_name(uint8_t sc) {
    switch (sc) {
        case 4: return "A"; case 5: return "B"; case 6: return "C"; case 7: return "D";
        case 8: return "E"; case 9: return "F"; case 10: return "G"; case 11: return "H";
        case 12: return "I"; case 13: return "J"; case 14: return "K"; case 15: return "L";
        case 16: return "M"; case 17: return "N"; case 18: return "O"; case 19: return "P";
        case 20: return "Q"; case 21: return "R"; case 22: return "S"; case 23: return "T";
        case 24: return "U"; case 25: return "V"; case 26: return "W"; case 27: return "X";
        case 28: return "Y"; case 29: return "Z";
        case 30: return "1"; case 31: return "2"; case 32: return "3"; case 33: return "4";
        case 34: return "5"; case 35: return "6"; case 36: return "7"; case 37: return "8";
        case 38: return "9"; case 39: return "0";
        case 40: return "Enter"; case 41: return "ESC"; case 42: return "BkSp"; case 43: return "Tab";
        case 44: return "Space";
        case 79: return "RArr"; case 80: return "LArr"; case 81: return "DArr"; case 82: return "UArr";
        case 89: return "K1";
        default: return "??";
    }
}

static int input_wait(void) {
    for (;;) {
        int k = usb_input_poll();
        if (k) return k;
        // r155: холостая итерация — пауза ~1 кадр, иначе usb_input_poll
        // дёргает I2C геймпада каждые 2 мс (500 сканов/с) и джой «тупит»
        // от гонок PA_DAT с TFT-ядром (то же, что в главном меню).
        udelay(16000);
    }
}

// --- Input Test with NES Famicom D-pad diagram ---
static void draw_pad(int cx, int cy, int active_bits) {
    uint32_t on  = 0x0000FF00;  // зелёный = нажато
    uint32_t off = 0x00444444;  // серый = фон

    // Cross D-pad: centre at (cx, cy), arms 50px, thickness 16px
    // Up = bit3 (0x08), Down = bit2 (0x04), Left = bit1 (0x02), Right = bit0 (0x01)
    int arm = 50, thick = 16;
    // Vertical bar (up + down)
    fb_fill_rect(cx - thick/2, cy - arm, thick, arm*2, off);
    // Horizontal bar (left + right)
    fb_fill_rect(cx - arm, cy - thick/2, arm*2, thick, off);
    // Centre circle
    fb_fill_rect(cx - thick/2, cy - thick/2, thick, thick, 0x00666666);

    // Active overlays
    if (active_bits & 0x08) fb_fill_rect(cx - thick/2, cy - arm, thick, arm, on);     // Up
    if (active_bits & 0x04) fb_fill_rect(cx - thick/2, cy, thick, arm, on);           // Down
    if (active_bits & 0x02) fb_fill_rect(cx - arm, cy - thick/2, arm, thick, on);     // Left
    if (active_bits & 0x01) fb_fill_rect(cx, cy - thick/2, arm, thick, on);           // Right

    // Labels
    fb_puts_s(cx - 8, cy - arm - 20, "Up", 1, 0x00FFFFFF);
    fb_puts_s(cx - 12, cy + arm + 5, "Down", 1, 0x00FFFFFF);
    fb_puts_s(cx - arm - 28, cy - 8, "Left", 1, 0x00FFFFFF);
    fb_puts_s(cx + arm + 5, cy - 8, "Right", 1, 0x00FFFFFF);

    // A/B buttons (to the right of d-pad)
    int bx = cx + arm + 100, by = cy;
    // A button (bit7 = 0x80) — outer circle
    fb_fill_rect(bx + 40, by - 8, 24, 16, off);
    fb_fill_rect(bx + 44, by - 12, 16, 24, off);
    if (active_bits & 0x80) {
        fb_fill_rect(bx + 40, by - 8, 24, 16, on);
        fb_fill_rect(bx + 44, by - 12, 16, 24, on);
    }
    // B button (bit6 = 0x40)
    fb_fill_rect(bx + 10, by - 8, 24, 16, off);
    fb_fill_rect(bx + 14, by - 12, 16, 24, off);
    if (active_bits & 0x40) {
        fb_fill_rect(bx + 10, by - 8, 24, 16, on);
        fb_fill_rect(bx + 14, by - 12, 16, 24, on);
    }
    fb_puts_s(bx + 44, by + 12, "A", 1, active_bits & 0x80 ? on : 0x00AAAAAA);
    fb_puts_s(bx + 18, by + 12, "B", 1, active_bits & 0x40 ? on : 0x00AAAAAA);

    // Start/Select (below A/B)
    int sy = cy + arm + 40;
    fb_fill_rect(bx, sy, 30, 14, off);     // Select
    fb_fill_rect(bx + 45, sy, 30, 14, off); // Start
    if (active_bits & 0x20) fb_fill_rect(bx, sy, 30, 14, on);      // Select
    if (active_bits & 0x10) fb_fill_rect(bx + 45, sy, 30, 14, on); // Start
    fb_puts_s(bx + 1, sy + 16, "Sel", 1, active_bits & 0x20 ? on : 0x00AAAAAA);
    fb_puts_s(bx + 46, sy + 16, "Strt", 1, active_bits & 0x10 ? on : 0x00AAAAAA);
}

static void input_test_run(void) {
    for (;;) {
        // build NES pad bits from current key state
        uint8_t keys[6];
        int n = usb_kbd_get_raw(keys, 6);
        uint8_t pad = 0;
        for (int i = 0; i < n; i++) {
            uint8_t sc = keys[i];
            if (sc == 82) pad |= 0x08;  // UArrow = Up
            if (sc == 81) pad |= 0x04;  // DArrow = Down
            if (sc == 80) pad |= 0x02;  // LArrow = Left
            if (sc == 79) pad |= 0x01;  // RArrow = Right
            if (sc == 29) pad |= 0x80;  // Z = A
            if (sc == 27) pad |= 0x40;  // X = B
            if (sc == 40) pad |= 0x10;  // Enter = Start
            if (sc == 22) pad |= 0x20;  // S = Select
        }

        fb_draw_stars();
        fb_puts_s(60, 15, "Input Test — NES Famicom", 2, 0x00FF0000);

        // Draw controller diagram
        draw_pad(300, 200, pad);

        // Key list (left side)
        int y = 80;
        fb_puts_s(80, y, "Pressed keys:", 1, 0x00FFFF00);
        y += 24;
        if (n == 0) {
            fb_puts_s(100, y, "(none)", 1, 0x00888888);
            y += 24;
        }
        for (int i = 0; i < n; i++) {
            char buf[40];
            int pos = 0;
            uint8_t sc = keys[i];
            int u = sc / 100; if (u) buf[pos++] = '0'+u;
            u = (sc/10)%10; buf[pos++] = '0'+u;
            buf[pos++] = '0'+(sc%10);
            buf[pos++] = ' '; buf[pos++] = '(';
            const char* kn = key_name(sc);
            while (*kn) buf[pos++] = *kn++;
            buf[pos++] = ')'; buf[pos] = 0;
            fb_puts_s(100, y, buf, 1, 0x00FFFFFF);
            y += 22;
        }

        // Mapping legend
        y = 80;
        int x = 560;
        fb_puts_s(x, y, "Mapping:", 1, 0x00FFFF00); y += 24;
        fb_puts_s(x, y, "Arrows = D-Pad", 1, 0x00AAAAAA); y += 20;
        fb_puts_s(x, y, "Z = A    X = B", 1, 0x00AAAAAA); y += 20;
        fb_puts_s(x, y, "Enter = Start", 1, 0x00AAAAAA); y += 20;
        fb_puts_s(x, y, "S = Select", 1, 0x00AAAAAA); y += 20;
        fb_puts_s(x, y, "ESC = Exit", 1, 0x00AAAAAA);

        fb_puts(60, FOOTER_Y, "ESC: back", 0x00888888);
        fb_flush();

        int k = input_wait();
        if (k == 41) return;
    }
}

// --- Sega 6-button gamepad test (PCF8574@0x20, TWI0 PA11/PA12) ---
// Показывает побитный скан по фазам SELECT (классический протокол):
//   raw[0] = ЦИКЛ1 TH=1: Up/Dn/L/R + B/C (TL/TR)
//   raw[1] = ЦИКЛ1 TH=0: A/Start (TL/TR)
//   raw[2] = ЦИКЛ3 TH=1: Z/Y/X/Mode (D0-D3)
// Выход: клавиша ESC или УДЕРЖАНИЕ Start ~0.8 с (не B — B это кнопка теста).
static void sega_pad_test_run(void) {
    sega_pad_init();

    uint16_t prev = 0xFFFF;
    uint32_t last_tick = 0;
    uint32_t start_hold = 0;
    uint32_t no_start_since = 0;   // r155: сколько времени Start отсутствует
    for (;;) {
        // --- СВОЙ слой: один аппаратный скан на кадр, антидребезг внутри ---
        usb_pad_update();
        uint16_t pad = usb_pad_get();

        // Печать только при смене состояния (нажатие/отпускание) — без спама
        if (pad != prev) {
            uint8_t raw[3];
            sega_pad_get_raw(raw);
            uint32_t st = sega_pad_get_status();
            char line[160];
            snprintf(line, sizeof(line),
                "SEGA: r=%02X/%02X/%02X 0x%04X ack=%d pad=%d t=%uus",
                raw[0], raw[1], raw[2], pad,
                !!(st & SEGA_STATUS_ACK), !!(st & SEGA_STATUS_PAD),
                (unsigned)sega_pad_get_scan_us());
            uart_puts(line);
            uart_puts("\n");
            prev = pad;
        }

        fb_draw_stars();
        fb_puts_s(60, 30, "Sega 6-button gamepad", 2, 0x00FFAA00);
        fb_fill_rect(60, 60, 220, 2, 0x00FFFFFF);

        int y = 90;
        uint8_t raw[3];
        sega_pad_get_raw(raw);
        char buf[96];

        fb_puts_s(80, y, "Raw reads (1=released, 0=pressed):", 1, 0x00FFFF00); y += 24;
        snprintf(buf, sizeof(buf), "TH1: %02X  Up=%d Dn=%d L=%d R=%d B=%d C=%d",
            raw[0], !!(raw[0]&0x01), !!(raw[0]&0x02), !!(raw[0]&0x04), !!(raw[0]&0x08),
            !!(raw[0]&0x10), !!(raw[0]&0x20));
        fb_puts_s(100, y, buf, 1, 0x00FFFFFF); y += 20;
        snprintf(buf, sizeof(buf), "TH0: %02X  A=%d St=%d",
            raw[1], !!(raw[1]&0x10), !!(raw[1]&0x20));
        fb_puts_s(100, y, buf, 1, 0x00FFFFFF); y += 20;
        snprintf(buf, sizeof(buf), "C3 : %02X  Z=%d Y=%d X=%d Mode=%d",
            raw[2], !!(raw[2]&0x01), !!(raw[2]&0x02), !!(raw[2]&0x04), !!(raw[2]&0x08));
        fb_puts_s(100, y, buf, 1, 0x00FFFFFF); y += 26;

        snprintf(buf, sizeof(buf), "Time: %uus  Raw: %02X/%02X/%02X",
            (unsigned)sega_pad_get_scan_us(), raw[0], raw[1], raw[2]);
        fb_puts_s(80, y, buf, 1, 0x00AAAAAA); y += 26;

        // Сводка какие кнопки зажаты
        static const struct { uint16_t bit; const char* name; } map[] = {
            { 0x001, "Up" }, { 0x002, "Down" }, { 0x004, "Left" }, { 0x008, "Right" },
            { 0x010, "A" }, { 0x020, "B" }, { 0x040, "C" }, { 0x080, "Start" },
            { 0x100, "X" }, { 0x200, "Y" }, { 0x400, "Z" }, { 0x800, "Mode" },
        };
        fb_puts_s(80, y, "Pressed:", 1, 0x00FFFF00); y += 24;
        int any = 0;
        for (int i = 0; i < 12; i++) {
            if (pad & map[i].bit) {
                any = 1; fb_puts_s(100, y, map[i].name, 1, 0x0000FF66); y += 20;
            }
        }
        if (!any) { fb_puts_s(100, y, "(none)", 1, 0x00888888); y += 20; }

        fb_puts(60, FOOTER_Y, "ESC / hold Start: back", 0x00888888);
        fb_flush();

        // Ограничение ~60 fps для комфорта.
        // r155: правильная мкс-пауза через udelay (множитель 97 в udelay.c).
        // Раньше стояло h3_hs_timer_delay((16667-elapsed)*24) — множитель 24
        // от старой шкалы 24 МГц: при 97 МГц тест крутился в ~4 раза быстрее.
        uint32_t now = h3_hs_timer_lo_us();
        uint32_t elapsed = now - last_tick;
        if (elapsed < 16667) udelay(16667 - elapsed);
        last_tick = h3_hs_timer_lo_us();

        // Выход: клавиша ESC (41), или удержание Start ~0.8 с (бит 0x0080).
        // НЕ через usb_input_poll — он мапит B в ESC; здесь обрабатываем
        // слой геймпада напрямую (скан уже сделан в начале кадра).
        // r155: счётчик НЕ сбрасывается на одиночном «моргании» скана —
        // start_hold теряется только если Start отсутствует >200 мс подряд.
        // Иначе дребезг/сбой I2C не давал выйти (тест «зависал» на выходе).
        int k = usb_kbd_poll();
        if (k == 41) return;
        if (pad & 0x0080) {
            no_start_since = 0;
            if (!start_hold) start_hold = h3_hs_timer_lo_us();
            else if (h3_hs_timer_lo_us() - start_hold > 800000) return;
        } else if (start_hold) {
            uint32_t ns = now;
            if (!no_start_since) no_start_since = ns;
            else if (ns - no_start_since > 200000) { start_hold = 0; no_start_since = 0; }
        }
    }
}

// --- Создать одну папку ---
// Возвращает: 1 = создана, 2 = уже существует, 0 = ошибка
static int ensure_dir(const char* name) {
    if (!name || !name[0]) return 2;
    fat_entry_t e;
    if (fat_find("/roms", name, &e)) return 2;

    int r = fat_mkdir("/roms", name);
    if (r < 0) printf("mkdir fail: %s\n", name);
    return r >= 0 ? 1 : 0;
}

// Пункты меню настроек (порядок совпадает с TFT-меню: tft_drv.c items[])
enum {
    SET_CREATE_FOLDERS = 0,
    SET_INPUT_TEST,
    SET_A2600_DIFF,
    SET_SEGA_PAD,
    SET_KEYBOARD_REMAP,
    SET_TOUCH_CAL,
    SET_PART_INFO,
    // r500 (П1 сессии): TV-режим A2600 добавлен В КОНЕЦ enum — порядок первых
    // пунктов совпадает с TFT-меню (tft_drv.c items[]), сдвигать индексы нельзя.
    SET_A2600_TV,
    // r797: пункт WiFi-трансфера добавлен В КОНЕЦ — индексы первых пунктов
    // совпадают с TFT-меню (tft_drv.c items[]), сдвигать нельзя.
    SET_WIFI_TRANSFER,
    // r896 (этап 3 звука): тест-тон с выбором частоты (440/1000/3000 Гц) —
    // запуск по команде из меню, не ловля на старте. Тоже в конец.
    SET_AUDIO_TONE,
    // r898: громкость — ←/→, по умолчанию 10%. В конец (TFT-индексы не трогаем).
    SET_AUDIO_VOLUME,
    // r1184: TV-режим Atari 5200 и 7800. В конец enum — числовые значения
    // существующих пунктов (и TFT-индексы) не сдвигаются; порядок отображения
    // задаёт set_order[] ниже.
    SET_A5200_TV,
    SET_A7800_TV,
    // r1647: «Video: no tearing (+1 frame)» — двойная буферизация
    // программного FB (fb_flip_set). Применяется на входе в эмулятор,
    // в конец enum — TFT-индексы первых пунктов не сдвигаются.
    SET_VIDEO_VSYNC,
    SET_COUNT,
};

static const char* const set_labels[SET_COUNT] = {
    "Create ROM system folders",
    "Input Test (NES)",
    "Atari 2600 Difficulty",
    "Sega 6-button gamepad",
    "Keyboard remap (per system)",
    "Touch Calibration (TFT)",
    "ROM partition info",
    "Atari 2600 TV mode",
    "WiFi Transfer (FTP)",
    "Audio test tone",
    "Volume",
    "Atari 5200 TV mode",
    "Atari 7800 TV mode",
    "Video: no tearing (+1 frame)",
};

// r1142: ПОРЯДОК ОТОБРАЖЕНИЯ HDMI-меню настроек (позиция → номер пункта SET_*).
// Значения enum SET_* трогать НЕЛЬЗЯ — от них зависят числовые case в текущем
// диспетчере и тап-индексы TFT-меню (tft_drv.c items[7], case 0..6). Поэтому
// перестановка делается ТОЛЬКО через этот массив порядка: sel/scroll в
// settings_run позиционируются по индексу рендера, реальный номер пункта
// извлекается set_order[pos]. Новый порядок задан владельцем.
static const uint8_t set_order[SET_COUNT] = {
    SET_WIFI_TRANSFER,   // 0: WiFi Transfer (FTP)
    SET_AUDIO_TONE,      // 1: Audio test tone
    SET_AUDIO_VOLUME,    // 2: Volume
    SET_A2600_DIFF,      // 3: Atari 2600 Difficulty
    SET_A2600_TV,        // 4: Atari 2600 TV mode
    SET_A5200_TV,        // 5: Atari 5200 TV mode
    SET_A7800_TV,        // 6: Atari 7800 TV mode
    SET_INPUT_TEST,      // 7: Input Test (NES)
    SET_SEGA_PAD,        // 8: Sega 6-button gamepad
    SET_KEYBOARD_REMAP,  // 9: Keyboard remap (per system)
    SET_TOUCH_CAL,       // 10: Touch Calibration (TFT)
    SET_PART_INFO,       // 11: ROM partition info
    SET_CREATE_FOLDERS,  // 12: Create ROM system folders
    SET_VIDEO_VSYNC,     // 13: Video: no tearing (+1 frame)
};

// Позиция номера пункта SET_* в порядке отображения set_order[] — для быстрых
// клавиш 1..7 (sel должен быть Позицией, а не номером пункта).
static int set_pos_of(int set_idx) {
    for (int i = 0; i < SET_COUNT; i++)
        if (set_order[i] == set_idx) return i;
    return 0;
}

// r896 (этап 3 звука): подменю «Audio test tone» — выбор частоты стрелками,
// Enter запускает тон. Проверка тракта I2S0/усилителя на стенде по команде.
// r897: правильные коды клавиш (Up=82, Down=81, Enter=40, ESC=41 — как в
// главном цикле settings) + перерисовка только по событию (input_wait вместо
// горячего цикла с fb_flush каждый проход → экран не мерцает).
// r948: тон стал ПРЯМЫМ (core0 → TX FIFO, без кольца и без CPU2) — молчание
// теста теперь означает именно «нет тракта/усилителя», а не «мёртвый CPU2».
// Пункт «All three» проигрывает 440/1000/4000 подряд — одна проверка на все три.
// Результат (код возврата) показывается строкой под списком.
#define TONE_ITEMS 5
static void audio_tone_submenu(void) {
    static const int freqs[3] = { 440, 1000, 4000 };
    static const char* const flabels[TONE_ITEMS] = {
        "",                              // 0 — строка выбора пути (текст ниже)
        "All three (440/1000/4000)",     // 1
        "440 Hz", "1000 Hz", "4000 Hz"   // 2..4
    };
    int sel = 1;                 // по умолчанию — «все три»
    int path = 0;                // 0 = Direct (core0 → FIFO), 1 = CPU2 (ring → FIFO)
    char status[80];
    status[0] = 0;

    // Рисуем один раз до первой клавиши.
    int dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear();
            fb_puts_s(60, 40, "Audio test tone", 2, 0x00FFAA00);
            fb_fill_rect(60, 70, 200, 2, 0x00FFFFFF);
            for (int i = 0; i < TONE_ITEMS; i++) {
                int y = 110 + i * 36;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00FFFFFF;
                if (i == sel)
                    fb_fill_rect(50, y - 4, PHYS_W - 100, 28, 0x00181818);
                if (i == sel)
                    fb_puts_s(58, y, ">", 1, 0x00FFFF00);
                const char* txt = flabels[i];
                if (i == 0)
                    txt = path ? "Path: CPU2 (ring -> FIFO)"
                               : "Path: Direct (core0 -> FIFO)";
                fb_puts_s(80, y, txt, 1, clr);
            }
            if (status[0])
                fb_puts(60, 110 + TONE_ITEMS * 36 + 8, status, 0x0000FFAA);
            fb_puts(60, FOOTER_Y, "  ^v : select    Enter : play / toggle path    ESC : back", 0x00888888);
            fb_flush();
            dirty = 0;
        }

        int k = input_wait();               // ждёт клавишу (без мерцания)
        if (k == 41) return;                // ESC
        else if (k == 82) { sel--; if (sel < 0) sel = TONE_ITEMS - 1; dirty = 1; }  // Up
        else if (k == 81) { sel++; if (sel >= TONE_ITEMS) sel = 0; dirty = 1; }     // Down
        else if (k == 40) {                 // Enter
            // Первый пункт — переключатель пути вывода: кто монопольно владеет
            // TX FIFO на время теста (core0 напрямую либо CPU2 через кольцо).
            if (sel == 0) { path ^= 1; dirty = 1; continue; }

            fb_clear();
            fb_puts_s(60, 180, "Playing...", 2, 0x00FFFFFF);
            fb_puts_s(60, 220, path ? "via CPU2 (ring)" : "via core0 (direct)", 1, 0x00AAAAAA);
            fb_puts_s(60, 250, flabels[sel], 1, 0x00AAAAAA);
            fb_flush();
            int rc;
            if (sel == 1) {
                // Все три подряд с паузой, чтобы тона различались на слух.
                rc = 0;
                for (int i = 0; i < 3 && rc == 0; i++) {
                    rc = path ? i2s_test_tone_cpu2(freqs[i], 1200)
                              : i2s_test_tone_freq(freqs[i], 1200);
                    if (rc == 0) udelay(120000);
                }
            } else {
                int hz = freqs[sel - 2];
                rc = path ? i2s_test_tone_cpu2(hz, 1500)
                          : i2s_test_tone_freq(hz, 1500);
            }
            if (rc == 0)
                snprintf(status, sizeof(status), "OK: %s played", path ? "CPU2" : "core0");
            else if (rc == -1)
                snprintf(status, sizeof(status), "I2S NOT READY (init/PLL failed)");
            else
                snprintf(status, sizeof(status), "%s not draining", path ? "CPU2/ring" : "FIFO");
            dirty = 1;
        }
    }
}

// Рисуем меню настроек с курсором и вертикальным скроллом.
// SET_COUNT пунктов > видимой области нельзя — рисуем окно [scroll, scroll+V).
// r702: добавлен скролл (раньше все 15+ пунктов рисовались, залезая на футер).
#define SET_VISIBLE 12

static void settings_draw(int sel, int scroll) {
    fb_draw_stars();
    fb_puts_s(60, 40, "Settings", 2, 0x00FF0000);
    fb_fill_rect(60, 70, 200, 2, 0x00FFFFFF);

    // Удержание курсора в пределах видимого окна (страховка на случай, если
    // scroll и sel рассинхронизировались).
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + SET_VISIBLE) scroll = sel - SET_VISIBLE + 1;

    int y = 110;
    int last = scroll + SET_VISIBLE;
    if (last > SET_COUNT) last = SET_COUNT;
    for (int i = scroll; i < last; i++) {
        int set_idx = set_order[i];        // r1142: номер пункта по позиции рендера
        int is_sel = (i == sel);
        uint32_t clr = is_sel ? 0x00FFFF00 : 0x00FFFFFF;
        if (is_sel)
            fb_fill_rect(50, y - 4, PHYS_W - 100, 28, 0x00181818);
        // маркер курсора
        if (is_sel)
            fb_puts_s(58, y, ">", 1, 0x00FFFF00);
        fb_puts_s(80, y, set_labels[set_idx], 1, clr);

        // Значение справа (для переключаемых)
        if (set_idx == SET_A2600_DIFF) {
            fb_puts_s(440, y, a2600_diff_expert ? "Expert" : "Novice", 1, 0x00AAAAAA);
        }
        if (set_idx == SET_AUDIO_VOLUME) {
            char vbuf[16];
            int vpct = i2s_volume_pct();
            snprintf(vbuf, sizeof(vbuf), "%d%%", vpct);
            fb_puts_s(440, y, vbuf, 1, 0x00AAAAAA);
        }
        if (set_idx == SET_A2600_TV) {
            fb_puts_s(440, y,
                      a2600_tv_mode == 2 ? "Auto" : (a2600_tv_mode ? "PAL" : "NTSC"),
                      1, 0x00AAAAAA);
        }
        if (set_idx == SET_A5200_TV) {
            fb_puts_s(440, y, a5200_tv_pal ? "PAL" : "NTSC", 1, 0x00AAAAAA);
        }
        if (set_idx == SET_A7800_TV) {
            fb_puts_s(440, y,
                      a7800_tv_mode == 2 ? "Auto" : (a7800_tv_mode ? "PAL" : "NTSC"),
                      1, 0x00AAAAAA);
        }
        if (set_idx == SET_VIDEO_VSYNC) {
            fb_puts_s(440, y, g_video_vsync ? "On" : "Off", 1, 0x00AAAAAA);
        }
        y += 34;
    }

    // Индикаторы скролла (если есть что скрыто сверху/снизу)
    if (scroll > 0)
        fb_puts(58, 85, "^", 0x00888888);
    if (last < SET_COUNT)
        fb_puts(58, PHYS_H - 58, "v", 0x00888888);

    fb_puts(60, FOOTER_Y, "  ^v : select    Enter : action    ESC : back", 0x00888888);
    fb_flush();
}

// Создание папок с ДВОЙНЫМ подтверждением
static void create_folders_flow(void) {
    // Проверяем, есть ли /roms
    fat_entry_t dummy;
    int has_roms = fat_find("/", "roms", &dummy);
    if (!has_roms) {
        fb_clear();
        fb_text_center("ROM partition not found!", 100, 2, 0x00FF4444);
        fb_puts_s(60, 160, "Create a FAT32 partition on the SD", 1, 0x00FFFFFF);
        fb_puts_s(60, 185, "and create folder 'roms' in its root.", 1, 0x00FFFFFF);
        fb_puts_s(60, 210, "Then come back and try again.", 1, 0x00FFFFFF);
        fb_puts_s(60, 260, "Press any key", 1, 0x00888888);
        fb_flush();
        input_wait();
        return;
    }

    // Подтверждение 1: предупреждение
    for (;;) {
        fb_clear();
        fb_puts_s(60, 60, "Create ROM system folders?", 2, 0x00FFAA00);
        fb_puts_s(60, 120, "This will create /roms/<system>/", 1, 0x00FFFFFF);
        fb_puts_s(60, 145, "for ALL registered systems on SD.", 1, 0x00FFFFFF);
        fb_puts_s(60, 175, "No data will be deleted.", 1, 0x00AAAAAA);
        fb_puts_s(80, 260, "  Enter: continue    ESC: cancel", 1, 0x00888888);
        fb_flush();
        int k = input_wait();
        if (k == 41) return;                    // ESC -> отмена
        if (k == 40) break;  // Enter -> дальше
    }

    // Подтверждение 2: финальное
    for (;;) {
        fb_clear();
        fb_puts_s(60, 80, "Are you SURE?", 2, 0x00FF4444);
        fb_puts_s(60, 140, "This writes folders to the SD card", 1, 0x00FFFFFF);
        fb_puts_s(60, 165, "and is not reversible.", 1, 0x00FFFFFF);
        fb_puts_s(80, 260, "  Enter: CREATE    ESC: cancel", 1, 0x00888888);
        fb_flush();
        int k = input_wait();
        if (k == 41) return;                    // ESC -> отмена
        if (k == 40) break;  // Enter -> создаём
    }

    // Создание: для систем с alt_dir создаём ОБЕ папки (dir/alt),
    // т.к. меню может искать ROM-папку по alt_dir (nes→nes_roms, sms→sms_roms).
    int created = 0, existing = 0, fail = 0;
    for (int i = 0; i < (int)NUM_SYSTEMS; i++) {
        int r = ensure_dir(system_rom_dir(i));
        if (r == 1) created++;
        else if (r == 2) existing++;
        else fail++;
        if (systems[i].alt_dir) {
            r = ensure_dir(systems[i].alt_dir);
            if (r == 1) created++;
            else if (r == 2) existing++;
            else fail++;
        }
    }

    fb_clear();
    char buf[64];
    if (created > 0) {
        int len = 0;
        const char* p = "Created: ";
        while (*p) buf[len++] = *p++;
        int tmp = created, ii = 11; char s[12];
        s[11] = 0;
        do { s[--ii] = '0' + (tmp % 10); tmp /= 10; } while (tmp);
        memcpy(buf + len, s + ii, 11 - ii); len += 11 - ii;
        buf[len] = 0;
        fb_puts_s(60, 80, buf, 2, 0x0000FF00);
    }
    if (existing > 0) {
        int len = 0;
        const char* p = "Already exist: ";
        while (*p) buf[len++] = *p++;
        int tmp = existing, ii = 11; char s[12];
        s[11] = 0;
        do { s[--ii] = '0' + (tmp % 10); tmp /= 10; } while (tmp);
        memcpy(buf + len, s + ii, 11 - ii); len += 11 - ii;
        buf[len] = 0;
        fb_puts_s(60, 110, buf, 1, 0x00AAAAAA);
    }
    if (fail > 0)
        fb_puts_s(60, 140, "Some folders failed! Check UART", 1, 0x00FF4444);
    fb_puts_s(60, 200, "Press any key", 1, 0x00AAAAAA);
    fb_flush();
    input_wait();
}

// r798: экран Трансфер ВиФи (FTP). Стартует WiFi-слой, показывает
// СПИСОК найденных сетей (скан), выбор курсором, Enter = join
// (преднастроенные пароли в wifi_layer_connect), затем IP + статус FTP.
static void wifi_transfer_run(void) {
    extern int wifi_layer_start(void);
    extern int wifi_layer_started(void);
    extern int wifi_layer_rescan(void);
    extern int wifi_layer_connect(int index);
    extern int wifi_layer_poll(void);
    extern int ftp_server_active(void);
    extern int h3_wifi_scan_ap_count(void);
    extern int h3_wifi_scan_ap_get(int i, struct h3_wifi_ap* ap);

    // 1. Старт WiFi-слоя (если ещё не запущен).
    fb_clear();
    fb_puts_s(60, 40, "WiFi Transfer (FTP)", 2, 0x00FFAA00);
    fb_fill_rect(60, 70, 300, 2, 0x00FFFFFF);
    if (!wifi_layer_started()) {
        fb_puts_s(60, 120, "Starting WiFi...", 1, 0x00FFFFFF);
        fb_flush();
        if (wifi_layer_start() != 0) {
            fb_puts_s(60, 160, "WiFi init FAILED", 1, 0x00FF4444);
            fb_puts_s(60, 200, "UART log for details", 1, 0x00888888);
            fb_flush();
            input_wait();
            return;
        }
    } else {
        fb_puts_s(60, 120, "WiFi already running", 1, 0x00AAAAAA);
        fb_flush();
        udelay(300000);
    }

    // 2. Проверка: скан уже выполнен при старте слоя (4 сети). Если список
    //    пуст — рескан.
    if (h3_wifi_scan_ap_count() == 0)
        wifi_layer_rescan();

    // 3. Цикл: список сетей + курсор. Enter = join выбранной.
    int sel = 0;
    uint32_t t0 = h3_hs_timer_lo_us();
    uint8_t ip[4] = {0,0,0,0};
    int got_ip = 0;
    int joining = 0;

    for (;;) {
        wifi_layer_poll();   // DHCP-ретраи + приём FTP
        extern int net_dhcp_get_ip(uint8_t ip[4], uint8_t mask[4], uint8_t gw[4], int* have_ack);
        int ack = 0;
        uint8_t mk[4], gw[4];
        if (!got_ip && net_dhcp_get_ip(ip, mk, gw, &ack) && ack) { got_ip = 1; }

        // Перерисовка ~500 мс
        if (h3_hs_timer_lo_us() - t0 > 500000) {
            t0 = h3_hs_timer_lo_us();
            fb_clear();
            fb_puts_s(60, 40, "WiFi Transfer (FTP)", 2, 0x00FFAA00);
            fb_fill_rect(60, 70, 300, 2, 0x00FFFFFF);

            if (got_ip) {
                // --- Показать IP/статус FTP, как прежде ---
                char s[48];
                snprintf(s, sizeof(s), "IP %u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
                fb_puts_s(60, 120, s, 1, 0x0000FF44);
                fb_puts_s(60, 160, "FTP: ", 1, 0x00FFFFFF);
                fb_puts_s(110, 160, ftp_server_active() ? "ACTIVE :21  ftp://IP/roms" : "waiting",
                          1, ftp_server_active() ? 0x0000FF44 : 0x00AAAAAA);
                fb_puts_s(60, 200, "Open in Explorer: ftp://IP/roms", 1, 0x00AAAAAA);
                fb_puts_s(60, FOOTER_Y, "  ^v : select net    R : rescan    ESC : back", 1, 0x00888888);
            } else {
                // --- Список найденных сетей + курсор ---
                int n = h3_wifi_scan_ap_count();
                if (n > 8) n = 8;
                int y = 120;
                fb_puts_s(60, 95, joining ? "Connecting..." : "Select network (Enter):", 1,
                          joining ? 0x00FFAA00 : 0x00FFFFFF);
                if (n == 0) {
                    fb_puts_s(60, y, "  (no networks - press R)", 1, 0x00AAAAAA);
                }
                for (int i = 0; i < n; i++) {
                    struct h3_wifi_ap ap;
                    if (h3_wifi_scan_ap_get(i, &ap) != 0) break;
                    int is_sel = (i == sel);
                    if (is_sel)
                        fb_fill_rect(50, y - 3, PHYS_W - 100, 26, 0x00181818);
                    fb_puts_s(70, y, is_sel ? ">" : " ", 1, 0x00FFFF00);
                    // имя сети (обрезаем по ширине)
                    char nm[48];
                    int nl = ap.ssid_len;
                    if (nl > 40) nl = 40;
                    memcpy(nm, ap.ssid, nl); nm[nl] = 0;
                    fb_puts_s(85, y, nm, 1, is_sel ? 0x00FFFF00 : 0x00FFFFFF);
                    // метка пароля: A05s / MTS (преднастроены) или "open"/"sec"
                    char tag[16];
                    if (nl >= 4 && memcmp(ap.ssid, "A05s", 4) == 0)
                        snprintf(tag, sizeof(tag), " (key set)");
                    else if (nl >= 14 && memcmp(ap.ssid, "MTS_GPON_9290e0", 14) == 0)
                        snprintf(tag, sizeof(tag), " (key set)");
                    else if (ap.rsn_len > 0)
                        snprintf(tag, sizeof(tag), " (WPA2)");
                    else
                        tag[0] = 0;
                    fb_puts_s(48 + PHYS_W/2, y, tag, 1, 0x00AAAAAA);
                    y += 30;
                }
                fb_puts_s(60, FOOTER_Y, "  ^v : select    Enter : connect    R : rescan    ESC : back", 1, 0x00888888);
            }
            fb_flush();
        }

        int k = usb_input_poll();
        if (k == 82) { if (sel > 0) sel--; }            // Up
        else if (k == 81) {                              // Down
            int n = h3_wifi_scan_ap_count();
            if (sel < n - 1) sel++;
        } else if (k == 19) {                            // R — rescan
            wifi_layer_rescan();
            sel = 0;
        } else if (k == 40) {                            // Enter — join
            int n = h3_wifi_scan_ap_count();
            if (n > 0 && sel < n && !joining) {
                joining = 1;
                int rc = wifi_layer_connect(sel);
                if (rc != 0) {
                    uart_print("wifi: connect rc=");
                    uart_print_int(rc);
                    uart_print("\r\n");
                }
                joining = 0;
            }
        } else if (k == 41) break;                       // ESC
        udelay(10000);
    }
}

void settings_run(void) {
    int sel = 0;
    int scroll = 0;   // r702: вертикальный скролл

    for (;;) {
        settings_draw(sel, scroll);
        int k = input_wait();

        if (k == 41) return;                       // ESC -> выход
        else if (k == 82) {                        // Up
            sel--; if (sel < 0) sel = SET_COUNT - 1;
            if (sel < scroll) scroll = sel;        // скроллим вверх при выходе за окно
        }
        else if (k == 81) {                        // Down
            sel++; if (sel >= SET_COUNT) sel = 0;
            if (sel >= scroll + SET_VISIBLE) scroll = sel - SET_VISIBLE + 1;   // скроллим вниз
        }

        // Стрелки влево/вправо: меняют значение переключаемого пункта
        else if (k == 80 || k == 79) {   // LArr / RArr
            switch (set_order[sel]) {    // r1142: sel=позиция → номер пункта
            case SET_A2600_DIFF:
                a2600_diff_expert = !a2600_diff_expert;
                break;
            case SET_A2600_TV:
                a2600_tv_mode = (uint8_t)((a2600_tv_mode + 1u) % 3u);
                break;
            case SET_A5200_TV:
                a5200_tv_pal = !a5200_tv_pal;   // r1184: NTSC ↔ PAL
                break;
            case SET_A7800_TV:
                // r1184: NTSC → PAL → Auto (по заголовку картриджа).
                a7800_tv_mode = (uint8_t)((a7800_tv_mode + 1u) % 3u);
                break;
            case SET_AUDIO_VOLUME: {
                extern int i2s_volume_pct(void);
                extern void i2s_volume(int p);
                int v = i2s_volume_pct();
                if (k == 79) { v += 5; if (v > 100) v = 100; }   // RArr → +
                else        { v -= 5; if (v < 0)   v = 0;   }    // LArr → -
                i2s_volume(v);
                break;
            }
            default:
                break;
            }
        }
        else if (k == 40) {
            switch (set_order[sel]) {    // r1142: sel=позиция → номер пункта
            case SET_CREATE_FOLDERS:
                create_folders_flow();
                break;
            case SET_INPUT_TEST:
                input_test_run();
                break;
            case SET_A2600_DIFF:
                a2600_diff_expert = !a2600_diff_expert;
                break;
            case SET_A2600_TV:
                a2600_tv_mode = (uint8_t)((a2600_tv_mode + 1u) % 3u);
                break;
            case SET_A5200_TV:
                a5200_tv_pal = !a5200_tv_pal;                       // r1184
                break;
            case SET_A7800_TV:
                a7800_tv_mode = (uint8_t)((a7800_tv_mode + 1u) % 3u); // r1184
                break;
            case SET_VIDEO_VSYNC:
                // r1647: применяется на входе в следующий эмулятор
                // (emu_prepare → fb_flip_set); меню всегда рисует в FB_ADDR.
                g_video_vsync = !g_video_vsync;
                break;
            case SET_SEGA_PAD:
                sega_pad_test_run();
                break;
            case SET_KEYBOARD_REMAP:
                remap_menu();
                break;
            case SET_TOUCH_CAL:
                touch_cal_run();
                break;
            case SET_PART_INFO:
                goto partition_info;
            case SET_WIFI_TRANSFER:
                wifi_transfer_run();
                break;
            case SET_AUDIO_TONE:
                audio_tone_submenu();
                break;
            }
        }
        // клавиши 1..7 — быстрый доступ к пунктам (sel = ПОЗИЦИЯ в порядке отображения)
        else if (k == 30) { sel = set_pos_of(SET_CREATE_FOLDERS); }
        else if (k == 31) { sel = set_pos_of(SET_INPUT_TEST); }
        else if (k == 32) { sel = set_pos_of(SET_A2600_DIFF); }
        else if (k == 33) { sel = set_pos_of(SET_SEGA_PAD); }
        else if (k == 34) { sel = set_pos_of(SET_KEYBOARD_REMAP); }
        else if (k == 35) { sel = set_pos_of(SET_TOUCH_CAL); }
        else if (k == 36) { sel = set_pos_of(SET_PART_INFO); }
    }

partition_info:
    // r1144: справочный экран о структуре папок на носителе — ЧИТАБЕЛЬНО,
    // не сплошным текстом, с прокруткой постранично. Верх — краткие шаги,
    // затем список /roms/<система>/ по группам (фактические папки systems[]).
    // Для систем с alt_dir (nes/sms/atari800) — метка "(alt)". Стрелки ^v —
    // листать, ESC — назад. Пустые группы не печатаются.
    {
        // Предварительно: соберём ВСЕ строки дерева (заголовки групп + папки),
        // чтобы знать, сколько их, и отрисовать постранично.
        #define PART_MAXLINES 60
        static char ptxt[PART_MAXLINES][44];
        static char pkind[PART_MAXLINES];   // 0=папка, 1=заголовок группы
        int plines = 0;
        for (int g = 0; g < GROUP_COUNT && plines < PART_MAXLINES; g++) {
            int has = 0;
            for (int i = 0; i < (int)NUM_SYSTEMS; i++)
                if (systems[i].group == g) { has = 1; break; }
            if (!has) continue;
            // заголовок группы
            int rl = 0; const char* gn = group_names[g];
            while (*gn && rl < 43) ptxt[plines][rl++] = *gn++;
            ptxt[plines][rl] = 0;
            pkind[plines++] = 1;
            // папки группы
            for (int i = 0; i < (int)NUM_SYSTEMS && plines < PART_MAXLINES; i++) {
                if (systems[i].group != g) continue;
                const char* d = system_rom_dir(i);
                const char* base = systems[i].dir ? systems[i].dir : systems[i].id;
                rl = 0;
                ptxt[plines][rl++]='/'; ptxt[plines][rl++]='r'; ptxt[plines][rl++]='o';
                ptxt[plines][rl++]='m'; ptxt[plines][rl++]='s'; ptxt[plines][rl++]='/';
                while (*d && rl < 38) ptxt[plines][rl++] = *d++;
                if (systems[i].alt_dir && strcmp(systems[i].alt_dir, base) != 0) {
                    ptxt[plines][rl++]=' '; ptxt[plines][rl++]='(';
                    ptxt[plines][rl++]='a'; ptxt[plines][rl++]='l';
                    ptxt[plines][rl++]='t'; ptxt[plines][rl++]=')';
                }
                ptxt[plines][rl]=0;
                pkind[plines++] = 0;
            }
        }
        // Видимая область: строки [vtop, vtop+PART_VIS).
        #define PART_VIS 22
        int vtop = 0;
        for (;;) {
            fb_clear();
            fb_puts_s(60, 40, "ROM partition info", 2, 0x00FFAA00);
            fb_fill_rect(60, 70, 200, 2, 0x00FFFFFF);
            int y = 96;
            fb_puts_s(60, y,   "FAT32 + '/roms' in root", 1, 0x00FFFFFF); y += 18;
            fb_puts_s(60, y,   "Put ROMs in /roms/<sys>/", 1, 0x00FFFFFF); y += 18;
            fb_puts_s(60, y,   "Settings -> Create folders", 1, 0x00FFFF00); y += 26;
            int last = vtop + PART_VIS;
            if (last > plines) last = plines;
            for (int li = vtop; li < last; li++) {
                uint32_t clr = pkind[li] ? 0x00FFAA00 : 0x00AAAAAA;
                int ind = pkind[li] ? 0 : 16;
                fb_puts_s(60 + ind, y, ptxt[li], 1, clr);
                y += 16;
            }
            if (vtop > 0)      fb_puts(58, 85, "^", 0x00888888);
            if (last < plines) fb_puts(58, 545, "v", 0x00888888);
            fb_puts(60, FOOTER_Y, "  ^v: page    ESC: back", 0x00888888);
            fb_flush();
            int k = input_wait();
            if (k == 41 || k == 27) break;
            // r1146: ПРОКРУТКА СТРАНИЦАМИ (не строками) — каждая стрелка листает
            // на целое видимое окно PART_VIS. Без этого большой список
            // «подпрыгивал» по одной строке, а не листался страницами.
            if (k == 82 && vtop > 0) {          // Up / PageUp
                vtop -= PART_VIS;
                if (vtop < 0) vtop = 0;
            }
            if (k == 81 && last < plines) {     // Down / PageDown
                vtop += PART_VIS;
                if (vtop + PART_VIS > plines) {
                    // последняя позиция — так, чтобы низ списка был виден
                    vtop = plines > PART_VIS ? plines - PART_VIS : 0;
                }
            }
        }
    }
}

// r135: обработчик меню настроек на TFT. core0 держит SET_CMD=1; CPU1 в
// tft_settings_mode рисует кнопки-строки и шлёт тапы в SET_EV. Здесь читаем
// события и выполняем действия пунктов (порядок = SET_*).
extern void remap_menu(void);

// r136: создание папок без HDMI-экранов (только для TFT). Возвращает
// упакованный счётчик: (created) | (existing<<8) | (failed<<16)
static uint32_t create_folders_silent(void) {
    int created = 0, existing = 0, fail = 0;
    for (int i = 0; i < (int)NUM_SYSTEMS; i++) {
        int r = ensure_dir(system_rom_dir(i));
        if (r == 1) created++;
        else if (r == 2) existing++;
        else fail++;
        if (systems[i].alt_dir) {
            r = ensure_dir(systems[i].alt_dir);
            if (r == 1) created++;
            else if (r == 2) existing++;
            else fail++;
        }
    }
    return (uint32_t)created | ((uint32_t)existing << 8) | ((uint32_t)fail << 16);
}

// r1869: потолок ожидания CPU1 в меню настроек TFT. Если ядро не стартовало
// или умерло, SET_CMD/событие не придут — core0 не должен висеть вечно.
#define TFT_SET_TIMEOUT_US 30000000u

// r141: ждём, пока CPU1 пришлёт событие из тача (SET_EV), либо SET_CMD снимется.
// «Нет события» = -1 (0 — валидный пункт Create folders!). Параллельно
// опрашиваем клавиатуру: ESC = Back(8), Enter = Continue/CREATE(1).
static int tft_set_wait_ev(void) {
    uint32_t t0 = h3_hs_timer_lo_us();
    for (;;) {
        if (SET_CMD != 1) return -1;
        int ev = (int)SET_EV;
        if (ev >= 0 && ev <= 8) { SET_EV = (uint32_t)0xFFFFFFFFu; return ev; }
        int k = usb_input_poll();
        if (k == 41) { SET_EV = (uint32_t)0xFFFFFFFFu; return 8; }   // ESC = Back
        if (k == 40) { SET_EV = (uint32_t)0xFFFFFFFFu; return 1; }   // Enter = Continue/CREATE
        if ((h3_hs_timer_lo_us() - t0) >= TFT_SET_TIMEOUT_US) {
            SET_EV = (uint32_t)0xFFFFFFFFu;
            SET_CMD = 0;
            printf("TFT: settings event timeout\n");
            return -1;
        }
        for (int j = 0; j < 300; j++) udelay(100);
    }
}

void touch_settings_run(void) {
    SET_EV = (uint32_t)0xFFFFFFFFu;   // r141: нет события (0 = пункт!)
    SET_EPOCH++;                      // перерисовать меню при входе
    SET_CMD = 1;
    uint32_t t0 = h3_hs_timer_lo_us();
    while (SET_CMD == 1) {
        // r0.417 (M3 аудита): основной цикл ждал только тач-события, ESC
        // опрашивался лишь внутри tft_set_wait_ev — при молчащем таче /
        // зависшем CPU1 core0 застревал навсегда (выхода не было). Теперь
        // ESC с HDMI-клавиатуры тоже выходит (Back), как в tft_set_wait_ev.
        // r1869: плюс общий потолок бездействия — CPU1 мог не стартовать.
        int k = usb_input_poll();
        if (k == 41) { SET_EV = (uint32_t)0xFFFFFFFFu; SET_CMD = 0; break; }   // ESC = Back
        int ev = (int)SET_EV;
        if (ev < 0 || ev > 8) {
            if ((h3_hs_timer_lo_us() - t0) >= TFT_SET_TIMEOUT_US) {
                SET_EV = (uint32_t)0xFFFFFFFFu;
                SET_CMD = 0;
                printf("TFT: settings timeout\n");
                break;
            }
            for (int j = 0; j < 300; j++) udelay(100);
            continue;
        }
        SET_EV = (uint32_t)0xFFFFFFFFu;   // взял событие
        t0 = h3_hs_timer_lo_us();         // событие — отсчёт бездействия заново
        if (ev == 8) { SET_CMD = 0; break; }   // Back
        switch (ev) {
            case 0: {
                // Create folders — ДВОЙНОЕ подтверждение на TFT (как HDMI):
                // 1) предупреждение (mode 2, Continue/Back)
                // 2) «Are you SURE?» (mode 4, CREATE/Back)
                SET_MODE = 2; SET_EPOCH++;
                int a = tft_set_wait_ev();       // ждём Continue(1) или Back(8)
                if (a == 1) {
                    SET_MODE = 4; SET_EPOCH++;   // Are you SURE?
                    int s = tft_set_wait_ev();   // ждём CREATE(1) или Back(8)
                    if (s == 1) {
                        SET_INFO = (int32_t)create_folders_silent();
                        SET_MODE = 3; SET_EPOCH++;   // результат
                    } else {
                        SET_MODE = 0; SET_EPOCH++;
                        break;
                    }
                } else {
                    SET_MODE = 0; SET_EPOCH++;
                    break;
                }
                tft_set_wait_ev();               // ждём Back(8) с результата
                SET_MODE = 0; SET_EPOCH++;
                break;
            }
            case 1: input_test_run(); break;   // HDMI-тесты — следующая итерация
            case 2:
                a2600_diff_expert = !a2600_diff_expert;
                *(volatile uint32_t*)0x70u = a2600_diff_expert;
                break;
            case 3: sega_pad_test_run(); break; // HDMI-тесты — следующая итерация
            case 4: remap_menu(); break;        // HDMI-ремап — следующая итерация
            case 5: {
                // калибровка: выйти из меню, запустить CAL_CMD, вернуться
                SET_CMD = 0;
                CAL_CMD = 1;
                // r735 (P1-1): таймаут ~30 с — как в HDMI-пути touch_cal_run(), иначе
                // при не стартовавшем/зависшем CPU1 core0 висел навсегда.
                int tmo = 0;
                while (CAL_CMD == 1) {
                    for (int j = 0; j < 1000; j++) udelay(100);
                    if (++tmo > 300) { CAL_CMD = 0; break; }
                }
                SET_EPOCH++;
                SET_CMD = 1;
                break;
            }
            case 6: {
                // Partition info — подрежим на TFT
                SET_MODE = 1; SET_EPOCH++;
                tft_set_wait_ev();              // ждём Back(8)
                SET_MODE = 0; SET_EPOCH++;
                break;
            }
        }
        SET_EPOCH++;         // вернулись из действия — перерисовать на TFT
        t0 = h3_hs_timer_lo_us();
    }
}