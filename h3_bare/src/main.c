#include <stdint.h>
#include <string.h>
#include "h3.h"
#include "uart.h"
#include "display_timing.h"
#include "sd.h"
#include "fat.h"
#include "usb_kbd.h"
#include "fb_text.h"
#include "systems.h"
#include "menu.h"
#include "rom_browser.h"
#include "settings.h"
#include "emu.h"
#include "h3_hs_timer.h"
#include "led.h"
#include "sega_pad.h"
#include "remap.h"
#include "tft_drv.h"
#include "i2s.h"
#include "gic.h"

extern int printf(const char* fmt, ...);

int h3_de2_init(struct display_timing *timing, uint32_t fbbase);
void h3_hs_timer_init(void);
void udelay(uint32_t d);

#define FB_ADDR 0x5F900000

// ---- MSX: экран выбора «BASIC / Load cartridge» ----
// Возвращает 0 = ESC/назад, 1 = Start BASIC, 2 = Load cartridge.
static int msx_launch_dialog(int has_dir) {
    int sel = 0;   // 0 = BASIC, 1 = Load cartridge
    int dirty = 1;
    int nopts = has_dir ? 2 : 1;   // вне цикла — используется и в рендере, и в вводе
    for (;;) {
        // Рендер ТОЛЬКО при изменении — иначе экран мерцает (перерисовка
        // со звёздами затирает/мельтешит подложку).
        if (dirty) {
            fb_clear();
            fb_draw_stars();
            fb_puts_s(60, 80, "MSX / Yamaha YIS-503III", 2, 0x00FFAA00);
            fb_fill_rect(60, 120, 300, 2, 0x00FFFFFF);

            const char* opts[2];
            opts[0] = "1. Start BASIC";
            opts[1] = has_dir ? "2. Load cartridge from SD" : "2. (no /roms/msx folder)";

            int y = 180;
            for (int i = 0; i < nopts; i++) {
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 4, 450, 26, 0x00222222);
                fb_puts_s(70, y, opts[i], 1, clr);
                y += 36;
            }

            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush();
            dirty = 0;
        }

        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (nopts > 1 && sel != 0) { sel = 0; dirty = 1; } }        // Up → BASIC
        else if (k == 81) { if (nopts > 1 && sel != 1) { sel = 1; dirty = 1; } }   // Down → cartridge
        else if (k == 40) {
            if (sel == 0) return 1;
            if (has_dir) return 2;
            return 1;   // если папки нет — Enter = BASIC
        }
        else if (k == 41 || k == 27) return 0;
        // анти-автоповтор: если курсор не менялся, даём паузу
        udelay(50000);
    }
}

// ---- ZX Spectrum (Fuse): выбор модели, затем ROM / BASIC ----
static const char* const zx_models[] = {
    "Spectrum 48K", "Spectrum 128K", "Spectrum +2", "Spectrum +2A",
    "Spectrum +3", "Spectrum +3e", "Spectrum 48K (NTSC)", "Spectrum SE",
    "Timex TC2048", "Timex TC2068", "Timex TS2068", "Spectrum 16K",
};
#define ZX_MODEL_COUNT ((int)(sizeof(zx_models) / sizeof(zx_models[0])))

extern void fuse_set_model(const char* m);
extern void emu_run_fuse(const uint8_t* rom, uint32_t size, const char* rom_name);
extern void bk_set_model(const char* m);
extern void emu_run_bk(const uint8_t* rom, uint32_t size, const char* rom_name);
extern void ep_set_model(int model64);
extern void emu_run_ep(const uint8_t* rom, uint32_t size, const char* rom_name);

static int zx_model_dialog(void) {
    int sel = 0, scroll = 0, dirty = 1;
    const int per = 13;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 60, "ZX Spectrum", 2, 0x00FFAA00);
            fb_fill_rect(60, 100, 340, 2, 0x00FFFFFF);
            for (int i = 0; i < per && scroll + i < ZX_MODEL_COUNT; i++) {
                int idx = scroll + i, y = 120 + i * 24;
                uint32_t clr = (idx == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (idx == sel) fb_fill_rect(50, y - 2, 500, 22, 0x00222222);
                fb_puts(70, y, zx_models[idx], clr);
            }
            fb_puts(60, 520, "  ^v: model   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; if (sel < scroll) scroll = sel; dirty = 1; }
        else if (k == 81) { if (sel < ZX_MODEL_COUNT - 1) sel++; if (sel >= scroll + per) scroll = sel - per + 1; dirty = 1; }
        else if (k == 40) return sel;
        else if (k == 41 || k == 27) return -1;
        udelay(50000);
    }
}

// 2 = BASIC, 1 = ROM (браузер /roms/zxspectrum), 0 = назад
// ---- Game & Watch / Электроника: выбор каталога (IM-XX / G&W) ----
// r1544: один пункт меню «Game & Watch» раскрывается в выбор из двух папок:
//   IM-XX -> /roms/gw/RUS (Электроника, 17 тайтлов)
//   G&W   -> /roms/gw/ENG (оригинальные Game & Watch, 59 тайтлов)
// Возврат: 1 = RUS, 2 = ENG, 0 = ESC/назад.
static int gw_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Game & Watch: region", 2, 0x00FFAA00);
            const char* opts[2] = { "1. IM-XX (Elektronika / RUS)", "2. G&W (ENG)" };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 700, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 1 : 2;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

static int zx_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "ZX Spectrum: load", 2, 0x00FFAA00);
            const char* opts[2] = { "1. BASIC", "2. ROM (snapshot .z80/.sna)" };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 600, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 2 : 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// ---- BK-0010/0011M: выбор модели (опция bk_model ядра), затем ROM/BASIC ----
