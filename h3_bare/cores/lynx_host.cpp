// lynx_host.cpp — host-слой Atari Lynx (Handy) для H3 bare-metal.
#include <stdint.h>
#include <string.h>

extern "C" {
#include "uart.h"
#include "usb_kbd.h"
#include "sega_pad.h"
#include "btn_pad.h"
#include "remap.h"
#include "cheatdb.h"
#include "i2s.h"
}

#define EMU_FB ((uint16_t*)0x5F800000)
#define LYNX_W 160
#define LYNX_H 102
#define EMU_W  320
#define EMU_H  240

extern "C" int printf(const char* fmt, ...);

extern "C" void led_set(int on);

#include "lynx/system.h"
#include "lynx/lynxdef.h"

static CSystem* g_lynx = NULL;
static uint16_t lynx_fb[LYNX_W * LYNX_H]; // наш буфер 160x102 RGB565
static volatile int lynx_frame_ready = 0;  // 1 = кадр отрисован (ставит display_callback)
static uint32_t g_lynx_pairs = 800;        // r511: сэмплов (пар) за последний кадр
// r956: статистика звука копится в кадре БЕЗ печати (printf блокирует UART и
// сам портит поток). Сводка выводится один раз при выходе из игры.
static uint32_t g_lynx_aud_min = 0xFFFFFFFFu, g_lynx_aud_max = 0;
static uint32_t g_lynx_aud_sum = 0, g_lynx_aud_n = 0;

// r1497: DE2 корректно читает 32-битные кадры (PXT), а 16-битные (RGB565)
// — шахматит (проверено на 32X/GBA: битый DE2-16бит, CPU-копия чистая).
// Lynx рендерит 160x102 RGB565 в lynx_fb; в lynx_render_frame кадр
// конвертируется в XRGB8888-буфер и отдаётся DE2 GSU (×5 целый, 800×510 —
// та же геометрия, что у программного emu_scale_int(160,102)). Буфер
// упакован 160×102 (строки по 160 слов) — DE2 PITCH = INSIZE (урок r1495).
static uint32_t lynx_rgb32[LYNX_W * LYNX_H] __attribute__((aligned(4), section(".noinit_fbn")));
// r1497: активен ли аппаратный DE2 GSU (для emu.c — пропустить emu_scale_int).
// file-static — переживает сессии, сбрасывается в lynx_init_game (урок r1496).
static int g_hw_scaler_active = 0;

extern "C" uint32_t lynx_last_pairs(void) { return g_lynx_pairs; }
static ULONG g_lynx_next_cycle = 0;   // r516: стaтик, сбрасывается в lynx_init_game

// r1409: выгрузка ядра при выходе из игры. Раньше CSystem* g_lynx переживал
// сессию, а следующая emu_prepare() сбрасывала bump-пул (gb_heap_reset): на
// повторном входе delete g_lynx (lynx_init_game) шёл по переиспользованной
// памяти (vtable-мусор) → data abort 0x00369E9D сразу после «[lynx] header».
// Объект обязан удаляться ЗДЕСЬ, пока память пула ещё валидна (до сброса).
extern "C" void lynx_shutdown(void) {
    if (g_lynx) {
        delete g_lynx;
        g_lynx = NULL;
    }
    g_lynx_next_cycle = 0;
}

// Callback — вызывается Mikie в конце каждого кадра
static UBYTE* display_callback(ULONG objref) {
    (void)objref;
    lynx_frame_ready = 1;
    return (UBYTE*)lynx_fb;
}

