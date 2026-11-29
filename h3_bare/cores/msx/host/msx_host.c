// msx_host.c — host-слой порта fMSX для bare-metal H3.
// Включает кадровый цикл, рендер (PutImage), ввод (Sega-геймпад + USB-клава).
//
// Регистры Z80 и слоты: Установка Mode=MSX_MSX2|MSX_PAL, RAMPages=4, VRAMPages=4
// (128K+64K) — V9938 MSX2-совместимость. ROM-дампы вшиты (MSX2.ROM + MSX2EXT.ROM).

#include <stdint.h>
#include <string.h>

// ---- ядро fMSX (ДО Common.h: Common.h использует макросы/глобалы из MSX.h) ----
#include "../fMSX/MSX.h"
#include "../EMULib/Sound.h"
#include "../EMULib/EMULib.h"

/* fMSX: ROMType[] определён в MSX.c, в заголовках extern НЕ объявлен */
extern uint8_t ROMType[];

#include "../fMSX/V9938.h"

// ---- макросы для рендера (должны быть до Common.h/Wide.h) ----
#define SND_RATE 48000
#define BORDER 8
#define WIDTH  (256 + (BORDER << 1))
#define HEIGHT (212 + (BORDER << 1))
#define MAX_HEIGHT   (256 + BORDER)
#define MAX_SCANLINE (255)

#define PIXEL(R,G,B) (uint16_t)((((31*(R)/255)<<11)|((63*(G)/255)<<5)|(31*(B)/255)))

uint16_t XPal[80];
uint16_t BPal[256];
uint16_t XPal0;
int      LastScanline;
int      OverscanMode = 0;
unsigned frame_number = 0;

#define HiResMode        (0)
#define InterlacedMode   (0)
#define OverscanMode     (OverscanMode)
#define OddPage          (frame_number & 1)

// Буфер кадра: плоский массив. В 512-пиксельных режимах (SCREEN6/7)
// Wide.h использует stride 2*WIDTH слов/строку — буфер должен вмещать
// максимум: 2*WIDTH * MAX_HEIGHT. Для 256-режимов stride = WIDTH.
static uint16_t image_buffer[2 * WIDTH * MAX_HEIGHT];
unsigned image_buffer_width  = WIDTH;
unsigned image_buffer_height = HEIGHT;
static char g_cart_name[48];   // r0.392: имя ROM для сообщений (экрана/UART)

#define XBuf image_buffer
#define WBuf image_buffer

#include "../fMSX/Common.h"
#include "../fMSX/Wide.h"

#include "msx_compat.h"
#include "sega_pad.h"
#include "btn_pad.h"
#include "usb_kbd.h"
#include "fb_text.h"
#include "emu.h"
#include "emulog.h"
#include "h3_hs_timer.h"
#include "i2s.h"

extern int printf(const char* fmt, ...);
extern uint16_t emu_period_us;   // r0.210: для MSX ставим 50 Гц (PAL)

#define EMU_FB  ((uint16_t*)0x5F800000)
#define EMU_W   320
#define EMU_H   240

// ---- r1521: аппаратный DE2 GSU (вместо программного emu_scale) ----
// Кадр MSX — RGB565 в EMU_FB (320×240) после PutImage. Ширина источника
// ПЕРЕМЕННАЯ: vw = min(image_buffer_width, 320) — 272 (обычные режимы) или
// 320 (широкие 544 сжаты PutImage); высота 228. В msx_render_frame кадр
// конвертируется в XRGB8888 (msx_rgb32, упакован vw×vh — строки по vw слов,
// DE2 PITCH = INSIZE, урок r1495), GSU растягивает на всю высоту FB_H=600
// с сохранением пропорций (dst_w = vw×600/vh, кламп 1024, dx по центру —
// как MD r1505). Слой перекалибруется при смене vw (урок r1506 —
// «строки разъехались»). Сброс флага при входе (урок r1496). Fallback —
// программный emu_scale (g_msx_hw_scaler_active=0). r1519-эталон:
// вызывается БЕЗУСЛОВНО каждый кадр.
static uint32_t msx_rgb32[320 * 240] __attribute__((aligned(4), section(".noinit_fbn")));
static int g_msx_hw_scaler_active = 0;
static int g_msx_gsu_w = 0;
static int g_msx_gsu_h = 0;