static const char* const bk_models[] = {
    "BK-0010", "BK-0010.01", "BK-0010.01 + FDD",
    "BK-0011M + FDD", "Terak 8510/a", "Slow BK-0011M",
};
#define BK_MODEL_COUNT ((int)(sizeof(bk_models) / sizeof(bk_models[0])))

static int bk_model_dialog(void) {
    int sel = 0, scroll = 0, dirty = 1;
    const int per = 13;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 60, "BK-0010/0011M", 2, 0x00FFAA00);
            fb_fill_rect(60, 100, 340, 2, 0x00FFFFFF);
            for (int i = 0; i < per && scroll + i < BK_MODEL_COUNT; i++) {
                int idx = scroll + i, y = 120 + i * 24;
                uint32_t clr = (idx == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (idx == sel) fb_fill_rect(50, y - 2, 500, 22, 0x00222222);
                fb_puts(70, y, bk_models[idx], clr);
            }
            fb_puts(60, 520, "  ^v: model   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; if (sel < scroll) scroll = sel; dirty = 1; }
        else if (k == 81) { if (sel < BK_MODEL_COUNT - 1) sel++; if (sel >= scroll + per) scroll = sel - per + 1; dirty = 1; }
        else if (k == 40) return sel;
        else if (k == 41 || k == 27) return -1;
        udelay(50000);
    }
}

// r735: выбор модели MSX (порт fMSX целиком, не только Yamaha).
//   0=MSX1, 1=MSX2, 2=MSX2+, 3=Yamaha 503III. Возвращает индекс или -1 (ESC).
extern const char* msx_model_name(int);
static const char* msx_model_short(int m) {
    switch (m) {
    case 0: return "MSX1"; case 1: return "MSX2";
    case 2: return "MSX2+"; case 3: return "Yamaha 503III";
    default: return "MSX2";
    }
}
static int msx_model_dialog(void) {
    int sel = 0, dirty = 1;
    const int count = 4;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 60, "MSX model", 2, 0x00FFAA00);
            fb_fill_rect(60, 100, 340, 2, 0x00FFFFFF);
            for (int i = 0; i < count; i++) {
                int y = 140 + i * 32;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 3, 500, 26, 0x00222222);
                fb_puts_s(70, y, msx_model_short(i), 1, clr);
            }
            fb_puts(60, 520, "  ^v: model   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < count - 1) sel++; dirty = 1; }
        else if (k == 40) return sel;
        else if (k == 41 || k == 27) return -1;
        udelay(50000);
    }
}

// 2 = BASIC, 1 = ROM (браузер /roms/bk0010), 0 = назад
static int bk_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "BK: load", 2, 0x00FFAA00);
            const char* opts[2] = { "1. BASIC", "2. ROM (.bin / .img)" };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 600, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 2 : 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// ---- Enterprise 64/128: выбор модели (0=64, 1=128), 0=64 по умолчанию ----
static int ep_model_dialog(void) {
    int sel = 0, dirty = 1;
    const char* models[2] = { "Enterprise 64", "Enterprise 128" };
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 60, "Enterprise", 2, 0x00FFAA00);
            fb_fill_rect(60, 100, 340, 2, 0x00FFFFFF);
            for (int i = 0; i < 2; i++) {
                int y = 140 + i * 32;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 3, 500, 26, 0x00222222);
                fb_puts(70, y, models[i], clr);
            }
            fb_puts(60, 520, "  ^v: model   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return sel;
        else if (k == 41 || k == 27) return -1;
        udelay(50000);
    }
}

// r1354: 2 = BASIC (вшитый EXOS/BASIC), 1 = файл с SD (браузер /roms/enterprise),
// 0 = назад. Раньше Enterprise показывал диалог BK («BK: load», .bin/.img) —
// у EP свои форматы.
static int ep_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Enterprise: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. BASIC (built-in EXOS)",
                "2. Program from SD (.com/.bas, folder = game)"
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 900, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 2 : 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// r966: 2 = BASIC (вшитый BIOS), 1 = ROM/диск (браузер /roms/cpc), 0 = назад.
// Раскладка возврата та же, что у BK/ZX: 2 -> BASIC, 1 -> браузер.
// r1548 (Atari ST): 2 = вшитый TOS (EmuTOS в прошивке), 1 = свой TOS/диск
// (браузер /roms/atarist), 0 = назад. Раскладка та же, что у CPC/EP.
static int ast_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Atari ST: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. TOS (built-in EmuTOS)",
                "2. TOS + disk from SD (.st/.msa/.stx/.dim)"
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 700, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 2 : 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

static int cpc_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Amstrad CPC: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. BASIC (built-in BIOS)",
                "2. ROM / disk (.sna/.dsk/.tap/.cpr)"
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 700, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 2 : 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// r974/r1284: выбор источника Commodore 64 (как A8/ZX/BK). Frodo — строго PAL
// (VIC-II 312 строк/50 Гц зашиты в VIC.h), поэтому выбора модели нет.
// 2 = BASIC (вшитый KERNAL+Basic), 1 = ROM/диск (браузер /roms/c64), 0 = назад.
static int c64_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Commodore 64: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. BASIC (built-in BIOS)",
                "2. ROM / disk (.d64/.t64/.tap/.prg)"
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 760, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 2 : 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// r1232: Amiga — 1 = вшитый диск Workbench 1.3 (DF0), 2 = ADF с SD, 0 = назад.
static int amiga_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Commodore Amiga: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. Workbench 1.3 (built-in disk, KS 1.3)",
                "2. Disk image (.adf) from SD"
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 760, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return (sel == 0) ? 1 : 2;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// r1378: диалог Apple II+ живёт в apple2_dialog.c и линкуется последним,
// чтобы не сдвигать literal pools и адреса .text (r1376/r1377 ломали USB).
extern int apple2_source_dialog(int *model);

