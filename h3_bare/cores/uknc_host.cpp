// uknc_host.cpp — Электроника МС-0511 (УКНЦ) host for H3 bare-metal.
//
// Ядро: h3_bare/cores/uknc/emubase (порт UKNCBTL, LGPLv3, исходник
// ukncbtl-wasm). ROM монитора вшит (uknc_rom.h), дискета — .dsk 800 КБ,
// загружается браузером в ROM_BUF и отдаётся ядру как RAM-образ.
//
// Видео: кадр 640×288 (3 битплана, 16 цветов) -> 320×240 RGB565 в EMU_FB.
// Ввод: USB-клавиатура (HID -> PC scan -> UKNC scan, LAT-раскладка).
// Звук: пока не выведен (DoSound без callback); добавка — отдельным шагом.

#include "stdafx.h"
#include "emubase/Emubase.h"
#include "uknc_rom.h"
#include "uknc_sysdisk.h"

extern "C" {
#include "emu.h"
#include "emulog.h"
#include "usb_kbd.h"
#include "fb_text.h"
#include "h3_hs_timer.h"
}

#define EMU_FB_ADDR 0x5F800000u
#define EMU_FB      ((uint16_t*)EMU_FB_ADDR)
#define EMU_W       320
#define EMU_H       240

// r1881: полный кадр 640×288 (3 битплана). Раньше брались только чётные
// столбцы 640→320, из-за чего шрифт «выпадал» по атомам на 2 пикселя.
// Рендер идёт в .rgb_hi (0x53000000) — там же кадровые буферы систем,
// чтобы не отнимать место у .bss и пула FBNeo.
#define UKNC_W         640
#define UKNC_H         288

static CMotherboard* g_board = 0;
static uint8_t s_rom[32768];
static uint16_t s_pal[16];
static uint16_t s_fb640[UKNC_W * UKNC_H]
    __attribute__((section(".rgb_hi"), aligned(4)));

// ---- палитра UKNC (RGB888 -> RGB565) ----
static void uknc_pal_init(void)
{
    static const uint32_t rgb[16] = {
        0x000000, 0x800000, 0x008000, 0x808000,
        0x000080, 0x800080, 0x008080, 0x808080,
        0x000000, 0xFF0000, 0x00FF00, 0xFFFF00,
        0x0000FF, 0xFF00FF, 0x00FFFF, 0xFFFFFF,
    };
    for (int i = 0; i < 16; i++) {
        uint32_t c = rgb[i];
        s_pal[i] = (uint16_t)(((c >> 19) & 0x1F) << 11 |
                              ((c >> 10) & 0x3F) << 5 |
                              ((c >> 3) & 0x1F));
    }
}