// r1521: рендер кадра MSX на DE2 GSU. К этому моменту PutImage уже
// скопировал кадр RGB565 vw×vh в EMU_FB (лево-верх, страйд 320 — широкие
// 544 сжаты до 320). Конвертируем его в XRGB8888 (msx_rgb32, упакован
// vw×vh — строки по vw слов, PITCH = INSIZE, урок r1495), DE2 GSU
// растягивает на всю высоту FB_H=600 с сохранением пропорций
// (dst_w = vw×600/vh, кламп 1024, dx по центру). Fallback — программный
// emu_scale из самого EMU_FB (g_msx_hw_scaler_active=0).
void msx_render_frame(int vw, int vh) {
    extern int h3_de2_ui_scaler_rect(uint32_t addr, uint32_t src_w, uint32_t src_h,
                                     uint32_t bpp, uint32_t dx, uint32_t dy,
                                     uint32_t dw, uint32_t dh);
    extern void usb_cache_clean(uint32_t addr, uint32_t size);
    if (vw <= 0) vw = EMU_W;
    if (vh <= 0) vh = 228;
    if (vw > EMU_W) vw = EMU_W;
    if (vh > EMU_H) vh = EMU_H;
    // r1521: размер сменился (или слой ещё не настроен) — перекалибровка GSU.
    if (!g_msx_hw_scaler_active || vw != g_msx_gsu_w || vh != g_msx_gsu_h) {
        // Растяжение на всю высоту FB_H=600 с сохранением пропорций (как emu_scale).
        int dh = 600;   // FB_H
        int dw = (vw * 600) / vh;
        if (dw > 1024) dw = 1024;
        if (dw <= 0) return;
        int dx = (1024 - dw) / 2;
        if (h3_de2_ui_scaler_rect((uint32_t)(uintptr_t)msx_rgb32,
                                  (uint32_t)vw, (uint32_t)vh, 32,
                                  (uint32_t)dx, 0, (uint32_t)dw, (uint32_t)dh) == 0) {
            g_msx_hw_scaler_active = 1;
            g_msx_gsu_w = vw;
            g_msx_gsu_h = vh;
            printf("MSX: DE2 GSU scaler %dx%d->%dx%d\n", vw, vh, dw, dh);
        } else {
            printf("MSX: GSU scaler failed, fallback CPU emu_scale\n");
        }
    }
    if (g_msx_hw_scaler_active) {
        // RGB565 -> XRGB8888, упакованно vw×vh (строки по vw слов):
        // DE2 PITCH = INSIZE, читает ровно vw слов на строку (урок r1495).
        // Источник — EMU_FB со страйдом 320 (PutImage уже скопировал).
        const uint16_t* s = EMU_FB;
        uint32_t* d = msx_rgb32;
        for (int y = 0; y < vh; y++) {
            const uint16_t* srow = s + y * EMU_W;
            uint32_t* drow = d + (size_t)y * vw;
            for (int x = 0; x < vw; x++) {
                uint16_t p = srow[x];
                drow[x] = (uint32_t)(((p >> 11) & 0x1Fu) << 19) |
                          (uint32_t)(((p >> 5)  & 0x3Fu) << 10) |
                          (uint32_t)((p & 0x1Fu) << 3);
            }
        }
        usb_cache_clean((uint32_t)(uintptr_t)msx_rgb32,
                        (uint32_t)((size_t)vw * vh * 4u));
    }
}

// Состояние
static int g_loaded = 0;

// r0.208: выход по удержанию ESC. Детектим из ТОГО ЖЕ boot-отчёта, что читает
// и ядро (emu_run_msx больше не полагается на повторный usb_kbd_get_raw внутри
// emu_esc_hold — у Low-Speed донгла второй опрос за кадр мог отдать пусто и
// «терял» ESC, из-за чего из MSX нельзя было выйти).
int  msx_exit_req = 0;
static uint32_t msx_esc_t0 = 0;

// ---- SetColor — вызывается ядром для установки цвета палитры ----
// fMSX рисует текстовые/graphics-режимы (SCREEN 0-4) через XPal[], а
// BITMAP-режимы (SCREEN 5-8 — почти все MSX2-игры) через BPal[]. Раньше
// BPal нигде не заполнялся → MSX2-картриджи давали ЧЁРНЫЙ экран (r0.206).
void SetColor(uint8_t N, uint8_t R, uint8_t G, uint8_t B) {
    uint16_t c = PIXEL(R, G, B);
    if (N < 80) XPal[N] = c;
    if (N == 0) XPal0 = c;  // цвет фона
    BPal[N] = c;            // r0.206: bitmap-палитра (SCREEN 5-8)
}

// ---- Joystick — вызывается ядром на строке 192 каждого кадра ----
unsigned int Joystick(void) {
    uint16_t pad = pad_scan_combined();
    unsigned int js = 0;
    if (pad & 0x0001) js |= JST_UP;
    if (pad & 0x0002) js |= JST_DOWN;
    if (pad & 0x0004) js |= JST_LEFT;
    if (pad & 0x0008) js |= JST_RIGHT;
    if (pad & 0x0010) js |= JST_FIREA;   // A
    if (pad & 0x0020) js |= JST_FIREB;   // B
    if (pad & 0x0040) js |= JST_FIREA;   // C
    if (pad & 0x0100) js |= JST_FIREB;   // X
    if (pad & 0x0200) js |= JST_FIREA;   // Y
    if (pad & 0x0080) js |= JST_FIREA;   // Start
    if (pad & 0x0800) js |= JST_FIREB;   // Mode
    // r0.209: дублируем в ОБЕ половины (младший байт = джойстик 1, старший = 2) —
    // игры читают то порт 1, то порт 2; без дублирования пад «не работает».
    return js | (js << 8);
}

// ---- Mouse — заглушка ----
unsigned int Mouse(uint8_t N) { (void)N; return 0; }

// ---- PlayAllSound — реализация через fMSX RenderAndPlayAudio ----
// Вызывается ядром на каждом VBlank. Рендерит звук и зовёт WriteAudio().
void PlayAllSound(int uSec) {
    (void)uSec;
    RenderAndPlayAudio((unsigned int)-1);   // все доступные сэмплы
}

// ---- WriteAudio — звук MSX на I2S (r735) ----
// fMSX рендерит МОНО int16_t 48000 Гц (RenderAudio/PlayAudio, см.
// EMULib/Sound.c: Buf[I]=D — один сэмпл на канал), Length — число сэмплов.
// Раньше была заглушка: PSG/YM2413 синтезировались, но в I2S не уходили.
unsigned int WriteAudio(int16_t *Data, unsigned int Length) {
    if (!Data || Length == 0) return Length;
    if (Length > 2048) Length = 2048;
    // r1326 (A1): fMSX даёт МОНО int16 (PSG+YM2413, 48000 Гц). Разворачиваем
    // в стерео-пары и подаём ОДНИМ i2s_push_block вместо цикла push_sample.
    static int16_t st[2048 * 2];
    for (unsigned int i = 0; i < Length; i++) {
        st[2 * i]     = Data[i];
        st[2 * i + 1] = Data[i];
    }
    i2s_push_block(st, Length);
    return Length;   // «всё записано»
}