// r787: выбор машины Atari 8-bit (как MSX/ZX/BK). Индексы совпадают с
// a8_machine_variants в a8_host.c. Возвращает индекс или -1 (ESC).
extern int a8_machine_count(void);
extern const char* a8_machine_label(int idx);
extern void a8_set_machine(int idx);
static int a8_machine_dialog(void) {
    int sel = 1;   // дефолт — 800XL (как ядро)
    int dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 60, "Atari 8-bit: machine", 2, 0x00FFAA00);
            fb_fill_rect(60, 100, 340, 2, 0x00FFFFFF);
            int n = a8_machine_count();
            int y = 130;
            for (int i = 0; i < n; i++) {
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 3, 520, 24, 0x00222222);
                fb_puts_s(70, y, a8_machine_label(i), 1, clr);
                y += 30;
            }
            fb_puts(60, 520, "  ^v: machine   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < a8_machine_count() - 1) sel++; dirty = 1; }
        else if (k == 40) return sel;
        else if (k == 41 || k == 27) return -1;
        udelay(50000);
    }
}

// 1 = BASIC (вшитый), 2 = ROM (браузер /roms/atari800/), 0 = назад
static int a8_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Atari 8-bit: load", 2, 0x00FFAA00);
            const char* opts[2] = { "1. BASIC (built-in)", "2. ROM (.xex/.car/.atr)" };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 600, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return sel + 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// 1 = программы с SD (/roms/ms1504/), 2 = встроенное ПО (BIOS вшит), 0 = назад
static int ms1504_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "MS 1504: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. Load programs (SD)",
                "2. Built-in BIOS (PK300)",
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 600, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return sel + 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// r1185: Радио-86РК — монитор вшит, программы грузятся с SD.
static int rk86_source_dialog(void) {
    int sel = 0, dirty = 1;
    for (;;) {
        if (dirty) {
            fb_clear(); fb_draw_stars();
            fb_puts_s(60, 90, "Radio-86RK: load", 2, 0x00FFAA00);
            const char* opts[2] = {
                "1. Load programs (SD)",
                "2. Built-in monitor",
            };
            for (int i = 0; i < 2; i++) {
                int y = 160 + i * 40;
                uint32_t clr = (i == sel) ? 0x00FFFF00 : 0x00AAAAAA;
                if (i == sel) fb_fill_rect(50, y - 6, 600, 30, 0x00222222);
                fb_puts(70, y, opts[i], clr);
            }
            fb_puts(60, 520, "  ^v: select   Enter: OK   ESC: back", 0x00888888);
            fb_flush(); dirty = 0;
        }
        int k = usb_input_poll();
        if (!k) { udelay(16000); continue; }
        if (k == 82) { if (sel > 0) sel--; dirty = 1; }
        else if (k == 81) { if (sel < 1) sel++; dirty = 1; }
        else if (k == 40) return sel + 1;
        else if (k == 41 || k == 27) return 0;
        udelay(50000);
    }
}

// Единая строка версии прошивки: показывается в About (HDMI) и на TFT в углу.
// Обновлять при каждой сборке (совпадает с баннером build:).
 const char g_fw_version[] = "r1838";

// r1683: CPU1 поднят — хост аркад отдаёт ему конверсию кадра (видеоконвейер),
// иначе кадр конвертируется на core0 синхронно.
int g_cpu1_started = 0;

// r1203-ДИАГ: состояние LPAE-карты. r1359: компилируется только при
// BOOT_VERBOSE=1 (в релизе дамп не нужен и засоряет boot-лог).
#if BOOT_VERBOSE
void mmu_l1_dump(const char* tag)
{
    uint32_t l0, l1 = 0, mair0, mair1;
    uint64_t e0, e1, e2, e3, b_c = 0, b_s = 0;
    __asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(l0));
    l0 &= ~0x3FFFu;
    __asm volatile("mrc p15, 0, %0, c10, c2, 0" : "=r"(mair0));
    __asm volatile("mrc p15, 0, %0, c10, c2, 1" : "=r"(mair1));
    e0 = *(volatile uint64_t*)(l0 + 0);
    e1 = *(volatile uint64_t*)(l0 + 8);
    e2 = *(volatile uint64_t*)(l0 + 16);
    e3 = *(volatile uint64_t*)(l0 + 24);
    if ((e1 & 3u) == 3u) {
        l1 = (uint32_t)(e1 & 0xFFFFF000u);
        if (l1 >= 0x40000000u && l1 < 0x60000000u) {
            b_c = *(volatile uint64_t*)(l1 + (((0x4A400000u >> 21) & 0x1FFu) * 8u));
            b_s = *(volatile uint64_t*)(l1 + (((0x4BF00000u >> 21) & 0x1FFu) * 8u));
        }
    }
    printf("LPAE[%s]: ttbr0=%08X mair0=%08X mair1=%08X l0=%08X:%08X %08X:%08X %08X:%08X %08X:%08X\n",
           tag, (unsigned)l0, (unsigned)mair0, (unsigned)mair1,
           (unsigned)(e0 >> 32), (unsigned)e0, (unsigned)(e1 >> 32), (unsigned)e1,
           (unsigned)(e2 >> 32), (unsigned)e2, (unsigned)(e3 >> 32), (unsigned)e3);
    printf("LPAE[%s]: l1=%08X coherent=%08X:%08X sbrk=%08X:%08X\n",
           tag, (unsigned)l1,
           (unsigned)(b_c >> 32), (unsigned)b_c,
           (unsigned)(b_s >> 32), (unsigned)b_s);
    // r1207: какие MAIR-индексы реально используют записи U-Boot — чтобы
    // выбрать СВОБОДНЫЙ для пометки .coherent как Normal Non-cacheable.
    // 0x01C00000 — периферия (USB/UART/I2C), 0x40000000 — .text,
    // 0x4A400000 — .coherent, 0x4BF00000 — sbrk, 0x5F800000 — EMU_FB.
    {
        uint32_t l0b;
        uint64_t e, x;
        const uint32_t adr[5] = { 0x01C00000u, 0x40000000u, 0x4A400000u,
                                  0x4BF00000u, 0x5F800000u };
        __asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(l0b));
        l0b &= ~0x3FFFu;
        printf("LPAE[%s]: attr", tag);
        for (int i = 0; i < 5; i++) {
            unsigned ai = 0xFEu;
            e = *(volatile uint64_t*)(l0b + (((adr[i] >> 30) & 3u) * 8u));
            if ((e & 3u) == 3u) {
                uint32_t l1x = (uint32_t)(e & 0xFFFFF000u);
                if (l1x >= 0x40000000u && l1x < 0x60000000u) {
                    x = *(volatile uint64_t*)(l1x + (((adr[i] >> 21) & 0x1FFu) * 8u));
                    if ((x & 3u) == 1u) ai = (unsigned)((x >> 2) & 7u);
                }
            }
            printf(" %08X=%u", (unsigned)adr[i], ai);
        }
        printf("\n");
    }
}
#endif /* BOOT_VERBOSE */