// ---- рендер кадра: 640×288 RGB565 в .rgb_hi ----
// Логика тегов/битпланов взята из ukncbtl-wasm Emulator.cpp. Кадр
// раскладывается в полные 640×288 без прореживания: масштаб до 800×600
// (4:3) делает emu_scale_rgb565_src_aspect.
static void uknc_render(void)
{
    if (!g_board) return;

    uint8_t cursorYRGB = 0;
    bool okCursorType = false;
    uint8_t cursorPos = 128;
    bool cursorOn = false;
    uint8_t cursorAddress = 0;
    uint16_t address = 0000270;
    bool okTagSize = false;
    bool okTagType = false;
    int scale = 1;
    uint32_t palette = 0;
    uint16_t palettecurrent[8];
    memset(palettecurrent, 0, sizeof(palettecurrent));

    for (int yy = 0; yy < 307; yy++) {
        if (okTagSize) {
            uint16_t tag1 = g_board->GetRAMWord(0, address);
            address += 2;
            uint16_t tag2 = g_board->GetRAMWord(0, address);
            address += 2;

            if (okTagType) {
                palette = ((uint32_t)tag1) | ((uint32_t)tag2 << 16);
            } else {
                scale = (tag2 >> 4) & 3;
                cursorYRGB = (uint8_t)(tag1 & 15);
                okCursorType = ((tag1 & 16) != 0);
                cursorPos = (uint8_t)(((tag1 >> 8) >> scale) & 0x7f);
                cursorAddress = (uint8_t)((tag1 >> 5) & 7);
                scale = 1 << scale;
            }
            for (uint8_t c = 0; c < 8; c++) {
                uint8_t valueYRGB = (uint8_t)(palette >> (c << 2)) & 15;
                palettecurrent[c] = s_pal[valueYRGB];
            }
        }

        uint16_t addressBits = g_board->GetRAMWord(0, address);
        address += 2;

        uint16_t tagB = g_board->GetRAMWord(0, address);
        okTagSize = (tagB & 2) != 0;
        if (okTagSize) {
            address = tagB & ~7;
            okTagType = (tagB & 4) != 0;
        } else {
            address = tagB & ~3;
        }
        if ((tagB & 1) != 0)
            cursorOn = !cursorOn;

        if (yy < 19)
            continue;

        int xr = 640;
        int pos = 0;
        uint16_t* pBits = s_fb640 + (yy - 19) * UKNC_W;
        for (;;) {
            uint8_t src0 = g_board->GetRAMByte(0, addressBits);
            uint8_t src1 = g_board->GetRAMByte(1, addressBits);
            uint8_t src2 = g_board->GetRAMByte(2, addressBits);
            int bit = 0;
            for (;;) {
                uint16_t valueRGB;
                if (cursorOn && (pos == cursorPos) &&
                    (!okCursorType || (okCursorType && bit == cursorAddress)))
                    valueRGB = s_pal[cursorYRGB];
                else {
                    uint8_t value012 = (uint8_t)((src0 & 1) | ((src1 & 1) << 1) | ((src2 & 1) << 2));
                    valueRGB = palettecurrent[value012];
                }
                int x0 = 640 - xr;
                for (int s = 0; s < scale; s++) {
                    int x = x0 + s;
                    if (x >= 0 && x < UKNC_W) pBits[x] = valueRGB;
                }
                xr -= scale;
                if (bit == 7) break;
                bit++;
                src0 >>= 1;
                src1 >>= 1;
                src2 >>= 1;
            }
            if (xr <= 0) break;
            addressBits++;
            pos++;
        }
    }
}

// ---- ввод: HID -> Windows VK -> UKNC scan (LAT) ----
// Таблица k_pc2uknc взята из UKNCBTL ScreenView.cpp и индексируется
// виртуальными кодами (GetKeyboardState), а не PS/2 scan-кодами.
static uint8_t hid_to_vk(uint8_t h)
{
    if (h >= 0x04 && h <= 0x1D) return (uint8_t)('A' + (h - 0x04));
    if (h >= 0x1E && h <= 0x27) {
        int d = h - 0x1E;
        return (uint8_t)(d < 9 ? ('1' + d) : '0');
    }
    if (h >= 0x3A && h <= 0x45) return (uint8_t)(0x70 + (h - 0x3A)); // F1..F12
    if (h >= 0x59 && h <= 0x61) return (uint8_t)(0x61 + (h - 0x59)); // KP1..KP9
    switch (h) {
    case 0x28: return 0x0D;  case 0x29: return 0x1B;  case 0x2A: return 0x08;
    case 0x2B: return 0x09;  case 0x2C: return 0x20;
    case 0x2D: return 0xBD;  case 0x2E: return 0xBB;  case 0x2F: return 0xDB;
    case 0x30: return 0xDD;  case 0x31: return 0xDC;  case 0x33: return 0xBA;
    case 0x34: return 0xDE;  case 0x35: return 0xC0;  case 0x36: return 0xBC;
    case 0x37: return 0xBE;  case 0x38: return 0xBF;  case 0x39: return 0x14;
    case 0x49: return 0x2D;  case 0x4A: return 0x24;  case 0x4B: return 0x21;
    case 0x4C: return 0x2E;  case 0x4D: return 0x23;  case 0x4E: return 0x22;
    case 0x4F: return 0x27;  case 0x50: return 0x25;  case 0x51: return 0x28;
    case 0x52: return 0x26;
    case 0x54: return 0x6F;  case 0x55: return 0x6A;  case 0x56: return 0x6D;
    case 0x57: return 0x6B;  case 0x62: return 0x60;  case 0x63: return 0x6E;
    default: return 0;
    }
}