// ---- PutImage — перенос image_buffer в EMU_FB (как libretro.c) ----
// Широкие режимы V9938: SCREEN 6, SCREEN 7, TEXT80 (MAXSCREEN+1) — рендер
// (Wide.h RefreshBorder512/RefreshLineTx80) пишет строки с шагом 2*WIDTH.
// Если копировать такие строки с шагом WIDTH — каждая строка двоится.
static void update_image_buffer_size(uint8_t screen_mode) {
    if ((screen_mode == 6) || (screen_mode == 7) || (screen_mode == MAXSCREEN + 1))
        image_buffer_width = WIDTH << 1;   // 544
    else
        image_buffer_width = WIDTH;        // 272
    image_buffer_height = HEIGHT;          // 228
}

void PutImage(void) {
    update_image_buffer_size(ScrMode);

    int iw = (int)image_buffer_width;     // 272 или 544
    int ih = (int)image_buffer_height;    // 228
    if (iw <= 0) iw = WIDTH;
    if (ih <= 0) ih = HEIGHT;

    // EMU_FB фиксированной ширины 320. Если рендер широкий (544) —
    // сжимаем по X nearest-neighbour (аккумулятор 16.16, без делений в цикле).
    if (iw <= EMU_W) {
        // Узкий режим: прямое копирование
        for (int y = 0; y < ih && y < EMU_H; y++) {
            const uint16_t* src = &image_buffer[y * iw];
            uint16_t* dstv = EMU_FB + y * EMU_W;
            for (int x = 0; x < iw; x++)
                dstv[x] = src[x];
        }
    } else {
        // Широкий режим: ikx — индекс исходной колонки для каждой целевой
        uint32_t step = ((uint32_t)iw << 16) / (uint32_t)EMU_W;
        uint32_t acc = step >> 1;
        int sx_tab[EMU_W];
        for (int x = 0; x < EMU_W; x++) {
            sx_tab[x] = (int)(acc >> 16);
            acc += step;
            if (acc >= ((uint32_t)iw << 16)) acc -= (uint32_t)iw << 16;
        }
        for (int y = 0; y < ih && y < EMU_H; y++) {
            const uint16_t* src = &image_buffer[y * iw];
            uint16_t* dstv = EMU_FB + y * EMU_W;
            for (int x = 0; x < EMU_W; x++)
                dstv[x] = src[sx_tab[x]];
        }
    }
    frame_number++;
}

// r1369: определение расширения образа (регистронезависимо).
static int msx_ext_eq(const char* name, const char* ext)
{
  const char* d = strrchr(name, '.');
  if (!d) return 0;
  for (const char *a = d, *b = ext; *a && *b; a++, b++) {
    char ca = *a, cb = *b;
    if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
    if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
    if (ca != cb) return 0;
    if (!b[1] && !a[1]) return 1;
  }
  return 0;
}
// fMSX CHGDSK: ChangeDisk(0,"MSXDSK.DSK") -> LoadFDI -> rfopen("MSXDSK.DSK"),
// который msx_compat.c отдаёт наш буфер. Затем ChangeDisk(0,0) (извлечь).
uint8_t ChangeDisk(uint8_t N, const char* FileName);   // msx_Msx (fMSX/MSX.c)

static int msx_disk_insert(int drive, const char* path, const uint8_t* data,
                           uint32_t size, const char* name)
{
  (void)path; (void)name;
  if (drive != 0 || !data || size == 0) return -1;
  msx_compat_set_disk(data, size);
  return ChangeDisk(0, "MSXDSK.DSK") ? 0 : -1;
}

static const emu_disk_ops_t g_ops_msx = {
  1, "dsk;fdi;trd;scl;img", 1, msx_disk_insert
};

// ---- public API ----

// r735: выбор модели MSX (порт fMSX целиком, не только Yamaha).
// Устанавливается из подменю перед запуском (main.c / диспетчер).
//   0 = MSX1  (TMS9918), 1 = MSX2 (V9938), 2 = MSX2+ (V9958), 3 = Yamaha YIS-503III
static int g_msx_model = 1;   // дефолт MSX2
void msx_set_model(int m) { g_msx_model = m; }
int  msx_get_model(void) { return g_msx_model; }

// Имя модели для подменю/логов.
const char* msx_model_name(int m) {
    switch (m) {
    case 0: return "MSX1 (TMS9918)";
    case 1: return "MSX2 (V9938)";
    case 2: return "MSX2+ (V9958)";
    case 3: return "Yamaha YIS-503III";
    default: return "MSX2 (V9938)";
    }
}