void main(void) {
    int sd_ok = 0;

    uart_init();
    uart_rx_flush();
    uart_puts("\nMultiTool Retro\n");
    uart_puts("build: ");
    uart_puts(g_fw_version);
    uart_puts("\n");

#if BOOT_VERBOSE
    // r1207: снимок LPAE-карты до инициализации USB.
    mmu_l1_dump("early");
#endif

    led_init();
    led_set(0);

    h3_hs_timer_init();

    struct display_timing timing;
    memset(&timing, 0, sizeof(timing));
    timing.hdmi_monitor = 0;
    timing.pixelclock.typ = 51200000;
    timing.hactive.typ = 1024; timing.hfront_porch.typ = 40;
    timing.hback_porch.typ = 248; timing.hsync_len.typ = 32;
    timing.vactive.typ = 600; timing.vfront_porch.typ = 1;
    timing.vback_porch.typ = 31; timing.vsync_len.typ = 3;
    timing.flags = (DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_HIGH);

    if (h3_de2_init(&timing, FB_ADDR) != 0) {
        uart_puts("HDMI FAILED\n");
        while (1) udelay(1000000);
    }
    uart_puts("HDMI: ok\n");

    fb_clear();
    fb_flush();

    usb_kbd_init();

    // r788: USB-флешка как источник ROM (для отладки без SD). EHCI-путь
    // для HS-флешки; FS/LS — задел через OHCI-bulk. Если флешка найдена —
    // источником FAT становится она, SD при отладке не нужна.
    extern int usb_hc_init(void);
    extern int usb_msd_active(void);
    extern int usb_msd_block_read(uint32_t lba, void* buf);
    extern int usb_msd_block_write(uint32_t lba, const void* buf);
    extern void fat_set_block_source(fat_blk_read_t rd, fat_blk_write_t wr);
    int usb_flash_ok = (usb_hc_init() == 0) && usb_msd_active();
    if (usb_flash_ok) {
        fat_set_block_source(usb_msd_block_read, usb_msd_block_write);
        uart_puts("ROM source: USB flash\n");
    } else {
        // r843-FIX: явно ставим SD-источник ДО fat_init() — без вызова
        // g_blk_rd остался бы нулевым и первый blk_read() в fat_init()
        // ушёл бы по нулевому указателю (prefetch abort на 0x0).
        fat_set_block_source(sd_read_sector, sd_write_sector);
        uart_puts("ROM source: SD (no USB flash)\n");
    }

    if (usb_flash_ok) {
        // FAT через blk_read → USB-флешка; SD не трогаем.
        sd_ok = (fat_init() == 0);
    } else {
        sd_ok = (sd_init() == 0) && (fat_init() == 0);
        if (!sd_ok) uart_puts("SD/FAT not available\n");
    }
    if (sd_ok) {
        uart_puts("ROMs:\n");
        fat_entry_t* dirs = fat_scratch();
        int n = fat_list("/roms", dirs, FAT_MAX_ENTRIES);
        for (int i = 0; i < n; i++)
            if (dirs[i].size == 0) {
                uart_puts("  ");
                uart_puts(dirs[i].name);
                uart_puts("\n");
            }
    }

    // Пользовательский ремап клавиатуры (из /retro.cfg) — после fat_init
    if (sd_ok) { remap_load(); uart_puts("remap: loaded\n"); }

    // r704 (R1 аудита): .coherent помечаем uncached ДО i2s_init(). i2s_init
    // пишет в coherent-shadow (pa_dat_request → g_pa_shadow) и применяет его;
    // если это происходит ПОКА секция кэшируемая (U-Boot flat 1MB write-back),
    // dirty-строка shadow может не дойти до DRAM, и CPU2 (читает DRAM напрямую)
    // при подъёме не увидит PA10=1 (SD-усилитель молчит до первого обращения).
    // mmu_mark_uncached инвалидирует TLB, но НЕ чистит D-cache — поэтому
    // переключение атрибута обязано произойти ДО первой записи в .coherent.
    // (Историю r124/r0.198 см. ниже у старта CPU1 — там оставлен только
    // запуск ядер; сам вызов перенесён сюда.)
    extern void mmu_mark_uncached(uint32_t addr);
    extern unsigned char libh3_coherent_region[];
    // r1203: дорисовки карты DRAM здесь БОЛЬШЕ НЕТ. Причина прошлых Data Abort
    // (0x4A800000/0x4C000000/0x467AB5F0, F2=0x06 = Translation fault level 2
    // в LPAE) — не «дыры» в карте, а затёртые стеком L1-таблицы U-Boot'а
    // (0x5FFF1000/0x5FFF2000 лежат под стеком 0x60000000). Теперь startup.S
    // копирует L0+L1 в 0x4A40C000.. и карта целая на всём диапазоне DRAM.
    // Оставляем только пометку .coherent как non-cacheable (DMA OHCI + CPU2).
    mmu_mark_uncached((uint32_t)libh3_coherent_region);

    // r735 (FIX «act0/0 beat+0»): mmu_mark_uncached инвалидирует TLB, но НЕ
    // чистит D-cache. Если какая-то строка .coherent ПОПАЛА в D-cache ДО
    // переключения атрибута (например g_audio_state/g_audio_beat читались
    // при раннем старте/stb), core0 продолжит читать stale-значение из кэша,
    // хотя память стала uncached — получаем «state=0, beat+0» при живом CPU2.
    // Clean+invalidate всего окна выкидывает pre-закэшированные строки, чтобы
    // следующие доступы шли напрямую в DRAM (где CPU2 реально пишет).
    {
        extern unsigned char _coherent_start[];
        extern unsigned char _coherent_end[];
        uint32_t a = (uint32_t)_coherent_start & ~0x1Fu;
        uint32_t e = (uint32_t)_coherent_end;
        for (; a < e; a += 32)
            __asm volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(a)); // DCCIMVAC
        __asm volatile("dsb" ::: "memory");
    }