static const uint16_t k_pc2uknc[256] = {
    0000,0000,0000,0000,0000,0000,0000,0000,0132,0026,0000,0000,0000,0153,0166,0000,
    0105,0000,0000,0000,0107,0000,0000,0000,0000,0000,0000,0006,0000,0000,0000,0000,
    0113,0004,0151,0152,0155,0116,0154,0133,0134,0000,0000,0000,0000,0171,0172,0000,
    0176,0030,0031,0032,0013,0034,0035,0016,0017,0177,0000,0000,0000,0000,0000,0000,
    0000,0072,0076,0050,0057,0033,0047,0055,0156,0073,0027,0052,0056,0112,0054,0075,
    0053,0067,0074,0111,0114,0051,0137,0071,0115,0070,0157,0000,0000,0106,0000,0000,
    0126,0127,0147,0167,0130,0150,0170,0125,0145,0165,0025,0000,0000,0005,0146,0131,
    0010,0011,0012,0014,0015,0172,0152,0151,0171,0000,0004,0155,0000,0000,0000,0000,
    0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,
    0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,
    0000,0000,0046,0066,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,
    0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0174,0110,0117,0175,0135,0173,
    0007,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,
    0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0036,0136,0037,0077,0000,
    0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,
    0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,0000,
};

static uint8_t s_prev_keys[8];
static int     s_prev_n = 0;
static int     s_prev_shift, s_prev_alt, s_prev_lctrl, s_prev_rctrl;

static int key_in(const uint8_t* keys, int n, uint8_t k)
{
    for (int i = 0; i < n; i++) if (keys[i] == k) return 1;
    return 0;
}

static void uknc_input(void)
{
    if (!g_board) return;

    uint8_t keys[8];
    int n = usb_kbd_get_raw(keys, 8);
    if (n < 0) n = 0;

    for (int i = 0; i < s_prev_n; i++) {
        uint8_t k = s_prev_keys[i];
        if (k && !key_in(keys, n, k)) {
            uint8_t vk = hid_to_vk(k);
            if (vk) {
                uint16_t sc = k_pc2uknc[vk];
                if (sc) g_board->KeyboardEvent((uint8_t)sc, false);
            }
        }
    }
    for (int i = 0; i < n; i++) {
        uint8_t k = keys[i];
        if (k && !key_in(s_prev_keys, s_prev_n, k)) {
            uint8_t vk = hid_to_vk(k);
            if (vk) {
                uint16_t sc = k_pc2uknc[vk];
                if (sc) g_board->KeyboardEvent((uint8_t)sc, true);
            }
        }
    }

    // Модификаторы HID хранятся отдельным байтом, не в списке ключей.
    uint8_t mods = usb_kbd_get_mods();
    int sh = (mods & 0x22) != 0;   // LSHIFT | RSHIFT
    int al = (mods & 0x44) != 0;   // LALT | RALT
    int lc = (mods & 0x01) != 0;
    int rc = (mods & 0x10) != 0;
    if (sh != s_prev_shift) { uint16_t sc = k_pc2uknc[0x10]; if (sc) g_board->KeyboardEvent((uint8_t)sc, sh); s_prev_shift = sh; }
    if (al != s_prev_alt)   { uint16_t sc = k_pc2uknc[0x12]; if (sc) g_board->KeyboardEvent((uint8_t)sc, al); s_prev_alt = al; }
    if (lc != s_prev_lctrl) { uint16_t sc = k_pc2uknc[0xA2]; if (sc) g_board->KeyboardEvent((uint8_t)sc, lc); s_prev_lctrl = lc; }
    if (rc != s_prev_rctrl) { uint16_t sc = k_pc2uknc[0xA3]; if (sc) g_board->KeyboardEvent((uint8_t)sc, rc); s_prev_rctrl = rc; }

    s_prev_n = n;
    memset(s_prev_keys, 0, sizeof(s_prev_keys));
    for (int i = 0; i < n; i++) s_prev_keys[i] = keys[i];
}