int msx_init_game(const uint8_t* rom, uint32_t size) {
    printf("MSX: init size=%u\n", (unsigned)size);
    g_loaded = 0;
    msx_exit_req = 0;   // r0.208
    msx_esc_t0 = 0;

    // Очищаем обращения к глобальным переменным через TrashMSX (если был предыдущий запуск)
    TrashMSX();

    // Инициализация переменных ядра
    Mode     = 0;
    RAMPages = 0;
    VRAMPages = 0;
    UPeriod  = 100;   // 100% кадра — рисуем всегда
    ExitNow  = 0;

    // r735: модель из подменю. Для MSX1 — 64K RAM/32K VRAM (минимум),
    // MSX2/2+/503 — 128K RAM/128K VRAM (как раньше). Регион: PAL (Европа).
    // r1369: MSX_PATCHBDOS — загрузить DISK.ROM (BDOS/PHYDIO) и
    // MSX_MSXDOS2 — MSXDOS2.ROM (Disk BASIC 2.0 на MSX2+): без них .dsk не
    // читается (как fmsx_simbdos/fmsx_dos2=Yes в эталоне).
    int model = g_msx_model;
    int NewMode;
    int RAMpg, VRAMpg;
    switch (model) {
    case 0:  // MSX1
        NewMode = MSX_MSX1 | MSX_PAL | MSX_GUESSA | MSX_GUESSB |
                  MSX_PATCHBDOS;
        RAMpg = 4; VRAMpg = 2;   // 64K RAM, 32K VRAM
        break;
    case 2:  // MSX2+
        NewMode = MSX_MSX2P | MSX_PAL | MSX_GUESSA | MSX_GUESSB |
                  MSX_PATCHBDOS | MSX_MSXDOS2;
        RAMpg = 8; VRAMpg = 8;   // 128K RAM, 128K VRAM
        break;
    case 3:  // Yamaha YIS-503III (MSX2, Европа)
        NewMode = MSX_MSX2 | MSX_PAL | MSX_GUESSA | MSX_GUESSB |
                  MSX_PATCHBDOS | MSX_MSXDOS2;
        RAMpg = 4; VRAMpg = 4;
        break;
    default: // MSX2
        NewMode = MSX_MSX2 | MSX_PAL | MSX_GUESSA | MSX_GUESSB |
                  MSX_PATCHBDOS | MSX_MSXDOS2;
        RAMpg = 4; VRAMpg = 4;
        break;
    }
    printf("MSX: model=%d (%s)\n", model, msx_model_name(model));

    // Устанавливаем режим, грузим BIOS из встроенных дампов
    if (!StartMSX(NewMode, RAMpg, VRAMpg)) {
        printf("MSX: StartMSX FAILED\n");
        return 0;
    }

    // r0.211: включить джойстики в сокетах 1/2. Без этого JOYTYPE(N)==JOY_NONE
    // (Mode=…0005), и порт PSG 0xA2 отдаёт 0x7F — т.е. пад «не активен»
    // (клавиатура при этом работает, т.к. идёт по матрице). Как в эталоне
    // fMSX libretro.c:1277-1278.
    SETJOYTYPE(0, JOY_STICK);
    SETJOYTYPE(1, JOY_STICK);

    // r735 (порт fMSX целиком):
    //   CPM.ROM — картридж CP/M: НЕ грузим при старте (нужен только по команде
    //   пользователя, как на железе). Грузится по запросу.
    //   NET.ROM — сетевой BIOS: на реальной Ямахе стартует ПОСЛЕ основного
    //   BIOS. У нас пока НЕ грузится автоматически (init-хок уводил в цикл,
    //   r0.400) — включать отдельной опцией.
    int net_lr = 0, cpm_lr = 0;
    (void)net_lr; (void)cpm_lr;
    printf("MSX: CPM/NET картриджи при старте не грузятся (r735)\n");

    // Если был передан образ картриджа — загружаем в слот A.
    // LoadCart() в ядре делает rfopen("CARTA.ROM"), поэтому даём стабу
    // валидный источник через msx_compat_set_cart() (буфер в памяти).
    // r1369: .dsk/.fdi/.trd/.scl/.img — это НЕ картридж, а ДИСК: монтируем
    // через ChangeDisk (как в эталоне libretro.c:1219-1231), картридж не грузим.
    int cart_lr = -1;
    int is_disk = 0;
    {
        const char* nm = (g_cart_name[0] ? g_cart_name : "game.rom");
        is_disk = msx_ext_eq(nm, ".dsk") || msx_ext_eq(nm, ".fdi") ||
                  msx_ext_eq(nm, ".trd") || msx_ext_eq(nm, ".scl") ||
                  msx_ext_eq(nm, ".img");
    }
    if (rom && size > 0 && is_disk) {
        msx_compat_set_disk(rom, size);
        printf("MSX: disk image '%s' (%u Б) через ChangeDisk\n", g_cart_name, (unsigned)size);
        if (!ChangeDisk(0, "MSXDSK.DSK"))
            printf("MSX: ChangeDisk FAILED (DISK.ROM?)\n");
    } else if (rom && size > 0) {
        msx_compat_set_cart(rom, size);
        // r0.392: диагностика до LoadCart — типичные причины «игра не
        // запустилась» с большими/чужими ROM:
        //   * файл на самом деле ZIP (начинается с 'PK') — fMSX грузит
        //     ТОЛЬКО сырой .rom (zip он не распаковывает);
        //   * нет «AB»-заголовка — fMSX принципиально откажет в LoadCart.
        if (size >= 2 && rom[0] == 'P' && rom[1] == 'K') {
            printf("MSX: WARN картридж похож на ZIP ('PK', %u Б) — распакуйте в .rom\n",
                   (unsigned)size);
        } else {
            int ab = (size >= 2 && rom[0] == 'A' && rom[1] == 'B') ||
                     (size >= 0x4002 && rom[0x4000] == 'A' && rom[0x4001] == 'B') ||
                     (size >= 0x2002 && rom[size - 0x2000] == 'A' && rom[size - 0x2000 + 1] == 'B');
            if (!ab)
                printf("MSX: WARN нет 'AB'-заголовка (0/0x4000/посл.стр.) — мэппер может не распознаться\n");
        }
        // StartMSX уже загрузил системные картриджи (MSXDOS2 и т.д.),
        // но пользовательский ROMName[0]="CARTA.ROM" грузится ТОЛЬКО
        // в StartMSX (строка 592). Он уже выполнен. Поэтому повторно:
        cart_lr = LoadCart("CARTA.ROM", 0, ROMGUESS(0) | ROMTYPE(0));
        printf("MSX: LoadCart -> %d (%u КБ, mapper=%d)%s\n", cart_lr,
               (unsigned)(size >> 10), (int)ROMType[0], cart_lr ? "" : " — НЕ ЗАГРУЖЕН");
        if (cart_lr <= 0) {
            fb_clear();
            fb_text_center("MSX: cart not loaded", 200, 2, 0x00FF4444);
            fb_text_center(g_cart_name, 240, 2, 0x00FFFFFF);
            fb_text_center("no AB header / ZIP (extract)", 258, 1, 0x00AAAAAA);
            fb_flush();
            udelay(2000000);
            fb_clear(); fb_flush();
        }
    }

    // r0.392: читаемая строка модели вместо голого Mode-битмаски.
    // Версия VDP по флагам Mode:
    //   MSX_MSX2P — V9958 (MSX2+), MSX_MSX2 — V9938, иначе V9918 (MSX1).
    const char* mach = (Mode & MSX_MSX2P) ? "MSX2+ (V9958)"
                     : (Mode & MSX_MSX2)  ? "MSX2 (V9938)"
                                          : "MSX1 (TMS9918)";
    const char* tv   = (Mode & MSX_PAL) ? "PAL 50Hz" : "NTSC 60Hz";
    printf("MSX: machine=%s %s RAM=%uKB VRAM=%uKB\n",
           mach, tv, (unsigned)RAMPages * 16, (unsigned)VRAMPages * 16);
    printf("MSX: Mode=%08X — Yamaha YIS-503III (MSX2, Европа, PAL)\n",
           (unsigned)Mode);

    // r0.392: «захват сессии» по UART при входе в эмулятор.
    extern unsigned char fMSX_ROMs_MSX2_ROM[];
    extern unsigned char fMSX_ROMs_MSX2EXT_ROM[];
    extern unsigned int  fMSX_ROMs_MSX2_ROM_len;
    extern unsigned int  fMSX_ROMs_MSX2EXT_ROM_len;
    printf("MSX: ================= session =================\n");
    printf("MSX: machine   YIS-503III (%s) %s RAM=%uKB VRAM=%uKB\n",
           mach, tv, (unsigned)RAMPages * 16, (unsigned)VRAMPages * 16);
    printf("MSX: bios      basic-bios2 %u B, sub %u B\n",
           fMSX_ROMs_MSX2_ROM_len, fMSX_ROMs_MSX2EXT_ROM_len);
    printf("MSX:   head(BIOS) %02X %02X %02X %02X | sub %02X %02X %02X %02X\n",
           fMSX_ROMs_MSX2_ROM[0], fMSX_ROMs_MSX2_ROM[1],
           fMSX_ROMs_MSX2_ROM[2], fMSX_ROMs_MSX2_ROM[3],
           fMSX_ROMs_MSX2EXT_ROM[0], fMSX_ROMs_MSX2EXT_ROM[1],
           fMSX_ROMs_MSX2EXT_ROM[2], fMSX_ROMs_MSX2EXT_ROM[3]);
    printf("MSX: carts     slot2=CPM.ROM (СПМ, lr=%d)  slot3=NET.ROM (СЕТЬ, lr=%d)\n",
           cpm_lr, net_lr);
    printf("MSX: user cart %s (%u Б) mapper=%d lr=%d\n",
           g_cart_name, (unsigned)size, (int)ROMType[0], cart_lr);
    printf("MSX: ==========================================\n");

    // Звук: fMSX PSG/AY-3-8910 + YM2413 (NukeYKT) → RenderAndPlayAudio →
    // WriteAudio → I2S. InitSound обязателен (иначе SndRate=0, тишина).
    InitSound(SND_RATE);
    // r944: target кольца адаптивный (emu_throttle по факт. потоку) — не хардкодим.

    g_loaded = 1;
    return 1;
}