// Ввод: USB-клавиатура + Sega-геймпад -> Lynx кнопки (susie.h:
// BUTTON_UP=0x40, BUTTON_DOWN=0x80, BUTTON_LEFT=0x10, BUTTON_RIGHT=0x20)
// Sega-геймпад: A->A B->B X->Option1 Y->Option2, Start = Pause (корпусная).
// r155: пауза на Start, а НЕ на Mode (было Mode->Pause, Start не использовался).
static ULONG lynx_buttons_from_kbd(void) {
    uint8_t keys[6];
    int n = usb_kbd_get_raw(keys, 6);
    ULONG b = 0;

    uint16_t sp = pad_scan_combined();
    if (sp & 0x0001) b |= 0x40;   // Up    = BUTTON_UP
    if (sp & 0x0002) b |= 0x80;   // Down  = BUTTON_DOWN
    if (sp & 0x0004) b |= 0x10;   // Left  = BUTTON_LEFT
    if (sp & 0x0008) b |= 0x20;   // Right = BUTTON_RIGHT
    if (sp & 0x0010) b |= 0x01;   // Sega A = A
    if (sp & 0x0020) b |= 0x02;   // Sega B = B
    if (sp & 0x0100) b |= 0x08;   // Sega X = Option 1
    if (sp & 0x0200) b |= 0x04;   // Sega Y = Option 2
    if (sp & 0x0080) b |= 0x0100; // Sega Start = Pause (корпусная кнопка Lynx)

    // Клавиатура -> Lynx (ремап через Settings → Keyboard remap).
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_UP, keys, n))    b |= 0x40;   // BUTTON_UP
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_DOWN, keys, n))  b |= 0x80;   // BUTTON_DOWN
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_LEFT, keys, n))  b |= 0x10;   // BUTTON_LEFT
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_RIGHT, keys, n)) b |= 0x20;   // BUTTON_RIGHT
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_A, keys, n))     b |= 0x01;   // BUTTON_A
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_B, keys, n))     b |= 0x02;   // BUTTON_B
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_OPT1, keys, n))  b |= 0x08;   // BUTTON_OPT1
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_OPT2, keys, n))  b |= 0x04;   // BUTTON_OPT2
    if (remap_kbd_pressed(REMAP_PLAT_LYNX, BTN_PAUSE, keys, n)) b |= 0x0100; // BUTTON_PAUSE
    return b;
}

extern "C" int lynx_init_game(const uint8_t* rom, uint32_t size) {
    if (!rom || size == 0) { printf("[lynx] no ROM data\n"); return 0; }
    if (size < 64) { printf("[lynx] ROM too small (%u)\n", (unsigned)size); return 0; }

    i2s_dc_shift_set(6);   // r943: дефолт 10 (~7.5 Гц) — без среза нижней середины (r941-регрессия)
    // r944: target кольца адаптивный (emu_throttle) — не ставим тут.
    // r1497: сброс флага аппаратного скейлера ПРИ КАЖДОМ входе (урок r1496):
    // static переживает сессию, без сброса повторный запуск = чёрный экран.
    g_hw_scaler_active = 0;

    if (memcmp(rom, "LYNX", 4) != 0) {
        printf("[lynx] no LYNX header (headerless ROM), size=%u\n", (unsigned)size);
    } else {
        printf("[lynx] LYNX header ver=%u\n", (unsigned)rom[14]);
    }

    extern void gb_heap_reset(void);
    // r904 (Lx2): удаляем прежний объект ядра до сброса bump-пула, иначе
    // gb_heap_reset() затирает память старого CSystem, а g_lynx остаётся
    // висячим; при отказе нового `new` g_lynx_run/render (guard «!g_lynx» на
    // 130/203) пошли бы по мусору пула.
    if (g_lynx) {
        delete g_lynx;
        g_lynx = NULL;
    }
    gb_heap_reset();
    memset(lynx_fb, 0, sizeof(lynx_fb));   // свой кадр-буфер не чистится emu_prepare

    g_lynx = new CSystem(NULL, rom, size, NULL, false, NULL);
    if (!g_lynx) { printf("[lynx] new CSystem failed\n"); return 0; }

    // r516: счётчик кадрового цикла — НЕЛЬЗЯ нести между играми (иначе target
    // уходит вперёд от прошлой сессии и следующий запуск упирается в safety).
    g_lynx_next_cycle = 0;
    // r956: статистика звука — с чистого листа на каждую игру.
    g_lynx_aud_min = 0xFFFFFFFFu;
    g_lynx_aud_max = 0;
    g_lynx_aud_sum = 0;
    g_lynx_aud_n = 0;

    // r507: звук. gAudioEnabled в Handy по умолчанию FALSE — без TRUE
    // Mikie::Update НЕ обновляет аудио-подсистему (mikie.cpp:3224) и
    // blip остаётся пустым. В оригинале libretro выставляется в retro_load_game.
    gAudioEnabled = TRUE;

    if (!g_lynx->mMikie) {
        printf("[lynx] mMikie is NULL, cartridge init failed\n");
        delete g_lynx; g_lynx = NULL;
        return 0;
    }

    g_lynx->DisplaySetAttributes(
        MIKIE_NO_ROTATE,
        MIKIE_PIXEL_FORMAT_16BPP_565,
        LYNX_W * 2,
        display_callback,
        0
    );

    printf("[lynx] cart: '%s' by '%s' mask=%u/%u EEPROM=%d rot=%d\n",
           g_lynx->mCart->CartGetName(),
           g_lynx->mCart->CartGetManufacturer(),
           (unsigned)g_lynx->mCart->mMaskBank0,
           (unsigned)g_lynx->mCart->mMaskBank1,
           (int)g_lynx->mCart->mEEPROMType,
           (int)g_lynx->mCart->CartGetRotate());
    printf("[lynx] init ok, size=%u\n", (unsigned)size);
    return 1;
}