// ---- проверка загрузочности образа ----
// r1885: одной сигнатуры «No boot» мало — у несистемных образов бывают другие
// заглушки (после них БПО уходит в «СТОП 000004/000000 @»). Поэтому, кроме
// NOP в нулевом блоке и отсутствия заглушки, проверяем каталог RT-11 на
// наличие системного монитора (RT11*.SYS / FMON*.SYS / ADOS*.SYS).
static uint16_t uknc_rd16(const uint8_t* p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static void uknc_r50_dec(uint16_t w0, uint16_t w1, uint16_t w2, char out[10])
{
    uint16_t w[3] = { w0, w1, w2 };
    for (int i = 0; i < 9; i++) {
        uint16_t v = w[i / 3];
        int ord = 2 - (i % 3);
        for (int k = 0; k < ord; k++) v /= 40;
        v %= 40;
        char c = ' ';
        if (v >= 1 && v <= 26) c = (char)('A' + v - 1);
        else if (v == 27) c = '$';
        else if (v == 28) c = '.';
        else if (v >= 30 && v <= 39) c = (char)('0' + v - 30);
        out[i] = c;
    }
    out[9] = 0;
}

static bool uknc_rt11_has_monitor(const uint8_t* img, uint32_t size)
{
    if (size < 4096) return false;
    uint32_t first = img[512 + 0724];      // первый блок каталога (обычно 6)
    if (first == 0) first = 6;
    if (first < 2 || first > 10) return false;
    uint32_t block = first;
    for (int seg = 0; seg < 31 && block; seg++) {
        uint32_t off = block * 512u;
        if (off + 1024u > size) return false;
        uint16_t w[512];
        for (int i = 0; i < 512; i++) w[i] = uknc_rd16(img + off + i * 2);
        uint16_t count = w[0];
        uint16_t next = w[1];
        uint16_t extra = w[3];
        uint16_t ew = (uint16_t)(7 + (extra + 1) / 2);
        if (ew < 7 || ew > 64) return false;
        int entries = (512 - 5) / (int)ew;
        for (int e = 0; e < entries; e++) {
            const uint16_t* ent = &w[5 + e * ew];
            uint16_t st = ent[0];
            if (st == 2048) break;                  // ENDMARK
            if (st == 512 || st == 256) continue;   // EMPTY / TENTATIVE
            if ((st & 1024) == 0) continue;         // PERM
            char nm[10];
            uknc_r50_dec(ent[1], ent[2], ent[3], nm);
            if (memcmp(nm + 6, "SYS", 3) != 0) continue;
            if (memcmp(nm, "RT11", 4) == 0 || memcmp(nm, "FMON", 4) == 0 ||
                memcmp(nm, "ADOS", 4) == 0)
                return true;
        }
        if (next == 0) break;
        if (count == 0 || count > 31) return false;
        block = first + (uint32_t)(next - 1) * 2u;
    }
    return false;
}

static bool uknc_disk_bootable(const uint8_t* img, uint32_t size)
{
    if (!img || size < 4096) return false;
    if (img[0] != 0xA0 || img[1] != 0x00) return false;  // БПО ждёт NOP
    static const char kNoBoot[] = "No boot";
    for (uint32_t i = 0; i + sizeof(kNoBoot) - 1 <= 512; i++) {
        if (memcmp(img + i, kNoBoot, sizeof(kNoBoot) - 1) == 0) return false;
    }
    return uknc_rt11_has_monitor(img, size);
}

extern "C" void emu_run_uknc(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    emu_prepare();
    emulog_begin("UKNC");
    emulog_field("UKNC", "rom", "%s, %u B", (rom && size) ? (rom_name ? rom_name : "?") : "monitor ROM", (unsigned)size);
    emu_set_period_us(40000);   // 25 Гц (SystemFrame = 20000 тиков × 2 мкс)
    snd_manifest("uknc", "silent");
    emu_set_border_color(0x00000000);

    CProcessor::Init();
    g_board = new CMotherboard();
    if (!g_board) {
        printf("UKNC: board alloc failed\n");
        CProcessor::Done();
        emu_audio_stop();
        emulog_end("UKNC");
        return;
    }

    memset(s_rom, 0, sizeof(s_rom));
    memcpy(s_rom, uknc_rom, (size_t)uknc_rom_length > sizeof(s_rom) ? sizeof(s_rom) : (size_t)uknc_rom_length);
    g_board->LoadROM(s_rom);
    g_board->Reset();

    if (rom && size) {
        // Образ диска уже прочитан браузером в ROM_BUF; ядро пишет в него
        // только при сохранении, поэтому readOnly = false.
        if (uknc_disk_bootable(rom, size)) {
            g_board->AttachFloppyImageBuffer(0, (uint8_t*)rom, size, false);
            g_board->Reset();
            printf("UKNC: disk %s (boot), %u B\n", rom_name ? rom_name : "?", (unsigned)size);
        } else {
            // r1884: несистемный образ — грузим вшитый RT-11 с MZ0, выбор
            // пользователя вешаем вторым диском (MZ1, в RT-11 это B:).
            // Системный диск только читаем, поэтому readOnly = true; в
            // STARTS.COM добавлена команда «DIR B:» — каталог образа виден
            // сразу после загрузки.
            g_board->AttachFloppyImageBuffer(0, (uint8_t*)kSysDisk, (uint32_t)kSysDiskBytes, true);
            g_board->AttachFloppyImageBuffer(1, (uint8_t*)rom, size, false);
            g_board->Reset();
            printf("UKNC: disk %s (data -> MZ1/B), %u B; boot embedded RT-11\n",
                   rom_name ? rom_name : "?", (unsigned)size);
        }
    } else {
        printf("UKNC: no disk, monitor ROM only\n");
    }

    uknc_pal_init();
    memset(s_prev_keys, 0, sizeof(s_prev_keys));
    s_prev_n = 0;
    s_prev_shift = s_prev_alt = s_prev_lctrl = s_prev_rctrl = 0;
    emu_throttle_reset();
    emu_esc_hold_reset();

    int frame = 0;
    for (;;) {
        uknc_input();
        // r1883: автовыбор пункта меню «Базовое ПО» (UKNCBTL /boot):
        // в 2 с (кадр 106) нажимаем '1' (диск), затем Enter на кадре 116.
        if (rom && size) {
            if (frame == 106) g_board->KeyboardEvent(0030, true);   // '1'
            else if (frame == 110) g_board->KeyboardEvent(0030, false);
            else if (frame == 116) g_board->KeyboardEvent(0153, true);  // Enter
            else if (frame == 120) g_board->KeyboardEvent(0153, false);
        }
        g_board->SystemFrame();
        if (frame == 0) printf("UKNC: frame0 after cpu PC=%04X PSW=%04X stop=%d halt=%d PPU=%04X\n",
                               (unsigned)g_board->GetCPU()->GetPC(),
                               (unsigned)g_board->GetCPU()->GetPSW(),
                               (int)g_board->GetCPU()->IsStopped(),
                               (int)g_board->GetCPU()->GetHALT(),
                               (unsigned)g_board->GetPPU()->GetPC());
        uknc_render();
        if (frame == 0) {
            int nz = 0;
            for (int i = 0; i < UKNC_W * UKNC_H; i++)
                if (s_fb640[i]) nz++;
            printf("UKNC: frame0 PC=%04X PPU=%04X fb_nz=%d\n",
                   (unsigned)g_board->GetCPU()->GetPC(),
                   (unsigned)g_board->GetPPU()->GetPC(), nz);
        }
        frame++;
        if (frame == 2) printf("UKNC: frame2 fb_nz_ok\n");
        if (frame == 100) {
            int nz = 0;
            for (int i = 0; i < UKNC_W * UKNC_H; i++)
                if (s_fb640[i]) nz++;
            printf("UKNC: frame100 PC=%04X PSW=%04X stop=%d halt=%d PPU=%04X pstop=%d fb_nz=%d\n",
                   (unsigned)g_board->GetCPU()->GetPC(),
                   (unsigned)g_board->GetCPU()->GetPSW(),
                   (int)g_board->GetCPU()->IsStopped(),
                   (int)g_board->GetCPU()->GetHALT(),
                   (unsigned)g_board->GetPPU()->GetPC(),
                   (int)g_board->GetPPU()->IsStopped(), nz);
        }
        emu_scale_rgb565_src_aspect(s_fb640, UKNC_W, UKNC_H, UKNC_W, 4, 3);
        fb_flush();
        emu_throttle();
        if (emu_esc_hold()) break;
    }

    delete g_board;
    g_board = 0;
    CProcessor::Done();
    emu_audio_stop();
    fb_clear(); fb_flush();
    emulog_end("UKNC");
}

// ---- заглушки отладочного вывода ядра ----
void DebugPrint(LPCTSTR) {}
void DebugPrintFormat(LPCTSTR, ...) {}
void DebugLogClear() {}
void DebugLogCloseFile() {}
void DebugLog(LPCTSTR) {}
void DebugLogFormat(LPCTSTR, ...) {}