// ---- маппинг HID-сканкода USB-клавиатуры в fMSX-код (KBD_*) ----
// USB клавиатура отдаёт сырые HID usage (0x04=a ... 0x1D=z, 0x28=Enter...).
// fMSX-код = индекс в Keys[][]; для ASCII это сам символ (0x21-0x7F),
// спецклавиши — KBD_* (MSX.h).
//
// r0.393: полная USB HID-таблица (Keyboard/Keypad Usage, 0x04..0x65+0xE0..).
// Было замаплено частично, а цифирный блок сидел СО СДВИГОМ (0x53 — это
// NumLock, а не Keypad 1; 0x59 — Keypad 1, а не 7): на обычной клавиатуре
// цифры с Numpad попадали не туда. Ниже — стандарт USB Foundation Spec.
// Клавиш, которых НЕТ на MSX (F6-F12, PageUp/Down, End, PrintScreen, Win),
// даём разумные MSX-эквиваленты; F9 занят переключателем RU/LAT.
static int hid_to_fmsx(uint8_t sc) {
    switch (sc) {
    case 0x04: return 'a';   case 0x05: return 'b';   case 0x06: return 'c';
    case 0x07: return 'd';   case 0x08: return 'e';   case 0x09: return 'f';
    case 0x0A: return 'g';   case 0x0B: return 'h';   case 0x0C: return 'i';
    case 0x0D: return 'j';   case 0x0E: return 'k';   case 0x0F: return 'l';
    case 0x10: return 'm';   case 0x11: return 'n';   case 0x12: return 'o';
    case 0x13: return 'p';   case 0x14: return 'q';   case 0x15: return 'r';
    case 0x16: return 's';   case 0x17: return 't';   case 0x18: return 'u';
    case 0x19: return 'v';   case 0x1A: return 'w';   case 0x1B: return 'x';
    case 0x1C: return 'y';   case 0x1D: return 'z';
    case 0x1E: return '1';   case 0x1F: return '2';   case 0x20: return '3';
    case 0x21: return '4';   case 0x22: return '5';   case 0x23: return '6';
    case 0x24: return '7';   case 0x25: return '8';   case 0x26: return '9';
    case 0x27: return '0';
    case 0x28: return KBD_ENTER;
    case 0x29: return KBD_ESCAPE;
    case 0x2A: return KBD_BS;
    case 0x2B: return KBD_TAB;
    case 0x2C: return KBD_SPACE;
    case 0x2D: return '-';   case 0x2E: return '=';   case 0x2F: return '[';
    case 0x30: return ']';   case 0x31: return '\\';
    case 0x32: return KBD_DEAD;   /* ISO Non-US #~ — как клавиша акцентов */
    case 0x33: return ';';   case 0x34: return '\'';  case 0x35: return '`';
    case 0x36: return ',';   case 0x37: return '.';   case 0x38: return '/';
    case 0x39: return KBD_CAPSLOCK;
    case 0x3A: return KBD_F1;  case 0x3B: return KBD_F2;
    case 0x3C: return KBD_F3;  case 0x3D: return KBD_F4;  case 0x3E: return KBD_F5;
    /* F6-F12 — нет на MSX: даём ближайшие MSX-клавиши (F9 — RU/LAT см. ниже);
       F8=INSERT, F11=CapsLock (как на ПК-клавиатурах), F10/F12=STOP(COPY). */
    case 0x3F: return KBD_COUNTRY;   /* F6 → COUNTRY */
    case 0x40: return KBD_SELECT;    /* F7 → SELECT  */
    case 0x41: return KBD_INSERT;    /* F8 → INSERT  */
    /* 0x42 = F9 — переключатель RU/LAT (обрабатывается в msx_run_frame) */
    case 0x43: return KBD_STOP;      /* F10 → STOP  */
    case 0x44: return KBD_CAPSLOCK;  /* F11 → CapsLock */
    case 0x45: return KBD_STOP;      /* F12 → STOP  */
    case 0x46: return KBD_STOP;      /* PrintScreen → COPY(STOP) — печать экрана */
    case 0x47: return KBD_DEAD;      /* ScrollLock → DEAD (не используется MSX) */
    case 0x48: return KBD_STOP;      /* Pause/Break → STOP */
    case 0x49: return KBD_INSERT;
    case 0x4A: return KBD_HOME;
    case 0x4B: return KBD_SELECT;    /* PageUp → SELECT */
    case 0x4C: return KBD_DELETE;
    case 0x4D: return KBD_STOP;      /* End → STOP */
    case 0x4E: return KBD_INSERT;    /* PageDown → INSERT */
    case 0x4F: return KBD_RIGHT; case 0x50: return KBD_LEFT;
    case 0x51: return KBD_DOWN;  case 0x52: return KBD_UP;
    /* ---- Keypad (стандарт USB: 0x53 NumLock, 0x54 '/', ... 0x59 '1'...) ---- */
    case 0x53: return KBD_DEAD;      /* NumLock — на MSX нет */
    case 0x54: return KBD_NUMDIV;
    case 0x55: return KBD_NUMMUL;
    case 0x56: return KBD_NUMMINUS;
    case 0x57: return KBD_NUMPLUS;
    case 0x58: return KBD_ENTER;     /* Keypad Enter = Enter */
    case 0x59: return KBD_NUMPAD1;
    case 0x5A: return KBD_NUMPAD2;
    case 0x5B: return KBD_NUMPAD3;
    case 0x5C: return KBD_NUMPAD4;
    case 0x5D: return KBD_NUMPAD5;
    case 0x5E: return KBD_NUMPAD6;
    case 0x5F: return KBD_NUMPAD7;
    case 0x60: return KBD_NUMPAD8;
    case 0x61: return KBD_NUMPAD9;
    case 0x62: return KBD_NUMPAD0;
    case 0x63: return KBD_NUMDOT;    /* Keypad . */
    case 0x64: return '\\';          /* ISO Non-US \| (слева от Shift) */
    case 0x65: return KBD_INSERT;    /* App/Context menu */
    case 0x67: return '=';           /* Keypad = */
    case 0x85: return KBD_NUMCOMMA;  /* Keypad , (бразильские) */
    case 0xE0: return KBD_CONTROL; case 0xE4: return KBD_CONTROL;   /* L/R Ctrl  */
    case 0xE1: return KBD_SHIFT;   case 0xE5: return KBD_SHIFT;     /* L/R Shift */
    case 0xE2: return KBD_GRAPH;   case 0xE6: return KBD_GRAPH;     /* L/R Alt → GRAPH */
    case 0xE3: return KBD_SELECT;  case 0xE7: return KBD_SELECT;    /* Win → SELECT */
    default: return -1;
    }
}