extern "C" void lynx_run_frame(void) {
    if (!g_lynx) return;

    g_lynx->SetButtonData(lynx_buttons_from_kbd());

    // RAW-читы: пишем байт каждый кадр в RAM Lynx (64K)
    int rc = cheats_raw_count();
    for (int i = 0; i < rc; i++) {
        uint32_t a; uint8_t v, c; int hc;
        if (cheats_raw_get(i, &a, &v, &c, &hc)) {
            a &= 0xFFFF;
            if (!hc || g_lynx->Peek_RAM(a) == c) g_lynx->Poke_RAM(a, v);
        }
    }

    // Гоняем Update() до готовности кадра.
    // r125: мигание alive (PL10) делает CPU1 (led_heartbeat_cpu1).

    // Страховка от "чёрного экрана": если игра не выставила DISPCTL.DMAEnable
    // (Mikie::DisplayRenderLine при этом сразу выходит, буфер пуст) —
    // принудительно включаем бит DMA через регистр DISPCTL (0xfd92).
    // Срабатывает один раз после ~2 секунд пустого буфера; рабочие кадры не трогает.
    {
        static uint32_t blank_frames = 0;
        int any = 0;
        for (int i = 0; i < LYNX_W * LYNX_H; i++)
            if (lynx_fb[i]) { any = 1; break; }
        if (!any) {
            blank_frames++;
            if (blank_frames == 120) {
                g_lynx->mMikie->Poke(0xfd92, 0x01);   // DISPCTL.DMAEnable = 1
                printf("lynx: forcing DISPCTL.DMAEnable\n");
            }
        } else {
            blank_frames = 0;
        }
    }

    // r950 (КОРЕНЬ «дубля/шума» на Lynx): кадр вывода обязан быть РОВНО 1/75 с.
    // Раньше (r645) цикл выходил сразу по display_callback — blip получал за
    // кадр то 174, то 958 сэмплов (стенд-лог r949) вместо 640. Неровные пачки
    // опустошали кольцо (fill=1, under), а пустой TX FIFO аппаратно ПОВТОРЯЕТ
    // последнее слово — это и слышно как дубль/треск. Теперь гоняем ровно
    // HANDY_SYSTEM_FREQ/75 циклов (213333), как эталон libretro-handy:
    // end_frame получает равные интервалы → ровно 640 пар за кадр.
    extern ULONG gSystemCycleCount;
    if (!g_lynx_next_cycle) g_lynx_next_cycle = gSystemCycleCount;
    ULONG target = g_lynx_next_cycle + (HANDY_SYSTEM_FREQ / 75);
    lynx_frame_ready = 0;
    int safety = 0;
    while ((int32_t)(target - gSystemCycleCount) > 0) {
        g_lynx->Update();
        if (++safety > 4000000) {
            // r1786: один раз за сессию — иначе таймаут печатался каждый кадр.
            static int warned = 0;
            if (!warned) { printf("lynx: frame timeout (safety)\n"); warned = 1; }
            break;
        }
    }
    g_lynx_next_cycle = target;

    // Звук (r507): СНАЧАЛА собираем сэмплы кадра — без FetchAudioSamples()
    // AudioEndOfFrame() не вызывается и gAudioBufferPointer остаётся нулём
    // (это и был обрыв в r506: буфер читался до сборки).
    // Формат: gAudioBuffer = стерео int16 (L,R чередуются; blip выдаёт
    // mix_stereo/mix_mono с парами), gAudioBufferPointer = число int16 => пары = /2.
    g_lynx->FetchAudioSamples();
    {
        extern ULONG gAudioBufferPointer;
        ULONG np = gAudioBufferPointer / 2;
        if (np > (HANDY_AUDIO_BUFFER_SIZE / 2) / 2) np = (HANDY_AUDIO_BUFFER_SIZE / 2) / 2;
        g_lynx_pairs = np;   // r511: для синхронизации периода кадра
        const int16_t* p = (const int16_t*)gAudioBuffer;
        // r1326 (A1): блоком вместо цикла push_sample (dsb на пару).
        if (np) i2s_push_block(p, (uint32_t)np);

        // r956: только накопление (без UART в кадре). Печать — в
        // lynx_audio_report() на выходе из игры, когда поток уже остановлен.
        if (np < g_lynx_aud_min) g_lynx_aud_min = (uint32_t)np;
        if (np > g_lynx_aud_max) g_lynx_aud_max = (uint32_t)np;
        g_lynx_aud_sum += (uint32_t)np;
        g_lynx_aud_n++;
    }
}