#if BOOT_VERBOSE
    // r1199: снимок L1 после настройки MMU.
    mmu_l1_dump("boot");
#endif

    // Звук (этап 1, r8xx): ядра стартуем РАНО (после mmu_mark_uncached
    // .coherent) — CPU2 (аудио-ядро) поднимается ДО i2s_init(), чтобы к
    // моменту готовности I2S0 долив ring→TX FIFO уже крутился. Пока
    // g_i2s_ready==0 i2s_poll_fill() возвращает 0 (NOP-backoff) — безопасно.
    // Затем i2s_init(): PLL 24.576М, делители, FIFO, PA10-SD. Без DMA/GIC.
    extern int h3_cpu_start(int cpu, void (*entry)(void));
    extern void cpu2_entry(void);
    if (h3_cpu_start(2, cpu2_entry) == 1)
        uart_puts("smp: CPU2 started (audio core)\n");
    else
        uart_puts("smp: CPU2 FAILED to start\n");

    extern int i2s_init(void);
    i2s_init();

    // Тест-тон сразу после init: CPU2 уже доливает ring, тон (200 мс 1 кГц)
    // будет реально выведен — проверка тракта I2S0 на стенде.
    extern void i2s_test_tone(void);
    i2s_test_tone();

    // I2C (TWI0 PA11/PA12): Sega-геймпад@0x20 (если подключён).
    // r0.411: печать инициализации возвращена в boot-лог (было тихо с r0.397):
    //  - sega_pad_init() печатает «sega_pad: init OK/FAIL» (см. sega_pad.c);
    //  - btn_pad_dbg_init() печатает «PAD: i2c scan …» / выбор 0x20/0x27.
    sega_pad_init();
    { extern int btn_pad_dbg_init(void); btn_pad_dbg_init(); }

    // Вторичное ядро CPU1: SPI-дисплей на своём ядре — core0 не нагружается.
    // r124: когерентность .coherent включаем ЯВНО (см. r704 выше).
    // SRAM-почта (калибровка/кнопки/справка) не зависит от этого.
    // r1685: отдаём CPU1 таблицы MMU (копия L0 core0, LPAE) и МАСКУ SCTLR —
    // ядро включает MMU + кэши и работает с теми же виртуальными адресами.
    // SCTLR меняется маской (M|C|I|Z): прочие биты (EE/TE/U/XP) не трогаем.
    {
        uint32_t ttbr0, ttbcr, dacr, mask;
        __asm volatile("mrc p15, 0, %0, c2, c0, 0" : "=r"(ttbr0));
        __asm volatile("mrc p15, 0, %0, c2, c0, 2" : "=r"(ttbcr));
        __asm volatile("mrc p15, 0, %0, c3, c0, 0" : "=r"(dacr));
        // r1713: D-cache включён — DSP DCS на CPU1 без кэша не успевает
        // (стенд r1712: rdone=11 из rseq=291). SRAM-почта из прошлой схемы
        // больше не используется: почта DCS — в .bss (DRAM), обмен через
        // точечные clean/invalidate на обоих ядрах.
        // r1714: на Cortex-A7 ACTLR.SMP=0 глушит L1 аппаратно — без него
        // SCTLR.C бессилен. Ставим SMP на core0 и логируем факт.
        {
            uint32_t actlr;
            __asm volatile("mrc p15, 0, %0, c1, c0, 1" : "=r"(actlr));
            if (!(actlr & 0x40u)) {
                actlr |= 0x40u;
                __asm volatile("mcr p15, 0, %0, c1, c0, 1" :: "r"(actlr));
                __asm volatile("isb" ::: "memory");
            }
            printf("cpu0: ACTLR=%08X SMP=%u\n", (unsigned)actlr,
                   (unsigned)((actlr >> 6) & 1u));
        }
        mask = 0x1u | 0x4u | 0x1000u;   /* M|C|I */
        *(volatile uint32_t*)0x9040u = ttbr0;
        *(volatile uint32_t*)0x9044u = ttbcr;
        *(volatile uint32_t*)0x9048u = dacr;
        *(volatile uint32_t*)0x9050u = mask;
        __asm volatile("dsb st" ::: "memory");
    }
    extern int h3_cpu_start(int cpu, void (*entry)(void));
    extern void cpu1_entry(void);
    // r1690: сигнатуры в счётчиках CPU1 — иначе не отличить «ядро не писало»
    // (в SRAM остаётся мусор U-Boot) от «писало, но не растёт».
    *(volatile uint32_t*)0x905Cu = 0xDEAD0001u;
    *(volatile uint32_t*)0x9060u = 0xDEAD0002u;
    *(volatile uint32_t*)0x9064u = 0xDEAD0003u;
    __asm volatile("dsb st" ::: "memory");
    if (h3_cpu_start(1, cpu1_entry) == 1) {
        uart_puts("smp: CPU1 started (TFT core)\n");
        {
            // r1687: только числа и только после флага готовности 0x9058.
            extern uint32_t h3_hs_timer_lo_us(void);
            uint32_t t0 = h3_hs_timer_lo_us();
            while (*(volatile uint32_t*)0x9058u != 1u &&
                   (h3_hs_timer_lo_us() - t0) < 200000u) { }
            if (*(volatile uint32_t*)0x9058u != 1u)   // информативно только отказ
                uart_puts("MMU: cpu1 no flag (0x9058)\n");
        }
        g_cpu1_started = 1;   // r1683: хост аркад отдаёт конверсию кадра на CPU1
    } else {
        uart_puts("smp: CPU1 FAILED to start\n");
    }