// r0.392: RU-индикация для русских MSX-программ.
// На физической «Ямахе» YIS-503II русские буквы напечатаны прямо на
// латинских клавишах (фонетическая раскладка), а русские игры читают
// МАТРИЦУ клавиатуры — отдельного «русского» слоя в эмуляции не требуется:
// сканкоды и так совпадают с железом. Проблема пользователя обычно в том,
// что он не знает раскладку, либо программа ждёт кириллицу через CHGET
// (а западный MSX2.ROM отдаёт латиницу — для полноценного ввода нужна
// советская BIOS-прошивка, это отдельная задача).
// F9 переключает индикатор RU/LAT и показывает таблицу раскладки 2.5 с.
static int g_msx_ru = 0;
static int g_ru_prev = 0;          // фронт F9
static uint32_t g_ru_hint_until = 0;

static void msx_ru_hint_print(void)
{
    printf("MSX: RU=%s — фонетическая раскладка YIS-503II:\n", g_msx_ru ? "ON" : "OFF");
    if (!g_msx_ru) return;
    printf("  Q=`Я' W=`Ш' E=`Е' R=`Р' T=`Т' Y=`Ы' U=`У' I=`И' O=`О' P=`П'\n");
    printf("  A=`А' S=`С' D=`Д' F=`Ф' G=`Г' H=`Х' J=`Й' K=`К' L=`Л'\n");
    printf("  Z=`З' X=`Ь' C=`Ц' V=`В' B=`Б' N=`Н' M=`М'\n");
    printf("  (CHGET-программы вернут ЛАТИНИЦУ: нужна русская BIOS)\n");
}