// r956: сводка звука за сессию. Вызывается на выходе из игры (поток стоит),
// поэтому печать не влияет ни на кольцо, ни на долив.
extern "C" void lynx_audio_report(void) {
    if (!g_lynx_aud_n) return;
    if (i2s_audio_diag())
        printf("LYNX-AUD: pairs min/avg/max=%u/%u/%u frames=%u drop=%u\n",
               (unsigned)g_lynx_aud_min,
               (unsigned)(g_lynx_aud_sum / g_lynx_aud_n),
               (unsigned)g_lynx_aud_max,
               (unsigned)g_lynx_aud_n,
               (unsigned)i2s_drop_cnt());
    g_lynx_aud_min = 0xFFFFFFFFu;
    g_lynx_aud_max = 0;
    g_lynx_aud_sum = 0;
    g_lynx_aud_n = 0;
}

extern "C" int lynx_hw_scaler_active(void) { return g_hw_scaler_active; }

extern "C" void lynx_render_frame(void) {
    if (!g_lynx) return;
    // r1497: аппаратный путь — DE2 GSU растягивает 32-битную копию кадра ×5
    // (160×102 → 800×510, dx=112, dy=45 — та же геометрия, что у программного
    // emu_scale_int(160,102), «не ломать что работает»). Слой настраивается
    // один раз при первом кадре, дальше DE2 читает lynx_rgb32 по DMA; CPU
    // только конвертирует RGB565→XRGB8888 (дёшево, без интерполяции).
    // Fallback — программный emu_scale_int из самого EMU_FB (g_hw_scaler_active=0).
    extern int h3_de2_ui_scaler_rect(uint32_t addr, uint32_t src_w, uint32_t src_h,
                                     uint32_t bpp, uint32_t dx, uint32_t dy,
                                     uint32_t dw, uint32_t dh);
    extern void h3_de2_set_bkcolor(uint32_t argb);
    extern void usb_cache_clean(uint32_t addr, uint32_t size);
    if (!g_hw_scaler_active) {
        // Целый ×5, центрировано (как emu_scale_int: 1024/160=6, 600/102=5 → min=5).
        int dw = LYNX_W * 5, dh = LYNX_H * 5;
        int dx = (1024 - dw) / 2, dy = (600 - dh) / 2;
        if (h3_de2_ui_scaler_rect((uint32_t)(uintptr_t)lynx_rgb32,
                                  LYNX_W, LYNX_H, 32, dx, dy, dw, dh) == 0) {
            g_hw_scaler_active = 1;
            extern void emulog_field(const char* tag, const char* field, const char* fmt, ...);
            emulog_field("Lynx", "scaler", "DE2 GSU 32bpp 160x102->800x510");
        } else {
            extern void emulog_field(const char* tag, const char* field, const char* fmt, ...);
            emulog_field("Lynx", "scaler", "fallback CPU emu_scale_int");
        }
    }
    if (g_hw_scaler_active) {
        // RGB565 -> XRGB8888, упакованно 160×102 (строки по 160 слов):
        // DE2 PITCH = INSIZE (640 Б), читает ровно LYNX_W слов на строку.
        const uint16_t* s = lynx_fb;
        uint32_t* d = lynx_rgb32;
        for (int i = LYNX_W * LYNX_H; i > 0; i--, s++, d++) {
            uint16_t p = *s;
            *d = (uint32_t)(((p >> 11) & 0x1Fu) << 19) |
                 (uint32_t)(((p >> 5)  & 0x3Fu) << 10) |
                 (uint32_t)((p & 0x1Fu) << 3);
        }
        usb_cache_clean((uint32_t)(uintptr_t)lynx_rgb32,
                        (uint32_t)LYNX_W * LYNX_H * 4u);
    }
}