// Меню на HDMI — обычная работа core0; справка на TFT.
    // r123: SRAM-почта 0x64 (кнопки с TFT) не zero-инициализируется и может
    // содержать мусор, пока CPU1 ещё не стартовал — чистим заранее.
    *(volatile int32_t*)0x64u = 0;
    __asm volatile("dsb st" ::: "memory");   // r0.198: закрыть запись до чтения CPU1
    for (;;) {
        // r797: фоновый опрос WiFi (DHCP-ретраи + приём FTP-команд/данных).
        // Сервер продолжает работать и после выхода с экрана «WiFi Transfer».
        extern int wifi_layer_poll(void);
        wifi_layer_poll();
        tft_help_show(NULL);
        int sel = menu_run();
        if (sel == -2) {
            settings_run();
            continue;
        }
        if (sel == -3) {
            menu_help();
            continue;
        }
        if (sel == -4) {
            menu_about();
            continue;
        }
        if (sel == -5) {
            menu_arcade_guide();
            continue;
        }
        if (sel < 0) continue;

        const char* id   = menu_get_id(sel);
        const char* name = menu_get_name(sel);
        const char* dir  = menu_get_dir(sel);

        // Самодостаточные системы (BIOS вшит, ROM с SD не нужен) —
        // запускаются напрямую из меню, минуя браузер ROM.
        if (strcmp(id, "portfolio") == 0) {
            sega_pad_init();             // чистый пад перед входом
            tft_help_show("portfolio");
            *(volatile uint32_t*)0x74u = 1;   // r162: игра — TFT (CPU1) заморожен
            __asm volatile("dsb st" ::: "memory");   // r0.198: флаг виден CPU1 до входа
            emu_run_portfolio(NULL, 0, name);
            usb_wait_release_all();                  // r0.204: кнопка выхода не «доезжает» в меню
            *(volatile uint32_t*)0x74u = 0;
            __asm volatile("dsb st" ::: "memory");
            sega_pad_init();             // и после выхода
            continue;
        }

        // MSX: BIOS и BASIC вшиты. Показываем экран выбора:
        //   1. Start BASIC
        //   2. Load cartridge from SD (если /roms/msx есть)
        if (strcmp(id, "msx") == 0) {
            extern void emu_run_msx(const uint8_t*, uint32_t, const char*);
            extern void msx_set_model(int);
            extern const char* msx_model_name(int);

            // r735: сначала выбор модели (MSX1/MSX2/MSX2+/Yamaha 503III)
            // msx_model_dialog определён выше (static) — виден из main без extern
            int mdl = msx_model_dialog();
            if (mdl < 0) continue;   // ESC — назад в меню
            msx_set_model(mdl);

            // проверяем наличие папки /roms/msx
            int has_dir = 0;
            fat_entry_t* list = fat_scratch();
            int n = fat_list("/roms", list, FAT_MAX_ENTRIES);
            for (int i = 0; i < n; i++) {
                if (list[i].size != 0) continue;
                const char* dn = list[i].name;
                if ((dn[0] == 'm' || dn[0] == 'M') &&
                    (dn[1] == 's' || dn[1] == 'S') &&
                    (dn[2] == 'x' || dn[2] == 'X')) { has_dir = 1; break; }
            }

            int choice = msx_launch_dialog(has_dir);
            if (choice == 1) {
                sega_pad_init();         // чистый пад перед входом
                tft_help_show("msx");
                *(volatile uint32_t*)0x74u = 1;   // r162: игра — TFT (CPU1) заморожен
                __asm volatile("dsb st" ::: "memory");   // r0.198: флаг виден CPU1
                emu_run_msx(NULL, 0, name);    // BASIC
                usb_wait_release_all();        // r0.204: кнопка выхода не «доезжает» в меню
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
                sega_pad_init();         // и после выхода
            } else if (choice == 2) {
                sega_pad_init();         // чистый пад перед браузером картриджей
                tft_help_show("msx");
                rom_browser_run("msx", name, "msx");
            }
            continue;
        }

        // ZX Spectrum: выбор модели -> ROM (.z80/.sna) или BASIC
        if (strcmp(id, "zxspectrum") == 0) {
            int m = zx_model_dialog();
            if (m < 0) continue;
            fuse_set_model(zx_models[m]);
            int src = zx_source_dialog();
            if (src == 0) continue;
            sega_pad_init();
            tft_help_show("zxspectrum");
            if (src == 2) {                  // BASIC
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_fuse(NULL, 0, "basic");
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                         // ROM через браузер (0x74 ставит run_emulator)
                rom_browser_run("zxspectrum", name, "zxspectrum");
            }
            sega_pad_init();
            continue;
        }

        // BK-0010/0011M: выбор модели -> ROM (.bin) или BASIC
        if (strcmp(id, "bk0010") == 0) {
            int m = bk_model_dialog();
            if (m < 0) continue;
            bk_set_model(bk_models[m]);
            int src = bk_source_dialog();   // 2=BASIC, 1=ROM(.bin/.img)
            if (src == 0) continue;
            sega_pad_init();
            tft_help_show("bk0010");
            if (src == 2) {                  // BASIC
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_bk(NULL, 0, "basic");
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                         // ROM через браузер (0x74 ставит run_emulator)
                rom_browser_run("bk0010", name, "bk0010");
            }
            sega_pad_init();
            continue;
        }

        // Amstrad CPC: вшитый BASIC (BIOS 6128) или ROM/диск с SD
        if (strcmp(id, "cpc") == 0) {
            int src = cpc_source_dialog();   // 2=BASIC, 1=ROM/диск
            if (src == 0) continue;
            sega_pad_init();
            tft_help_show("cpc");
            if (src == 2) {                  // BASIC (BIOS/BASIC вшиты в ядро)
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_cpc(NULL, 0, "basic");
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                         // ROM/диск через браузер (0x74 ставит run_emulator)
                rom_browser_run("cpc", name, "cpc");
            }
            sega_pad_init();
            continue;
        }

        // Enterprise 64/128: выбор модели -> ROM/image или BASIC (вшитый)
        if (strcmp(id, "enterprise") == 0) {
            int m = ep_model_dialog();
            if (m < 0) continue;
            ep_set_model(m);                 // 0=64, 1=128
            int src = ep_source_dialog();    // 2=BASIC, 1=ROM/файл (браузер)
            if (src == 0) continue;
            sega_pad_init();
            tft_help_show("enterprise");
            if (src == 2) {                  // BASIC (BIOS/BASIC вшиты в ядро)
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_ep(NULL, 0, "basic");
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                         // ROM/образ через браузер (0x74 ставит run_emulator)
                rom_browser_run("enterprise", name, "enterprise");
            }
            sega_pad_init();
            continue;
        }

        // Atari ST: вшитый EmuTOS (192 КБ) или свой TOS + дискеты с SD.
        // (r1548: vшитый EmuTOS — свободная GPL-ОС, emutos.sourceforge.io.)
        if (strcmp(id, "atarist") == 0) {
            extern void emu_run_atari_st_cw(const uint8_t*, uint32_t, const char*);
            int src = ast_source_dialog();       // 2=вшитый TOS, 1=ROM/диск
            if (src == 0) continue;
            sega_pad_init();
            tft_help_show("atarist");
            if (src == 2) {                      // EmuTOS (вшит в прошивку)
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_atari_st_cw(NULL, 0, NULL);
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                             // свой TOS + дискеты через браузер
                rom_browser_run("atarist", name, "atarist");
            }
            sega_pad_init();
            continue;
        }

        // МС1504: «загрузка программ с SD» или «встроенное ПО» (BIOS вшит)
        if (strcmp(id, "ms1504") == 0) {
            extern void emu_run_ms1504(const uint8_t*, uint32_t, const char*);
            int src = ms1504_source_dialog();
            if (src == 0) continue;
            sega_pad_init();                 // чистый пад перед входом
            tft_help_show("ms1504");
            if (src == 2) {                  // встроенное ПО
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_ms1504(NULL, 0, "builtin");
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                         // программы с SD (0x74 ставит run_emulator)
                rom_browser_run("ms1504", name, "ms1504");
            }
            sega_pad_init();
            continue;
        }

        // Радио-86РК: «программы с SD» или «встроенный монитор» (ПЗУ вшито)
        if (strcmp(id, "radio86rk") == 0) {
            extern void emu_run_rk86(const uint8_t*, uint32_t, const char*);
            int src = rk86_source_dialog();
            if (src == 0) continue;
            sega_pad_init();                 // чистый пад перед входом
            tft_help_show("radio86rk");
            if (src == 2) {                  // встроенный монитор
                *(volatile uint32_t*)0x74u = 1;
                __asm volatile("dsb st" ::: "memory");
                emu_run_rk86(NULL, 0, "monitor");
                usb_wait_release_all();
                usb_kbd_restart_intr();
                *(volatile uint32_t*)0x74u = 0;
                __asm volatile("dsb st" ::: "memory");
            } else {                         // программы с SD (0x74 ставит run_emulator)
                rom_browser_run("radio86rk", name, "radio86rk");
            }
            sega_pad_init();
            continue;
        }

        // Commodore 64: выбор источника -> вшитый BASIC или ROM/диск с SD
        // (r1284: ядро Frodo, строго PAL — выбора машины нет).
        if (strcmp(id, "c64") == 0) {
            extern void emu_run_frodo(const uint8_t*, uint32_t, const char*);
            for (;;) {
                int src = c64_source_dialog();// 2=BASIC, 1=ROM/диск
                if (src == 0) break;          // ESC — назад в главное меню
                sega_pad_init();
                tft_help_show("c64");
                if (src == 2) {               // BASIC (вшитый KERNAL+Basic)
                    *(volatile uint32_t*)0x74u = 1;
                    __asm volatile("dsb st" ::: "memory");
                    emu_run_frodo(NULL, 0, "basic");
                    usb_wait_release_all();
                    usb_kbd_restart_intr();
                    *(volatile uint32_t*)0x74u = 0;
                    __asm volatile("dsb st" ::: "memory");
                } else {                      // ROM/диск через браузер (0x74 ставит run_emulator)
                    rom_browser_run("c64", name, "c64");
                }
                sega_pad_init();
            }
            continue;
        }

        // Atari 8-bit: выбор машины -> вшитый BASIC или ROM с SD
        if (strcmp(id, "atari800") == 0) {
            extern void emu_run_atari800(const uint8_t*, uint32_t, const char*);
            // r787: цикл выбора A8 — после выхода из эмулятора возвращаемся
            // в меню выбора этой же системы (машина -> BASIC/ROM), а не в
            // главное меню (как у других систем, r625).
            for (;;) {
                // r787: сначала выбор машины (400/800 / 800XL / 130XE / XEGS / 320K)
                int am = a8_machine_dialog();
                if (am < 0) break;      // ESC — назад в главное меню
                a8_set_machine(am);
                int src = a8_source_dialog();   // 1=BASIC, 2=ROM
                if (src == 0) break;    // ESC — назад в главное меню
                sega_pad_init();
                tft_help_show("atari800");
                if (src == 1) {         // BASIC (вшитый)
                    *(volatile uint32_t*)0x74u = 1;
                    __asm volatile("dsb st" ::: "memory");
                    emu_run_atari800(NULL, 0, "basic");
                    usb_wait_release_all();
                    usb_kbd_restart_intr();
                    *(volatile uint32_t*)0x74u = 0;
                    __asm volatile("dsb st" ::: "memory");
                    continue;           // вернуться в меню выбора A8
                } else {                // ROM через браузер (сам возвращается сюда)
                    rom_browser_run("atari800", name, "atari800");
                    continue;
                }
            }
            sega_pad_init();
            continue;
        }

        // Apple II+: выбор источника -> встроенный Applesoft BASIC или образ
        // диска с SD (r1370: как C64/A8; ROM вшит, правило владельца).
        if (strcmp(id, "apple2") == 0) {
            extern void emu_run_apple2(const uint8_t*, uint32_t, const char*);
            extern void emu_set_apple2_model(int);
            for (;;) {
                int model = 0;
                int src = apple2_source_dialog(&model); // 1=BASIC, 2=образ
                if (src == 0) break;          // ESC — назад в главное меню
                emu_set_apple2_model(model);  // 0 = ][+, 1 = //e 128K
                printf("apple2: dialog src=%d model=%d\n", src, model);
                sega_pad_init();
                tft_help_show("apple2");
                if (src == 1) {               // Applesoft BASIC (вшитый ROM)
                    printf("apple2: run basic model=%d\n", model);
                    *(volatile uint32_t*)0x74u = 1;
                    __asm volatile("dsb st" ::: "memory");
                    emu_run_apple2(NULL, 0, "applesoft");
                    usb_wait_release_all();
                    usb_kbd_restart_intr();
                    *(volatile uint32_t*)0x74u = 0;
                    __asm volatile("dsb st" ::: "memory");
                } else {                      // образ диска (0x74 ставит run_emulator)
                    printf("apple2: browser enter\n");
                    rom_browser_run("apple2", name, "apple2");
                    printf("apple2: browser exit\n");
                }
                sega_pad_init();
            }
            continue;
        }

        // Commodore Amiga: вшитый Workbench 1.3 (DF0, KS 1.3) или ADF с SD.
        // r1232: отдельный пункт, как у C64/A8, вместо прямого браузера.
        if (strcmp(id, "amiga") == 0) {
            for (;;) {
                int src = amiga_source_dialog();   // 1 = WB вшит, 2 = ADF с SD
                if (src == 0) break;               // ESC — назад в главное меню
                sega_pad_init();
                tft_help_show("amiga");
                if (src == 1) {
                    *(volatile uint32_t*)0x74u = 1;   // TFT (CPU1) заморожен
                    __asm volatile("dsb st" ::: "memory");
                    emu_run_amiga_wb();
                    usb_wait_release_all();
                    usb_kbd_restart_intr();
                    *(volatile uint32_t*)0x74u = 0;
                    __asm volatile("dsb st" ::: "memory");
                } else {
                    rom_browser_run("amiga", name, "amiga");
                }
                sega_pad_init();
            }
            continue;
        }

        // PC/XT-286: диалог в отдельном объекте (pxt_dialog.c, линкуется
        // последним) — вставка в main.c ломала USB-клавиатуру (r1378/r1426).
        if (strcmp(id, "pxt") == 0) {
            extern void pxt_menu_run(const char* name);
            pxt_menu_run(name);
            continue;
        }

        // Game & Watch / Электроника: подменю-селектор IM-XX (RUS) / G&W (ENG).
        // Один пункт меню; выбор задаёт каталог /roms/gw/RUS или /roms/gw/ENG.
        if (strcmp(id, "gw") == 0) {
            int src = gw_source_dialog();
            if (src == 0) continue;            // ESC/назад — в меню
            const char* subdir = (src == 1) ? "gw/RUS" : "gw/ENG";
            sega_pad_init();
            tft_help_show("gw");
            rom_browser_run("gw", name, subdir);
            sega_pad_init();
            continue;
        }

        rom_browser_run(id, name, dir);
    }
}