void msx_run_frame(void) {
    if (!g_loaded) return;

    // fMSX вызывает Joystick() на строке 192 внутри LoopZ80.
    // Клавиатура: обновляем KeyState[] раз в кадр.
    // В libretro.c все клавиши сбрасываются на каждом кадре, потом
    // устанавливаются только зажатые — так же делаем здесь.

    // 1) Сбросить все клавиши ядра (KBD_RES для всех определённых)
    for (int i = 0; i < 137; i++) {
        // KeyState[Keys[i][0]] |= Keys[i][1] — очищаем маску
        KeyState[Keys[i][0]] |= Keys[i][1];
    }

    // 2) Сырые сканкоды USB (обновляет boot-отчёт из USB)
    uint8_t keys[8];
    int n = usb_kbd_get_raw(keys, 8);

    // 3) Модификаторы — из первого байта ТОГО ЖЕ свежего отчёта (r0.207:
    //    раньше mods читались ДО get_raw и были на кадр позади)
    uint8_t mods = usb_kbd_get_mods();
    if (mods & 0x02) { KeyState[6] &= ~0x01; } // LShift
    if (mods & 0x20) { KeyState[6] &= ~0x01; } // RShift
    if (mods & 0x01) { KeyState[6] &= ~0x02; } // LCtrl
    if (mods & 0x10) { KeyState[6] &= ~0x02; } // RCtrl
    if (mods & 0x04) { KeyState[6] &= ~0x04; } // LAlt → GRAPH
    if (mods & 0x40) { KeyState[6] &= ~0x04; } // RAlt → GRAPH

    for (int i = 0; i < n; i++) {
        uint8_t sc = keys[i]; // HID-сканкод (0x04='a', 0x28=Enter, и т.д.)
        int fmsx = hid_to_fmsx(sc);
        if (fmsx >= 0) {
            KeyState[Keys[fmsx][0]] &= ~Keys[fmsx][1];
        }
    }

    /* r0.208: выход по удержанию ESC (~0.9с) — из этого же отчёта */
    {
        int esc = 0;
        for (int i = 0; i < n; i++) if (keys[i] == 0x29) esc = 1;
        uint32_t now = h3_hs_timer_lo_us();
        if (esc) {
            if (!msx_esc_t0) msx_esc_t0 = now;
            else if (now - msx_esc_t0 > 900000u) msx_exit_req = 1;
        } else {
            msx_esc_t0 = 0;
        }
    }

    /* r0.393: F9 (сканкод 0x42) — RU/LAT индикатор (матрица не меняется,
       смена только подсказки: физически русские буквы уже лежат на тех же
       клавишах, как на YIS-503II/III). Старый код ловил 0x44 = F11. */
    {
        int f9 = 0;
        for (int i = 0; i < n; i++) if (keys[i] == 0x42) f9 = 1;
        if (f9 && !g_ru_prev) {
            g_msx_ru = !g_msx_ru;
            msx_ru_hint_print();
            g_ru_hint_until = h3_hs_timer_lo_us() + 2500000u;
        }
        g_ru_prev = f9;
    }

    // 4) Запускаем Z80 до конца кадра. RunZ80 сам переустанавливает
//    CPU.ICount через LoopZ80 (IPeriod) и выходит по INT_QUIT,
//    когда LoopZ80 доходит до строки 192 (ExitNow=1).
    // r0.402: сторож зависания BIOS — если кадр крутится >1 с, печатаем
    // точку остановки Z80 (PC) и состояние видео, чтобы по UART было видно,
    // на чём виснет (напр. этап записи видеопамяти у русифицированного BIOS).
    {
        uint32_t t0 = h3_hs_timer_lo_us();
        uint16_t pc_end = RunZ80(&CPU);
        uint32_t el = h3_hs_timer_lo_us() - t0;
        static uint8_t s_last_mode = 0xFF;
        static uint8_t s_hang_logged = 0;
        if (el > 990000u) {
            // r1786: один раз за непрерывное зависание (иначе печать каждый кадр).
            if (!s_hang_logged) {
                printf("MSX: HANG pc=%04X sp=%04X ScrMode=%d W=%u H=%u el=%ums\n",
                       (unsigned)pc_end, (unsigned)CPU.SP.W, (unsigned)ScrMode,
                       (unsigned)image_buffer_width, (unsigned)image_buffer_height,
                       (unsigned)(el / 1000));
                s_hang_logged = 1;
            }
            g_ru_hint_until = 0;   // не рисовать OSD поверх диагностики
        } else {
            s_hang_logged = 0;
        }
        if (ScrMode != s_last_mode) {
            s_last_mode = ScrMode;
            printf("MSX: ScrMode=%d W=%u H=%u\n", (unsigned)ScrMode,
                   (unsigned)image_buffer_width, (unsigned)image_buffer_height);
        }
    }

    // PutImage вызывается внутри LoopZ80 на VBlank (когда UCount>=100).
    // После возврата кадр готов к копированию в EMU_FB.
    // r735: рендер звука — как в эталоне fmsx-libretro (libretro.c: retro_run
    // вызывает RenderAndPlayAudio() после RunZ80). Без этого PSG/OPLL (NukeYKT)
    // синтезируются, но сэмплы в WriteAudio не попадают — звук MSX молчит.
    RenderAndPlayAudio(SND_RATE / 50);   // PAL 50 Гц: ~960 сэмплов/кадр
}

void msx_stop(void) {
    if (g_loaded) {
        TrashMSX();
        g_loaded = 0;
    }
}

// ---- точка входа из emu.c ----
void emu_run_msx(const uint8_t* rom, uint32_t size, const char* rom_name) {
    emu_prepare();
    emulog_begin("MSX");
    emulog_field("MSX", "rom", "%s, %u B", rom_name ? rom_name : "?", (unsigned)size);
    snd_manifest("msx", "psg ay8910 scc");
    memset(image_buffer, 0, sizeof(image_buffer));   // свой кадр-буфер не чистится emu_prepare
    if (!msx_init_game(rom, size)) {
        printf("MSX: init failed\n");
        emulog_field("MSX", "init", "FAILED");
        emulog_end("MSX");
        emu_audio_stop();   /* r1278: emu_prepare уже включил кольцо/замер */
        return;
    }
    emulog_field("MSX", "machine", "model=%d PAL", g_msx_model);
    emulog_field("MSX", "init", "OK");
    emu_set_border_color(0x00000000);
    // r1521: сброс флага аппаратного скейлера ПРИ КАЖДОМ входе (урок r1496):
    // static переживает сессию, без сброса повторный запуск = чёрный экран.
    g_msx_hw_scaler_active = 0;
    g_msx_gsu_w = 0;
    g_msx_gsu_h = 0;
    /* r0.210: MSX у нас PAL (YIS-503II, 50 Гц). emu_throttle гнал 60 Гц →
     * гость шёл 1.2× и «рывками» (смена кадров 50↔60). Держим 50 Гц. */
    uint16_t saved_period = emu_period_us;
    emu_period_us = 20000;
    emu_throttle_reset();
    emu_esc_hold_reset();
    /* r0.407: «прогрев» — первые ~3 с после входа гоняем НА ПОЛНОЙ скорости
     * без throttle: BIOS YIS-503III в SCREEN 6 гоняет тест видеопамяти
     * (в fMSX VRAM-доступ идёт по сканлайнам — на 50 Гц это растягивалось
     * на десятки секунд с «рваным» экраном; на железе всё проскакивает
     * за секунды). После прогрева — обычные 50 Гц. */
    uint32_t msx_start = h3_hs_timer_lo_us();
    emu_disk_register(&g_ops_msx);   /* r1369: F12 hot-swap дискеты */
    for (;;) {
        emu_disk_poll();   /* r1369: F12 — до msx_run_frame, иначе уйдёт в Z80 */
        msx_run_frame();
        if ((int32_t)(h3_hs_timer_lo_us() - msx_start) >= 3000000)
            emu_throttle();
        int vw = (int)image_buffer_width;
        if (vw > EMU_W) vw = EMU_W;
        int vh = (int)image_buffer_height;
        // r1521: msx_render_frame вызывается БЕЗУСЛОВНО каждый кадр (эталон
        // r1519) — именно он при первом кадре настраивает DE2 GSU.
        msx_render_frame(vw > 0 ? vw : 256, vh > 0 ? vh : 212);
        // r1521-fallback: программный путь — только пока GSU не активирован.
        if (!g_msx_hw_scaler_active)
            emu_scale(vw > 0 ? vw : 256, vh > 0 ? vh : 212);
        fb_flush();
        // r0.392: OSD-подсказка раскладки после F9 (2.5 с) поверх кадра.
        if ((int32_t)(h3_hs_timer_lo_us() - g_ru_hint_until) < 0 && g_msx_ru) {
            fb_puts_s(30, 30, "RU: Q=YA W=SH E=E R=R T=T Y=YI U=U I=I O=O P=P", 1, 0x00FFAA00);
            fb_puts_s(30, 50, "   A=A S=S D=D F=F G=G H=H J=Y K=K L=L :=ZH '=E /=B", 1, 0x00FFAA00);
            fb_puts_s(30, 70, "   Z=Z X=Y Y=Y C=C V=V B=B N=N M=M ?=YU .=YO", 1, 0x00FFAA00);
            fb_flush();
        }
        if (emu_esc_hold() || msx_exit_req) goto exit;  // r0.208: ESC-hold из отчёта ядра
    }
exit:
    emu_period_us = saved_period;   // r0.210: вернуть общий период
    msx_stop();
    /* r1521: вернуть DE2 слой на буфер меню (иначе экран держит последний
       кадр MSX и меню не видно) + бордюр обратно чёрный, как у 32X r1493.
       ВАЖНО: до fb_clear — иначе DE2 продолжит читать освобождённый
       msx_rgb32 (мусор на меню после выхода). */
    {
        extern void h3_de2_ui_restore(void);
        extern void h3_de2_set_bkcolor(uint32_t argb);

        h3_de2_ui_restore();
        h3_de2_set_bkcolor(0xFF000000u);
    }
    emu_audio_stop();   /* r1278: сброс кольца и честный AUDIO-END на выходе */
    fb_clear(); fb_flush();
    emulog_end("MSX");
}