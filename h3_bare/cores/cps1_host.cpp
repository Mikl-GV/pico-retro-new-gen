// cps1_host.c — FinalBurn Neo, CPS-1 (Capcom Play System 1) host for H3 bare-metal.
//
// Ядро: h3_bare/cores/cps1/ (vendored подмножество FBNeo, коммит d025cfc).
// В отличие от libretro-систем это «нативный» FBNeo: host сам выбирает
// драйвер (BurnDrvGetIndex по короткому имени игры), задаёт BurnExtLoadRom
// (чтение ROM-сета) и крутит цикл: BurnDrvFrame() → кадр RGB565 384×224
// (pBurnDraw) → прямой ресайз в HDMI FB 1024×600 (как bk_host).
// Звук FBNeo на I2S (r607): nBurnSoundRate=48000, pBurnSoundOut=cps_snd —
// драйверы рендерят звук только при pBurnSoundOut не NULL (см. run_cps).
//
// ROM-сет: /roms/cps1/<игра>/, /roms/cps2/<игра>/ или /roms/neogeo/<игра>/
// (папка с сырыми дампами чипов — приоритет)
//     или /roms/<cps1|cps2|neogeo>/<игра>.zip (распаковка через zlib из fuse/zlib).
// BIOS NEOGEO: /roms/neogeo/neogeo/ (папка) или /roms/neogeo/neogeo.zip.
// Игра идентифицируется по имени выбранного в браузере элемента (папки
// или zip-файла). В driverlist.h — 2669 драйверов (CPS-1, CPS-2, NEOGEO,
// Sega System 16, Toaplan, Cave, Namco и Taito, r1623); число в счётчике —
// sizeof(pDriver)/4, см. эталон в docs/PITFALLS.md §24.
//
// Ввод: P1 — клавиатура (ремап-платформа REMAP_PLAT_CPS1, дефолт: стрелки +
// Z=Attack X=Jump C=Fire3, Enter/1=Start, S=Coin (fallback 5/Numpad5)
// + Sega-пад (крестовина, A=Attack B=Jump C=Fire3 Start=Start X=Coin).
// P2 — хардкод: WASD движение, J/K/L = Attack/Jump/Fire3, 2=Start, 6=Coin.
// Выход: ESC-удержание (emu_esc_hold, ~0.9 с).

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <arm_neon.h>   // r1684: конверсия кадра RGB565→XRGB8888 (8 пикселей/итерация)

#include "burnint.h"
#include "driverlist.h"
#include "tms34010_compat.h"
#include "zlib.h"

extern "C" {
#include "emu.h"
#include "emulog.h"
#include "usb_kbd.h"
#include "sega_pad.h"
#include "btn_pad.h"
#include "remap.h"
#include "fb_text.h"
#include "fat.h"
#include "h3_hs_timer.h"
#include "i2s.h"

// r1655: флаги мягкого лимитера звуковых ядер (см. burn_ym2610.h/ymf278b.h).
extern INT32 bYM2610SoftLimit;
extern INT32 bYMF278BSoftLimit;
// r1512: DE2 GSU / cache (C-линковка; без extern "C" C++ манглит имена и
// сборка падает на undefined reference).
int h3_de2_ui_scaler_rect(uint32_t addr, uint32_t src_w, uint32_t src_h,
                          uint32_t bpp, uint32_t dx, uint32_t dy,
                          uint32_t dw, uint32_t dh);
void h3_de2_ui_restore(void);
void h3_de2_ui_set_addr(uint32_t addr);   // r1683: двойной буфер кадра
void h3_de2_set_bkcolor(uint32_t argb);
void usb_cache_clean(uint32_t addr, uint32_t size);
void usb_cache_invalidate(uint32_t addr, uint32_t size);   // r1709: почта DCS
}

// ---- FBNeo extern (burn.cpp / драйвер) ----
extern UINT32 nBurnDrvActive;
extern UINT8* pBurnDraw;
extern INT32 nBurnPitch;
extern INT32 nBurnBpp;
extern INT32 nBurnFPS;   // частота драйвера ×100 (напр. 60.00 Гц → 6000)
// Глобальный период кадра (settings.c:29, 16667 мкс = 60 Гц).
// r0.390: run_cps временно подменяет его под частоту драйвера (как MSX 50 Гц).
extern uint16_t emu_period_us;
// BurnHighCol — конвертация R/G/B в наш пиксельный формат (RGB565).
// Вендорный filler возвращает ~0 (белый) — без host-функции экран белый.
extern UINT32 (__cdecl *BurnHighCol)(INT32 r, INT32 g, INT32 b, INT32 i);

static UINT32 __cdecl host_high_col(INT32 r, INT32 g, INT32 b, INT32 i)
{
    (void)i;
    return (uint32_t)(((r & 0xFF) >> 3) << 11) |
           (uint32_t)(((g & 0xFF) >> 2) << 5)  |
           (uint32_t)((b & 0xFF) >> 3);
}

// входные массивы драйвера CPS (cps_rw.cpp):
// CpsInp001 = P1 (0=Right 1=Left 2=Down 3=Up 4=Attack 5=Jump 6=Fire3)
// CpsInp000 = P2 (тот же порядок бит)
// CpsInp018 = монеты/старты (0=P1Coin 1=P2Coin 2=Service 4=P1Start 5=P2Start 6=Diag)
extern UINT8 CpsInp001[8];
extern UINT8 CpsInp000[8];
extern UINT8 CpsInp018[8];
// CPS-2 (d_cps2) использует другие регистры: Coin=020+4/+5, Start=020+0/+1,
// кики=011 (P1 +0..2, P2 +4..6), diag/service=021.
extern UINT8 CpsInp011[8];
extern UINT8 CpsInp020[8];
extern UINT8 CpsInp021[8];
extern UINT8 CpsInp010[8];

// NEOGEO/MVS: СВОИ регистры ввода (CpsInp* NEO не читает!):
//   NeoJoy1[0..3]=P1 Up/Down/Left/Right, [4..7]=P1 A/B/C/D; NeoJoy2 — P2.
//   NeoButton1[0/1]=P1 Start/Select, [2/3]=P2 Start/Select.
//   NeoButton2[0/1]=P1/P2 Coin, [2]=Service. NeoDiag[0]=Test.
extern UINT8 NeoJoy1[8];
extern UINT8 NeoJoy2[8];
extern UINT8 NeoButton1[32];
extern UINT8 NeoButton2[8];
extern UINT8 NeoDiag[2];

// ---- Видео ----
// CPS-1 рендерит 384×224 RGB565. Пишем напрямую в HDMI FB 1024×600
// (аспект 384/224 ≈ 1024/600) ближайшим соседом — без промежуточного
// EMU_FB (в него 384 колонки не влезают без потерь).
#define CPS1_W  384
#define CPS1_H  224
// Тоаплан рисует в буфер 320×240 (ToaClearScreen/ToaGetBitmap); вертикальные
// игры (240×320) при не-ротации могут выйти за 240 строк — буфер берём с
// запасом 320 строк, чтобы ядро не писал мимо.
#define TOA_W   320
#define TOA_H   240
// r1660: Midway T-unit (MK/MK2) — кадр 400×254/256 (TMS34010 рисует
// scanline'ы прямо в pTransDraw шириной 400). Буфер g_frame на 512×448 слов
// его вмещает (400·256 = 102400 < 229376), отдельный массив не нужен.
#define CPS_MID_W 400
// r1789: Sega System 24 отдаёт full 496×384 (Gain Ground — вся область платы;
// FBNeo показывает этот кадр как есть).
// r1839: Atari System 2 (paperboy/720/ssprint/csprint/apb) — full 512×384,
// максимум теперь 512×384; остальные системы ниже.
// r1856: Classics Vol. 2 (popeye 512×448, punchout 256×448) — максимум 512×448.
#define CPS_MAX_W 512
#define CPS_MAX_H 448
#define FB_ADDR ((uint32_t*)0x5F900000u)
#define FB_W    1024
#define FB_H    600
static struct {
    uint16_t frame[CPS_MAX_W * CPS_MAX_H];
    // r1652 (A-01): guard ВНУТРИ структуры — линкер не может переставить его
    // перед кадром; любая запись за 320-ю строку попадёт сюда, а не в
    // nNeoSMARNGAddress (в ELF кадр примыкает к переменным NEOGEO).
    uint8_t guard[256];
} g_frame_mem __attribute__((aligned(16)));
#define g_frame g_frame_mem.frame
_Static_assert(CPS_MAX_W * CPS_MAX_H * sizeof(uint16_t) == 0x70000, "g_frame: размер кадра не 0x70000");
// r1857: буфер поворота кадра на 270° (Punch-Out!! 256×448 -> 448×256).
// r1890: ровно 448×256 (не CPS_MAX²) — освобождает 224 КБ .bss под Atari vector.
#define ROT_BUF_PIX (448 * 256)
static uint16_t g_rot_buf[ROT_BUF_PIX] __attribute__((aligned(16)));
static int g_frame_h = CPS1_H;   // высота активного кадра: 224 (CPS/NEO) или 320 (Toaplan вертик.)
static int g_frame_w = 0;        // ширина активного кадра: 0 = брать из nBurnPitch (питч 320)
// r1624: драйвер объявлен BDF_ORIENTATION_FLIPPED — монитор ставили вверх
// ногами, эталонный фронтенд переворачивает кадр на 180° (Arkanoid 224×256).
// Читают обе ветки рендера, поэтому объявлен до них.
static int g_arc_flip = 0;

// ---- r1512: аппаратный DE2 GSU (вместо программного host_render_frame) ----
// 32-битный DE2-буфер кадра аркад (CPS-1/CPS-2/NEOGEO/Toaplan/Cave/S16/FBNeo).
// Размер активного кадра ПЕРЕМЕННЫЙ по играм/драйверам: 384×224 (CPS),
// 304×224 (NEO), 304×240 (Toaplan-гор), до 512×448 (буфер макс. — как g_frame).
// В cps_render_frame кадр из pBurnDraw (RGB565, страйд nBurnPitch/2) пишется
// в XRGB8888 (строки по w слов, DE2 PITCH = INSIZE — урок r1495); DE2 GSU
// растягивает на всю высоту FB_H=600 с сохранением пропорций (contain,
// dst_w = w×600/h, кламп 1024, dx по центру — как MD r1505); слой
// перекалибруется при смене w/h (урок r1506 — MD «строки разъехались»).
// r1683: два буфера — видеоконвейер на CPU1 (см. arc_vid_worker_poll).
// CPU1 заполняет один, DE2 читает другой; переключение — h3_de2_ui_set_addr.
static uint32_t cps_rgb32[2][CPS_MAX_W * CPS_MAX_H] __attribute__((aligned(4), section(".rgb_hi")));
// r1512: активен ли аппаратный DE2 GSU (для run_cps — не звать программный
// host_render_frame). file-static — переживает сессии, сбрасывается в run_cps
// при входе (урок r1496: без сброса повторный запуск = чёрный экран).
static int g_cps_hw_scaler_active = 0;
// r1512: размер источника, на который слой DE2 откалиброван (урок r1506).
static int g_cps_gsu_w = 0;
static int g_cps_gsu_h = 0;

// ---- ROM-источники (выбранная игра) ----
// r1275 (K-02): zip игры до 64 МБ — в 0x50000000 (ROM_BUF браузера, во время
// игры свободен). Сеты больше 64 МБ (NEOGEO kof2003 и т.п.) — в зону
// 0x44C00000..0x4A400000 (88 МБ над .bss, ниже .coherent): прежние 92 МБ от
// 0x50000000 залезали в пул FBNeo 0x54000000 и затирались при BurnDrvInit.
// BIOS/родителя — 0x5C000000 (48 МБ), как было.
#define ZIP_BUF1_ADDR     0x50000000u
#define ZIP_BUF_BIG_ADDR  0x44C00000u
#define ZIP_BUF2_ADDR     0x5C000000u
#define ZIP_BUF1 ((uint8_t*)ZIP_BUF1_ADDR)
#define ZIP_BUF_BIG ((uint8_t*)ZIP_BUF_BIG_ADDR)
#define ZIP_BUF2 ((uint8_t*)ZIP_BUF2_ADDR)
#define ZIP_MAX  (64u * 1024u * 1024u)   // ROM_BUF до .vice_bss/пула
#define ZIP_MAX_BIG (88u * 1024u * 1024u)   // .bss..coherent, крупные сеты
#define ZIP_MAX2 (48u * 1024u * 1024u)   // буфер родителя/BIOS ниже EMU_FB
// r1642 (A-04): запас до соседних зон был 0 байт — фиксируем границы на
// этапе компиляции. Адреса-числа: приведение указателя в static_assert не
// является константным выражением.
static_assert(ZIP_BUF1_ADDR + ZIP_MAX <= 0x54000000u, "ZIP_BUF1 overlaps .gbc_bss");
static_assert(ZIP_BUF_BIG_ADDR + ZIP_MAX_BIG <= 0x4A400000u, "ZIP_BUF_BIG overlaps .coherent");
static_assert(ZIP_BUF2_ADDR + ZIP_MAX2 <= 0x5F000000u, "ZIP_BUF2 overlaps EMU_FB");
static char g_dir[FAT_NAME_LEN + 16];   // "/roms/cps1/<game>"
static const uint8_t* g_zip_data = NULL;
static uint32_t g_zip_size = 0;
static char g_parent_dir[FAT_NAME_LEN + 16];   // "/roms/cps1/<parent>" (клоны)
static char g_parent_zip[FAT_NAME_LEN + 16];
static char g_bios_dir[FAT_NAME_LEN + 16];    // BIOS (NEOGEO): root + "/neogeo"
static char g_bios_zip[FAT_NAME_LEN + 16];
static const uint8_t* g_bios_zip_data = NULL;
static uint32_t g_bios_zip_size = 0;
static const uint8_t* g_zip_parent_data = NULL;
static uint32_t g_zip_parent_size = 0;

// ---- Ввод: маски Sega-пада ----
#define SP_UP    0x0001
#define SP_DOWN  0x0002
#define SP_LEFT  0x0004
#define SP_RIGHT 0x0008
#define SP_A     0x0010
#define SP_B     0x0020
#define SP_C     0x0040
#define SP_START 0x0080
#define SP_X     0x0100
#define SP_Y     0x0200
#define SP_Z     0x0400

// ---- маленькие LE-хелперы для zip ----
static uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// Извлечение файла из zip-буфера (STORE или DEFLATE/raw). 0=ok, 1=нет/ошибка.
static int zip_extract(const uint8_t* z, uint32_t zsize, const char* target,
                       uint8_t* out, uint32_t maxout, uint32_t* got)
{
    if (!z || zsize < 22) return 1;
    // EOCD: ищем сигнатуру с конца (комментарий до 65535 байт)
    uint32_t lo = (zsize > 22 + 65535) ? (zsize - 22 - 65535) : 0;
    int32_t eocd = -1;
    for (uint32_t p = zsize - 22; ; p--) {
        if (z[p] == 0x50 && z[p + 1] == 0x4b && z[p + 2] == 0x05 && z[p + 3] == 0x06) { eocd = (int32_t)p; break; }
        if (p == lo) break;
    }
    if (eocd < 0) return 1;
    uint32_t count   = le16(z + eocd + 10);
    uint32_t cd_off  = le32(z + eocd + 16);
    uint32_t cd_size = le32(z + eocd + 12);
    if (cd_off > zsize || cd_size > zsize - cd_off) return 1;
    uint32_t tlen = (uint32_t)strlen(target);

    // сканируем Central Directory
    for (uint32_t p = cd_off; p + 46 <= cd_off + cd_size && count-- > 0; ) {
        if (z[p] != 0x50 || z[p + 1] != 0x4b || z[p + 2] != 0x01 || z[p + 3] != 0x02) return 1;
        uint16_t method   = le16(z + p + 10);
        uint32_t csize    = le32(z + p + 20);
        uint32_t usize    = le32(z + p + 24);
        uint16_t nlen     = le16(z + p + 28);
        uint16_t elen     = le16(z + p + 30);
        uint16_t clen     = le16(z + p + 32);
        uint32_t lho      = le32(z + p + 42);
        /* r854: запись central directory должна целиком лежать в cd_size —
           иначе nm[nlen-...] читает за буфером. */
        if ((uint32_t)nlen + elen + clen > cd_off + cd_size - p - 46) return 1;
        const uint8_t* nm = z + p + 46;
        p += 46 + nlen + elen + clen;

        if (nlen < tlen) continue;
        int match = (nlen == tlen && memcmp(nm, target, tlen) == 0);
        if (!match && nlen > tlen && nm[nlen - tlen - 1] == '/' &&
            memcmp(nm + nlen - tlen, target, tlen) == 0)
            match = 1;   // MAME: файлы лежат в подпапке внутри zip
        if (!match) continue;

        // local header: проверить сигнатуру и смещение данных
        /* r854: lho+30 мог переполниться, а data — уйти за zsize. */
        if (lho > zsize || zsize - lho < 30) return 1;
        if (z[lho] != 0x50 || z[lho + 1] != 0x4b ||
            z[lho + 2] != 0x03 || z[lho + 3] != 0x04) return 1;
        uint16_t lnlen = le16(z + lho + 26);
        uint16_t lelen = le16(z + lho + 28);
        if ((uint32_t)lnlen + lelen > zsize - lho - 30) return 1;
        uint32_t data = lho + 30 + lnlen + lelen;
        if (csize > zsize - data) return 1;
        if (usize > maxout) return 1;

        if (method == 0) {
            memcpy(out, z + data, usize);
            if (got) *got = usize;
            return 0;
        }
        if (method == 8) {
            z_stream zs;
            memset(&zs, 0, sizeof(zs));
            if (inflateInit2(&zs, -15) != Z_OK) return 1;
            zs.next_in  = (Bytef*)(z + data);
            zs.avail_in = csize;
            zs.next_out = out;
            zs.avail_out = maxout;
            int r = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (r != Z_STREAM_END) return 1;
            if (got) *got = (uint32_t)zs.total_out;
            return 0;
        }
        return 1;   // незнакомый метод сжатия
    }
    return 1;
}

// чтение ROM-файла из папки (dir — "/roms/cps1/<имя>"). 0=ok, 1=нет/ошибка
static int load_from_dir(const char* dir, const char* romname, UINT8* dest, INT32 want, INT32* pnWrote)
{
    if (!dir || !dir[0]) return 1;
    fat_entry_t f;
    if (!fat_find(dir, romname, &f) || f.size <= 0) return 1;
    if ((uint32_t)f.size < (uint32_t)want) return 1;
    if (fat_read_file(&f, 0, dest, (uint32_t)want) < 0) return 1;
    // сливаем dirty-линии D-cache (write-back) в DRAM — как rom_browser
    uint32_t a = ((uint32_t)dest) & ~0x1Fu;
    uint32_t end = a + (uint32_t)want + 32;
    for (; a < end; a += 32)
        __asm volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(a));
    __asm volatile("dsb" ::: "memory");
    if (pnWrote) *pnWrote = want;
    return 0;
}

// поиск записи в zip по имени (CEN), без распаковки → размер. 0=ok, 1=нет
static int zip_lookup(const uint8_t* z, uint32_t zsize, const char* target, uint32_t* usize)
{
    if (!z || zsize < 22) return 1;
    uint32_t lo = (zsize > 22 + 65535) ? (zsize - 22 - 65535) : 0;
    int32_t eocd = -1;
    for (uint32_t p = zsize - 22; ; p--) {
        if (z[p] == 0x50 && z[p + 1] == 0x4b && z[p + 2] == 0x05 && z[p + 3] == 0x06) { eocd = (int32_t)p; break; }
        if (p == lo) break;
    }
    if (eocd < 0) return 1;
    uint32_t count   = le16(z + eocd + 10);
    uint32_t cd_off  = le32(z + eocd + 16);
    uint32_t cd_size = le32(z + eocd + 12);
    if (cd_off > zsize || cd_size > zsize - cd_off) return 1;
    uint32_t tlen = (uint32_t)strlen(target);
    for (uint32_t p = cd_off; p + 46 <= cd_off + cd_size && count-- > 0; ) {
        if (z[p] != 0x50 || z[p + 1] != 0x4b || z[p + 2] != 0x01 || z[p + 3] != 0x02) return 1;
        uint32_t uv = le32(z + p + 24);
        uint16_t nlen = le16(z + p + 28);
        uint16_t elen = le16(z + p + 30);
        uint16_t clen = le16(z + p + 32);
        if ((uint32_t)nlen + elen + clen > cd_off + cd_size - p - 46) return 1;   /* r854 */
        const uint8_t* nm = z + p + 46;
        p += 46 + nlen + elen + clen;
        if (nlen < tlen) continue;
        int match = (nlen == tlen && memcmp(nm, target, tlen) == 0);
        if (!match && nlen > tlen && nm[nlen - tlen - 1] == '/' &&
            memcmp(nm + nlen - tlen, target, tlen) == 0)
            match = 1;
        if (match) { if (usize) *usize = uv; return 0; }
    }
    return 1;
}

// ---- прогресс загрузки CPS на HDMI (не смотреть на чёрный экран) ----
static int s_prog_total = 0;
static int s_prog_done  = 0;
static char g_load_name[32] = "";

static void load_progress(const char* phase)
{
    // рисуем в HDMI FB напрямую (EMU_FB в это время не нужен)
    // r0.417 (O5): 320 = имя игры (<=FAT_NAME_LEN, 256) + "%d/%d (%d%%)" + '\0'
    char buf[320];
    if (s_prog_total > 0) {
        int pct = (s_prog_done * 100) / s_prog_total;
        if (pct > 100) pct = 100;
        snprintf(buf, sizeof(buf), "Loading %s: %d/%d (%d%%)",
                 g_load_name, s_prog_done, s_prog_total, pct);
    } else {
        snprintf(buf, sizeof(buf), "Loading %s %s", g_load_name, phase ? phase : "");
    }
    fb_clear();
    fb_text_center(buf, 280, 2, 0x00FFFFFF);
    if (s_prog_total > 0) {
        int w = (s_prog_done * 800) / s_prog_total;
        if (w > 0) fb_fill_rect(112, 316, w, 22, 0x00FFAA00);
        fb_fill_rect(112, 338, 800, 3, 0x00333333);   // шкала-подложка
    }
fb_flush();
}

// DBG-TEMP (r0.344-373) снят в r0.374 — диагностика Slap Fight велась только
// по UART; ROM-сет alcon по CRC совпадал. Вопрос отрисовки тайлмапа Slap Fight
// остаётся открытым отдельно.

// r1889: .nv — эталонная NVRAM (например valkyrie.nv): если файла нет в сете,
// драйвер получает чистую 0xFF-область и сам инициализирует EEPROM.
static int is_nvram_name(const char* name)
{
    if (!name) return 0;
    size_t n = strlen(name);
    return (n >= 3 && strcmp(name + n - 3, ".nv") == 0);
}

// ---- проверка полноты ROM-сета (имена и размеры вшиты в драйвер) ----
// Возвращает 1, если есть missing или неверные размеры. Печатает список.
static int check_romset(const char* game)
{
	(void)game;   // r1822: имя не используется — убрать варнинг
	int total = 0, missing = 0, bad = 0;
    for (int i = 0; i < 256; i++) {
        struct BurnRomInfo ri;
        ri.nType = 0; ri.nLen = 0;
        BurnDrvGetRomInfo(&ri, (UINT32)i);
        if (ri.nType == 0 && ri.nLen == 0) continue;   // пустые слоты (break ломал NEO: BIOS на 128+)
        if (ri.nLen == 0) continue;
        // BRF_OPT драйвер не грузит; BRF_NODUMP — недокументированный дамп
        // (например MCU 4-u59.bin у s1945): его нет ни в одном сете, и он не нужен.
        if (ri.nType & (BRF_OPT | BRF_NODUMP)) continue;
        total++;
        char* name = NULL;
        BurnDrvGetRomName(&name, (UINT32)i, 0);
        if (!name || !name[0]) continue;
        if (is_nvram_name(name)) { total--; continue; }   // r1889: .nv не обязателен

        uint32_t sz = 0;
        int found = 0;
        fat_entry_t f;
        if (!found && (ri.nType & BRF_BIOS)) {
            if (fat_find(g_bios_dir, name, &f) && f.size > 0) { found = 1; sz = (uint32_t)f.size; }
            else if (g_bios_zip_data && zip_lookup(g_bios_zip_data, g_bios_zip_size, name, &sz) == 0) found = 1;
        }
        if (!found && g_dir[0])  { if (fat_find(g_dir, name, &f) && f.size > 0)  { found = 1; sz = (uint32_t)f.size; } }
        if (!found && g_parent_dir[0]) { if (fat_find(g_parent_dir, name, &f) && f.size > 0) { found = 1; sz = (uint32_t)f.size; } }
        if (!found && g_zip_data)        { if (zip_lookup(g_zip_data, g_zip_size, name, &sz) == 0) found = 1; }
        if (!found && g_zip_parent_data) { if (zip_lookup(g_zip_parent_data, g_zip_parent_size, name, &sz) == 0) found = 1; }

        if (!found) {
            printf("MISSING %s\n", name);
            missing++;
        } else if (sz != (uint32_t)ri.nLen) {
            printf("BAD SIZE %s need 0x%x have 0x%x\n", name, (unsigned)ri.nLen, (unsigned)sz);
            bad++;
        }
    }
    if (total == 0) return 1;
    s_prog_total = total;
    // r1695: печать «RS …» убрана — то же самое выводит строка ARC: roms ниже
    // (владелец: дубли в логе). MISSING/BAD SIZE выше остаются — это ошибки.
    emulog_field("ARC", "roms", "%d/%d ok (%d missing, %d bad)", total - missing - bad, total, missing, bad);
    return (missing || bad) ? 1 : 0;
}

// Сверка CRC дампа с драйвером (размеры могут совпасть у другой ревизии).
// crc32 — из zlib, который и так линкуется.
static void check_rom_crc(const char* name, const UINT8* buf, INT32 len, UINT32 want)
{
    if (!want || len <= 0) return;
    UINT32 crc = (UINT32)crc32(0, (const Bytef*)buf, (uInt)len);
    if (crc != want)
        printf("ROM CRC %s need %08x have %08x\n", name, (unsigned)want, (unsigned)crc);
}

// ---- BurnExtLoadRom: чтение i-го ROM драйвера ----
// Источники по порядку: папка игры, папка родителя (для клонов), zip игры,
// zip родителя.
static INT32 host_ext_load_rom(UINT8* Dest, INT32* pnWrote, INT32 i)
{
    struct BurnRomInfo ri;
    ri.nType = 0; ri.nLen = 0;
    BurnDrvGetRomInfo(&ri, i);
    if (ri.nType == 0 || ri.nLen == 0) { if (pnWrote) *pnWrote = 0; return 0; }

    char* name = NULL;
    BurnDrvGetRomName(&name, i, 0);
    if (!name || !name[0]) return 1;

    if (ri.nType & BRF_BIOS) {
        // BIOS (NEOGEO): файлы лежат в /roms/<root>/neogeo/ или neogeo.zip
        if (load_from_dir(g_bios_dir, name, Dest, ri.nLen, pnWrote) == 0) {
            if (s_prog_total) { s_prog_done++; load_progress(""); }
            goto loaded;
        }
        if (g_bios_zip_data) {
            uint32_t got = 0;
            if (zip_extract(g_bios_zip_data, g_bios_zip_size, name, Dest, (uint32_t)ri.nLen, &got) == 0 && got > 0) {
                if (pnWrote) *pnWrote = (INT32)got;
                if (s_prog_total) { s_prog_done++; load_progress(""); }
                goto loaded;
            }
        }
    }
    if (load_from_dir(g_dir, name, Dest, ri.nLen, pnWrote) == 0) {
        if (s_prog_total) { s_prog_done++; load_progress(""); }
        goto loaded;
    }
    if (load_from_dir(g_parent_dir, name, Dest, ri.nLen, pnWrote) == 0) {
        if (s_prog_total) { s_prog_done++; load_progress(""); }
        goto loaded;
    }
    if (g_zip_data) {
        uint32_t got = 0;
        if (zip_extract(g_zip_data, g_zip_size, name, Dest, (uint32_t)ri.nLen, &got) == 0 && got > 0) {
            if (pnWrote) *pnWrote = (INT32)got;
            if (s_prog_total) { s_prog_done++; load_progress(""); }
            goto loaded;
        }
    }
    if (g_zip_parent_data) {
        uint32_t got = 0;
        if (zip_extract(g_zip_parent_data, g_zip_parent_size, name, Dest, (uint32_t)ri.nLen, &got) == 0 && got > 0) {
            if (pnWrote) *pnWrote = (INT32)got;
            if (s_prog_total) { s_prog_done++; load_progress(""); }
            goto loaded;
        }
    }

    if (is_nvram_name(name)) {
        // r1889: сет без .nv (valkyrie) — отдаём драйверу 0xFF-область.
        if (Dest && ri.nLen > 0) memset(Dest, 0xFF, (size_t)ri.nLen);
        if (pnWrote) *pnWrote = ri.nLen;
        if (s_prog_total) { s_prog_done++; load_progress(""); }
        return 0;
    }
    printf("CPS: missing rom %s (index %d)\n", name, (int)i);
    if (pnWrote) *pnWrote = 0;
    return 1;

loaded:
    check_rom_crc(name, Dest, ri.nLen, (UINT32)ri.nCrc);
    return 0;
}

// ---- рендер кадра pBurnDraw (RGB565, активная ширина nBurnPitch/2) в HDMI FB ----
// r0.411: оптимизации «точки рендера»:
//   1) поля (чёрная рамка contain) НЕ перезаливаются, если геометрия кадра
//      не изменилась с прошлого раза (она стабильна внутри игры) — экономия
//      ~FB_H×(2·FB_W−vw) записей на кадр;
//   2) LUT RGB565→XRGB8888 (65536×4 Б) — пиксельный цикл без трёх сдвигов.
static uint32_t g_rgb565_lut[65536];
static int      g_lut_ready = 0;

static uint32_t lut_rgb565(uint16_t p) {
    return g_rgb565_lut[p];
}

// r1512: инициализация LUT RGB565→XRGB8888 вынесена из host_render_frame —
// её использует и программный путь, и cps_render_frame (GSU). Однократно.

static void lut_init(void) {
    if (g_lut_ready) return;
    for (int i = 0; i < 65536; i++) {
        uint16_t p = (uint16_t)i;
        uint32_t r = ((p >> 11) & 0x1F) << 3;
        uint32_t g = ((p >> 5) & 0x3F) << 2;
        uint32_t b = (p & 0x1F) << 3;
        g_rgb565_lut[i] = (r << 16) | (g << 8) | b;
    }
    g_lut_ready = 1;
}

// r1616: кэш чёрных полей программного пути; сбрасывается на входе в игру,
// иначе при той же геометрии поля не перерисовывались и вокруг кадра оставался
// «старый фон» (меню или прошлая игра).
static int g_fr_x0 = -1, g_fr_vw = -1, g_fr_vh = -1, g_fr_y0 = -1;
static void host_render_reset(void) { g_fr_x0 = -1; }

static void host_render_frame(void)
{
    const uint16_t* src = (const uint16_t*)pBurnDraw;
    if (!src) return;
    int cols = g_frame_w > 0 && g_frame_w <= CPS_MAX_W ? g_frame_w : (nBurnPitch >> 1);
    if (cols <= 0 || cols > CPS_MAX_W) cols = CPS_MAX_W;
    int rows = g_frame_h;
    if (rows <= 0 || rows > CPS_MAX_H) rows = CPS1_H;
    int sstride = nBurnPitch >> 1;
    if (sstride <= 0 || sstride > CPS_MAX_W) sstride = cols;
    uint32_t* dst = FB_ADDR;

    lut_init();

    // Кадр из драйвера всегда «альбомный» W×H: NEO 304×224, CPS 384×224,
    // Toaplan-гор 304×240. Вертикальные Toaplan/Cave/S16 ядро кладёт «боком»
    // (строки кадра = вертикаль сцены, колонки = горизонталь); панель стоит
    // ПОРТРЕТНО физически, поэтому программного транспонирования НЕТ
    // (r0.362-364: g_rot всегда 0, ветвь поворота удалена). Выводим кадр
    // как есть — contain + центр на панели.
    int W = cols, H = rows;

    // Размеры, центрирование, поля, таблица X (r0.360: без делений int64
    // в пиксельном цикле)
    int vw, vh;
    if ((int64_t)W * FB_H > (int64_t)H * FB_W) { vw = FB_W; vh = (int)(((int64_t)H * FB_W) / W); }
    else { vh = FB_H; vw = (int)(((int64_t)W * FB_H) / H); }
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    int x0 = (FB_W - vw) / 2;
    int y0 = (FB_H - vh) / 2;

    // r0.411: чёрные поля кэшируем по геометрии (не меняется внутри игры).
    if (g_fr_x0 != x0 || g_fr_vw != vw || g_fr_vh != vh || g_fr_y0 != y0) {
        for (int dy = 0; dy < FB_H; dy++) {
            uint32_t* drow = dst + (size_t)dy * FB_W;
            if (dy < y0 || dy >= y0 + vh) { for (int dx = 0; dx < FB_W; dx++) drow[dx] = 0; }
            else { for (int dx = 0; dx < x0; dx++) drow[dx] = 0;
                   for (int dx = x0 + vw; dx < FB_W; dx++) drow[dx] = 0; }
        }
        g_fr_x0 = x0; g_fr_vw = vw; g_fr_vh = vh; g_fr_y0 = y0;
    }
    static uint16_t sx[1024];
    uint32_t step_x = ((uint32_t)cols << 16) / (uint32_t)vw;
    uint32_t acc_x = step_x >> 1;
    for (int dx = 0; dx < vw; dx++) {
        uint32_t t = acc_x >> 16;
        if (t >= (uint32_t)cols) t = cols - 1;
        // r1624: при FLIPPED читаем строку/пиксели с конца (поворот на 180°).
        sx[dx] = (uint16_t)(g_arc_flip ? (int)cols - 1 - (int)t : (int)t);
        acc_x += step_x;
    }

    uint32_t step_y = ((uint32_t)rows << 16) / (uint32_t)vh;
    uint32_t y_acc = step_y >> 1;
    for (int dy = 0; dy < vh; dy++) {
        uint32_t sy = y_acc >> 16;
        if (sy >= (uint32_t)rows) sy = rows - 1;
        if (g_arc_flip) sy = (uint32_t)(rows - 1) - sy;
        const uint16_t* srow = src + (size_t)sy * sstride;
        uint32_t* drow = dst + (size_t)(y0 + dy) * FB_W + x0;
        for (int dx = 0; dx < vw; dx++) {
            drow[dx] = lut_rgb565(srow[sx[dx]]);
        }
        y_acc += step_y;
    }
}

// ---- r1683: видеоконвейер на CPU1 (этап A плана PLAN-MULTICORE) ----
// ПРАВИЛО ОБМЕНА (владелец): строки/структуры через почту НЕ передаём —
// только числа и флаг готовности; печатает всегда то ядро, которое пишет в
// UART. Поэтому воркер молчит, а core0 читает его числа лишь после VIDW_DONE.
// core0 отдаёт кадр конверсии RGB565→XRGB8888 ядру CPU1 и не ждёт: пока CPU1
// заполняет буфер N+1, core0 эмулирует следующий кадр; DE2 показывает буфер N
// (задержка ровно один кадр). Почта — в SRAM A1 (0x9000..0x9024): она вне кэшей
// и видна CPU1 (MMU/кэш выключены) сразу, тогда как .coherent для межъядерного
// обмена не годится (r1206/r1357). Буферы кадра в .rgb_hi (0x53000000) CPU1
// пишет напрямую в DRAM (не-кэш), DE2 читает DMA по тому же адресу — когерентно.
#define VIDW_REQ      (*(volatile uint32_t*)0x9000u)   // номер задачи (core0→CPU1)
#define VIDW_DONE     (*(volatile uint32_t*)0x9004u)   // номер завершённой (CPU1→core0)
#define VIDW_SRC      (*(volatile uint32_t*)0x9008u)   // pBurnDraw (RGB565)
#define VIDW_DST      (*(volatile uint32_t*)0x900Cu)   // cps_rgb32[buf]
#define VIDW_W        (*(volatile int32_t*)0x9010u)
#define VIDW_H        (*(volatile int32_t*)0x9014u)
#define VIDW_SSTRIDE  (*(volatile int32_t*)0x9018u)
#define VIDW_FLIP     (*(volatile int32_t*)0x901Cu)    // поворот на 180° (r1624)
#define VIDW_US       (*(volatile uint32_t*)0x9024u)   // длительность последней задачи, мкс

// ---- DCS (T-unit MK/MK2): локально на core0 ----
// r1735: многоядерный DCS (CPU1) удалён как тупиковый — таймауты и откаты
// съедали выигрыш, а почта/обслуживание кэша усложняли код. DSP снова
// исполняется синхронно на core0; API dcs_host_* сохранён для драйвера.

// Прототипы DSP (dcs2k.cpp). Заголовок вендора не подключён, имена — C++
// (namespace-мангал), поэтому объявления без extern "C".
void Dcs2kRun(int cycles);
uint32_t Dcs2kTotalCycles();
int Dcs2kControlRead();
int Dcs2kDataRead();
void Dcs2kDataWrite(int data);
void Dcs2kResetWrite(int data);
void Dcs2kNewFrame();
void DcsCheckIRQ();

extern "C" void dcs_host_setup(int dcs_game) {
    // r1735: режим один — DSP на core0.
    (void)dcs_game;
}

// r1735: состояния SMP больше нет — вызов оставлен ради API драйвера.
extern "C" void dcs_host_new_game(void) {}

// Добавить DSP-циклы: сразу исполняем на core0.
extern "C" void dcs_host_sync(int cyc) {
    if (cyc > 0) Dcs2kRun(cyc);
}

// «Сколько циклов уже исполнено» — по этой величине midtunit считает дельту.
extern "C" uint32_t dcs_host_total(void) {
    return Dcs2kTotalCycles();
}

// Локальный DSP уже догнал цель — ждать нечего; вызов сохранён для драйвера.
extern "C" void dcs_host_wait(void) {}

// RPC к DSP на core0.
static uint32_t dcs_rpc(uint32_t cmd, uint32_t arg) {
    switch (cmd) {
        case 1: return (uint32_t)Dcs2kControlRead();
        case 2: { uint32_t v = (uint32_t)Dcs2kDataRead(); Dcs2kRun(20); return v; }
        case 3: Dcs2kDataWrite((int)arg); return 0;
        case 4: Dcs2kResetWrite((int)arg); return 0;
        case 5: Dcs2kNewFrame(); return 0;
        case 6: DcsCheckIRQ(); return 0;
    }
    return 0;
}

extern "C" uint32_t dcs_host_ctrl_read(void)  { return dcs_rpc(1, 0); }
extern "C" uint32_t dcs_host_data_read(void)  { return dcs_rpc(2, 0); }
extern "C" void dcs_host_data_write(uint32_t v)  { dcs_rpc(3, v); }
extern "C" void dcs_host_reset_write(uint32_t v) { dcs_rpc(4, v); }
extern "C" void dcs_host_newframe(void)          { dcs_rpc(5, 0); }
extern "C" void dcs_host_check_irq(void)         { dcs_rpc(6, 0); }

// r1683: воркер CPU1. Вызывается из tft_core_main (tft_drv.c) из ветки «игра
// активна» (0x74==1); core0 в игре CPU1 не трогает (r162), поэтому ядро свободно.
// r1685: CPU1 работает с MMU и кэшами, поэтому перед чтением pBurnDraw кэш
// инвалидируется (core0 писал через свой кэш), а выходной буфер чистится —
// иначе DE2/DRAM увидят старое.
static void cps_row_rgb32(uint32_t* d, const uint16_t* s, int w);
static inline uint32_t rgb565_x888(uint16_t p) {
    return ((uint32_t)((p >> 11) & 0x1F) << 19) |
           ((uint32_t)((p >> 5) & 0x3F) << 10) |
           ((uint32_t)(p & 0x1F) << 3);
}
extern "C" void arc_vid_worker_poll(void) {
    // r1692: почта в SRAM кэшируется (D-cache on) — перед чтением флагов
    // инвалидируем ровно её строки, после записи — чистим.
    // r1727: диапазон сужен с 0x9000..0x9080 до 0x9000..0x9028 (почта видео).
    // 0x9040..0x9070 — параметры MMU, ACTLR и счётчики CPU1; чистка/инвалидация
    // чужой линии = false sharing (тот же урок, что r1726 для DCS-почты).
    extern void usb_cache_clean(uint32_t addr, uint32_t size);
    extern void usb_cache_invalidate(uint32_t addr, uint32_t size);
    // r1716: при включённом D-cache на CPU1 инвалидация — реальные операции
    // PL310, а конвейер кадра выключен (k_vidw_enable=0). Опрашиваем реже,
    // раз в 64 итерации: задержка реакции — микросекунды, экономия — весь цикл.
    static uint32_t poll_tick = 0;
    if ((++poll_tick & 63u) != 0) return;
    usb_cache_invalidate(0x9000u, 0x28u);
    uint32_t req = VIDW_REQ;
    if (req == VIDW_DONE) return;                      // задач нет
    (*(volatile uint32_t*)0x9064u)++;                  // r1689: задач принято
    extern uint32_t h3_hs_timer_lo_us(void);
    const uint16_t* src = (const uint16_t*)(uintptr_t)VIDW_SRC;
    uint32_t* dst = (uint32_t*)(uintptr_t)VIDW_DST;
    const int w = VIDW_W, h = VIDW_H, sstride = VIDW_SSTRIDE, flip = VIDW_FLIP;
    uint32_t t0 = h3_hs_timer_lo_us();
    // r1691: страховка от мусорных размеров (если параметры не дошли, цикл
    // конверсии ушёл бы в миллиарды итераций — ядро «зависало» без исключения).
    if (src && dst && w > 0 && w <= 1024 && h > 0 && h <= 512) {
        // r1692: D-cache включён — источник и приёмник тоже под кэшем, поэтому
        // освежаем вход (core0 писал его через свой кэш) и чистим выход,
        // иначе DE2 увидит старое, а конверсия прочтёт устаревшие пиксели.
        usb_cache_invalidate((uint32_t)(uintptr_t)src,
                             (uint32_t)((size_t)sstride * h * 2u));
        for (int y = 0; y < h; y++) {
            const uint16_t* srow = src + (size_t)(flip ? h - 1 - y : y) * sstride;
            uint32_t* drow = dst + (size_t)y * w;
            if (flip) {
                for (int x = 0; x < w; x++)
                    drow[x] = rgb565_x888(srow[w - 1 - x]);
            } else {
                cps_row_rgb32(drow, srow, w);
            }
        }
        usb_cache_clean((uint32_t)(uintptr_t)dst, (uint32_t)((size_t)w * h * 4u));
    }
    __asm volatile("dsb st" ::: "memory");             // выгрузить write-buffer в DRAM
    // Замер времени (решает судьбу конвейера на стенде).
    VIDW_US = h3_hs_timer_lo_us() - t0;
    VIDW_DONE = req;
    usb_cache_clean(0x9000u, 0x28u);   // r1727: числа почты (US+DONE) → DRAM, не чужие линии
}

// r1686: TFT-панели нет (tft_init()<0) — CPU1 целиком отдан видеоконвейеру:
// опрос почты без задержек (в TFT-цикле был delay_ms(1) и тач-скан по 300 мс).
// r1689: счётчик итераций 0x905C — признак «ядро живо» для core0.
// r1692: раз в ~2 млн итераций дёргаем PL10 (индикатор жизни CPU1).
extern "C" __attribute__((noreturn)) void arc_vid_worker_loop(void) {
    extern void led_heartbeat_cpu1(void);
    uint32_t n = 0;
    for (;;) {
        (*(volatile uint32_t*)0x905Cu)++;
        arc_vid_worker_poll();
        if ((++n & 0x1FFFFFu) == 0)
            led_heartbeat_cpu1();
    }
}

// r1683: состояние конвейера (только core0): «задача N показана» и «выдана».
// Конвейер: CPU1 (MMU+кэши с r1685, воркер — NEON без LUT) заполняет свободный
// буфер, core0 показывает предыдущий. 0 — вернуть кадр на core0 (NEON-путь).
// r1694: конвейер ВЫКЛЮЧЕН на стенд (оставлен код и автокалибровка). Стенды
// r1691/r1693: воркер CPU1 делал кадр 384×256 за 10.6 мс (D-cache off: каждое
// чтение пикселя в DRAM) и 21.5 мс (D-cache on + invalidate/clean по линиям
// PL310 на 196 КБ входа + 384 КБ выхода — дороже самой конверсии). Синхронный
// NEON-путь на core0 — 1.3 мс (`render`), конвейер не окупается;
// кросс-ядерная передача кадра не влезает в SRAM A1 (48 КБ), а кэш-почта глючит.
static const int k_vidw_enable = 0;
static uint32_t g_vidw_shown = 0;
static uint32_t g_vidw_issued = 0;
static int      g_vidw_on = 0;          // 1 — воркер CPU1 принят в этой сессии
static int      g_vidw_warm = 0;        // первый кадр сессии уже сконвертирован
static int      g_vidw_stall = 0;       // кадров подряд с висящей задачей
static int      g_vidw_de2_buf = 0;     // какой буфер сейчас показывает DE2

// r1683: переключить видимый буфер (только при смене — запись регистра DE2).
static void cps_show_buf(int idx) {
    extern void h3_de2_ui_set_addr(uint32_t addr);
    idx &= 1;
    if (idx == g_vidw_de2_buf) return;
    h3_de2_ui_set_addr((uint32_t)(uintptr_t)cps_rgb32[idx]);
    g_vidw_de2_buf = idx;
}

// r1683: синхронная конверсия в буфер 0 (core0) — первый кадр сессии и запасной
// путь, когда воркер CPU1 недоступен.
static void cps_show_buf(int idx);
// r1684: строка RGB565→XRGB8888 через NEON: 8 пикселей за итерацию вместо
// скалярного цикла с LUT (2 чтения DRAM на пиксель). Формула совпадает с LUT
// один в один: (r5<<19) | (g6<<10) | (b5<<3), хвост w%8 — скалярно.
static void cps_row_rgb32(uint32_t* d, const uint16_t* s, int w) {
    int x = 0;
    const uint32x4_t m5 = vdupq_n_u32(0x1Fu);
    const uint32x4_t m6 = vdupq_n_u32(0x3Fu);
    for (; x + 8 <= w; x += 8) {
        uint16x8_t p = vld1q_u16(s + x);
        uint32x4_t lo = vmovl_u16(vget_low_u16(p));
        uint32x4_t hi = vmovl_u16(vget_high_u16(p));
        uint32x4_t rl = vshlq_n_u32(vandq_u32(vshrq_n_u32(lo, 11), m5), 19);
        uint32x4_t gl = vshlq_n_u32(vandq_u32(vshrq_n_u32(lo, 5), m6), 10);
        uint32x4_t bl = vshlq_n_u32(vandq_u32(lo, m5), 3);
        uint32x4_t rh = vshlq_n_u32(vandq_u32(vshrq_n_u32(hi, 11), m5), 19);
        uint32x4_t gh = vshlq_n_u32(vandq_u32(vshrq_n_u32(hi, 5), m6), 10);
        uint32x4_t bh = vshlq_n_u32(vandq_u32(hi, m5), 3);
        vst1q_u32(d + x, vorrq_u32(vorrq_u32(rl, gl), bl));
        vst1q_u32(d + x + 4, vorrq_u32(vorrq_u32(rh, gh), bh));
    }
    for (; x < w; x++) d[x] = g_rgb565_lut[s[x]];
}

// r1683: синхронная конверсия в буфер 0 (core0) — первый кадр сессии и запасной
// путь, когда воркер CPU1 недоступен.
static void cps_convert_sync(const uint16_t* src, int w, int h, int sstride) {
    extern void usb_cache_clean(uint32_t addr, uint32_t size);
    cps_show_buf(0);   // DE2 смотрит на буфер 0 (как r1512 до конвейера)
    uint32_t* d = cps_rgb32[0];
    for (int y = 0; y < h; y++) {
        const uint16_t* srow = src + (size_t)(g_arc_flip ? h - 1 - y : y) * sstride;
        uint32_t* drow = d + (size_t)y * w;
        if (g_arc_flip) {
            // r1624: FLIPPED — источник читаем с конца (поворот на 180°).
            for (int x = 0; x < w; x++)
                drow[x] = g_rgb565_lut[srow[w - 1 - x]];
        } else {
            cps_row_rgb32(drow, srow, w);
        }
    }
    usb_cache_clean((uint32_t)(uintptr_t)d, (uint32_t)((size_t)w * h * 4u));
}

// r1857: поворот на 270° по часовой (= 90° против часовой):
// dst(y,x) = src(w-1-y, x); размеры меняются местами (w×h -> h×w).
static void rot270_copy(const uint16_t* src, int w, int h, int sstride, uint16_t* dst)
{
    // dst(x,y) = src(w-1-y, x) построчно: dst[y*h + x] = src[x*sstride + (w-1-y)].
    for (int y = 0; y < w; y++) {
        uint16_t* drow = dst + (size_t)y * (size_t)h;
        const uint16_t* scol = src + (size_t)(w - 1 - y);
        for (int x = 0; x < h; x++)
            drow[x] = scol[(size_t)x * (size_t)sstride];
    }
}

// r1512: рендер кадра аркады на DE2 GSU (вместо программного host_render_frame).
// Источник — pBurnDraw (RGB565, активная ширина страйда nBurnPitch/2, высота
// g_frame_h). Конвертируем активную область в XRGB8888 (cps_rgb32, упакован
// w×h — строки по w слов, PITCH = INSIZE, урок r1495), DE2 GSU растягивает
// на всю высоту FB_H=600 с сохранением пропорций (contain: dst_w = w×600/h,
// кламп 1024, dx по центру — как MD r1505). Слой перекалибруется при смене
// w/h (урок r1506 — MD «строки разъехались»). r1683: при включённом воркере
// конверсия уходит на CPU1 (конвейер), иначе — синхронно в буфер 0 (как раньше).
static void cps_render_frame(void) {
    extern int h3_de2_ui_scaler_rect(uint32_t addr, uint32_t src_w, uint32_t src_h,
                                     uint32_t bpp, uint32_t dx, uint32_t dy,
                                     uint32_t dw, uint32_t dh);
    extern void usb_cache_clean(uint32_t addr, uint32_t size);
    extern int g_cpu1_started;
    const uint16_t* src = (const uint16_t*)pBurnDraw;
    if (!src) return;
    int w = g_frame_w > 0 && g_frame_w <= CPS_MAX_W ? g_frame_w : (nBurnPitch >> 1);
    if (w <= 0 || w > CPS_MAX_W) w = CPS_MAX_W;
    int h = g_frame_h;
    if (h <= 0 || h > CPS_MAX_H) h = CPS1_H;
    // cps_rgb32 — 2×512×448 слов (максимум Classics Vol. 2): 400×256 T-unit,
    // 496×384 Gain Ground и 512×448 popeye укладываются. Шире/выше — программный путь.
    if ((size_t)w * (size_t)h > (size_t)CPS_MAX_W * CPS_MAX_H) return;
    int sstride = nBurnPitch >> 1;
    if (sstride <= 0 || sstride > CPS_MAX_W) sstride = w;
    // r1512: размер сменился (или слой ещё не настроен) — перекалибровка GSU.
    // Первый кадр сессии всегда синхронный (в буфер 0): есть что показать, пока
    // CPU1 заполняет буфер 1 (задержка конвейера ~1 кадр).
    if (!g_cps_hw_scaler_active || w != g_cps_gsu_w || h != g_cps_gsu_h) {
        // Растяжение на всю высоту FB_H=600 с сохранением пропорций (как host_render_frame contain).
        int dh = 600;   // FB_H
        int dw = (w * 600) / h;
        if (dw > 1024) dw = 1024;
        if (dw <= 0) return;
        int dx = (1024 - dw) / 2;
        if (h3_de2_ui_scaler_rect((uint32_t)(uintptr_t)cps_rgb32[0],
                                  (uint32_t)w, (uint32_t)h, 32,
                                  (uint32_t)dx, 0, (uint32_t)dw, (uint32_t)dh) == 0) {
            g_cps_hw_scaler_active = 1;
            g_cps_gsu_w = w;
            g_cps_gsu_h = h;
        } else {
            return;
        }
        // Сброс конвейера: буфер 0 показан («задача 0»), почта на 0. CPU1 в
        // игре простаивает (REQ==DONE), гонки нет — SRAM вне кэшей.
        VIDW_DONE = 0;
        __asm volatile("dsb st" ::: "memory");
        VIDW_REQ = 0;
        g_vidw_shown = 0;
        g_vidw_issued = 0;
        g_vidw_warm = 0;
        g_vidw_stall = 0;
        g_vidw_de2_buf = 0;     // scaler_rect настроил слой на буфер 0
        g_vidw_on = k_vidw_enable && g_cpu1_started;
    }
    if (!g_cps_hw_scaler_active) return;   // fallback host_render_frame (см. call site)
    // Первый кадр сессии всегда синхронный (в буфер 0): есть что показать, пока
    // CPU1 заполняет буфер 1 (задержка конвейера ~1 кадр).
    if (!g_vidw_warm) {
        cps_convert_sync(src, w, h, sstride);
        g_vidw_warm = 1;
        return;
    }
    if (!g_vidw_on) {
        // Синхронный путь (CPU1 не запущен / отказал): как r1512 — конверсия в
        // буфер 0 на core0, DE2 уже настроен на него.
        cps_convert_sync(src, w, h, sstride);
        return;
    }
    // Показ готового кадра — ДО выдачи новой задачи: DE2 успевает уйти на
    // буфер n, и воркер пишет уже невидимый буфер (n+1)&1 (без рваного кадра).
    uint32_t done = VIDW_DONE;
    if (done != g_vidw_shown && done <= g_vidw_issued) {
        cps_show_buf((int)(done & 1));
        g_vidw_shown = done;
        // CPU1 читает pBurnDraw, который следующий кадр перезапишет. Если воркер
        // медленнее половины бюджета кадра, конвейер рвёт картинку — выключаем.
        if (VIDW_US > 8000u) {
            g_vidw_on = 0;
        }
    }
    if (g_vidw_on && VIDW_REQ == VIDW_DONE &&
        VIDW_DONE == g_vidw_shown && g_vidw_issued == g_vidw_shown) {
        // Воркер простаивает и всё показано — выдаём следующий кадр в свободный
        // буфер ((n+1)&1): DE2 показывает показанный буфер (g_vidw_shown&1).
        uint32_t next = g_vidw_issued + 1;
        // pBurnDraw (кэш WB core0) → DRAM: CPU1 читает напрямую (D-cache off).
        usb_cache_clean((uint32_t)(uintptr_t)src,
                        (uint32_t)((size_t)sstride * h * 2u));
        VIDW_SRC     = (uint32_t)(uintptr_t)src;
        VIDW_DST     = (uint32_t)(uintptr_t)cps_rgb32[next & 1];
        VIDW_W       = w;
        VIDW_H       = h;
        VIDW_SSTRIDE = sstride;
        VIDW_FLIP    = g_arc_flip;
        __asm volatile("dsb st" ::: "memory");   // параметры раньше REQ — порядок SRAM
        VIDW_REQ     = next;                     // запуск воркера
        // r1693: страховка на случай кэшируемой SRAM у core0 — числа в DRAM.
        // r1729: 0x28, как в r1727 (:897/:930): 0x80 захватывал линию 0x9040
        // с MMU-флагом 0x9058 (false sharing с CPU1).
        usb_cache_clean(0x9000u, 0x28u);
        g_vidw_issued = next;
        g_vidw_stall = 0;
    } else if (g_vidw_issued != VIDW_DONE) {
        // Задача висит: CPU1 занят (TFT-меню/калибровка) или не в воркере.
        // Три кадра терпим, дальше — синхронный путь до конца сессии.
        if (++g_vidw_stall > 3) {
            g_vidw_on = 0;
            cps_convert_sync(src, w, h, sstride);   // вернёт DE2 на буфер 0
        }
    }
}

// ---- ввод ----
// Логические кнопки P1/P2 — единый источник и для CPS-регистров (CpsInp*),
// и для NEOGEO-массивов (NeoJoy*/NeoButton*), и для Toaplan (по указателям
// из BurnDrvGetInputInfo: у toaplan-драйверов входные массивы static в файлах).
static int g_neo_input = 0;   // активен NEOGEO-драйвер (см. run_cps)
static int g_toa      = 0;    // активен Toaplan-драйвер
static int g_cave     = 0;    // активен Cave-драйвер (ранняя 68K-эра, r0.377)
static int g_sega     = 0;    // активен Sega System 16 (r0.383)
static int g_nam      = 0;    // активен Namco-драйвер (System 1/86/2, Galaxian, Pac-Man, r1612)
static int g_taito    = 0;    // активен Taito-драйвер (misc/F2-классика, r1623)
static int g_de       = 0;    // активен Data East (DEC0: robocop/baddudes/hbarrel, Karnov, r1626)
static int g_psikyo   = 0;    // активен Psikyo PS3 (s1945, tengai, r1627)
static int g_mid      = 0;    // активен Midway T-unit (MK/MK2, r1660)
static int g_irem    = 0;    // активен Irem M72 (rtype/rtype2/imgfight, r1670)
static int g_atari   = 0;    // r1835: Atari System 1 (marble/indytemp/roadblst)
static int g_wil     = 0;    // r1840: Williams 6809 (defender/joust/robotron)
static int g_cap9    = 0;    // r1851: Capcom pre90s (1942/1943/gng/...)
static int s_wil_manual = 0; // r1849: Auto Up / Manual Down — защёлка (PORT_TOGGLE)
static int s_wil_service_prev = 0;
static int s_wil_frames = 0;     // r1885: счётчик кадров для авто-Advance
static int s_wil_adv_frames = 0; // r1885: остаток импульса Advance
static int g_m92     = 0;    // активен Irem M92/M107 (hook/inthunt/rtypeleo, r1793)
static int g_kon     = 0;    // активен Konami 68000 (tmnt/xmen/simpsons/vendetta/gijoe, r1787)
static int g_tec     = 0;    // r1853: активен Technos (ddragon/wwf, HARDWARE_TECHNOS)
static int g_arc2    = 0;    // r1855: Classics Vol. 2 (rygar/popeye/mrdo; r1893: bbros/snowbros)
static int g_rot270  = 0;    // r1857: поворот кадра на 270° (Punch-Out!!)
static int g_sea     = 0;    // r1859: активен Sega System E (fantzn2)
static int g_ssc     = 0;    // r1861: Sega Super Scaler (hangon/enduror/outrun/shangon)
static int g_s32     = 0;    // r1866: Sega System 32 (ga2/radm/spidman/sonic/dbz/dbz2)
static int g_c2      = 0;    // активен Sega System C2 (columns/puyo, r1788)
static int g_s24     = 0;    // активен Sega System 24 (gground/hotrod/bnzabros, r1788)
static int g_sys1    = 0;    // активен Sega System 1 (flicky/myhero/congo, r1799)
static int g_zax     = 0;    // активен Sega Zaxxon (zaxxon/szaxxon/futspy/ixion, r1799)
static int g_arcade  = 0;    // активен Arcade-классика (dkong/invaders, r1800)
static int g_root_arcade = 0; // r1804: корень ROM /roms/arcade — система по папке
static int g_root_atarisy1 = 0; // r1835: корень ROM /roms/AtariST1 (Atari System 1)
static int g_root_atarisy2 = 0; // r1839: корень ROM /roms/AtariST2 (Atari System 2)
static int g_root_williams = 0; // r1840: корень ROM /roms/williams (Williams 6809)
static int g_root_capcom = 0;   // r1851: корень ROM /roms/capcom (Capcom pre90s)
static int g_root_technos = 0;  // r1853: корень ROM /roms/technos (Technos)
static int g_root_classics2 = 0; // r1855: корень ROM /roms/classics2 (Classics Vol. 2)
static int g_root_segae = 0;    // r1859: корень ROM /roms/segae (Sega System E)
static int g_root_sscaler = 0;  // r1861: корень ROM /roms/superscaler (Sega Super Scaler)
static int g_root_segas32 = 0;  // r1866: корень ROM /roms/segas32 (Sega System 32)
static int g_root_atarivec = 0; // r1890: корень ROM /roms/atarivec (Atari Vector)
static int g_vec = 0;           // r1890: активен Atari vector-драйвер (AVG/DVG)
static int g_nam_log_done = 0;   // диагностика name-based ввода: слоты уже напечатаны
static int g_cps_hw_tried = 0;      // попытка поднять DE2 GSU уже была
static int g_cps_scaler_logged = 0; // r1789: путь рендера (hw/sw) выведен в лог

struct HostPad {
    unsigned up, down, left, right, a, b, c, d, start, select, kick1, kick2, kick3, service;
};

// Кэш указателей на входы Toaplan-драйвера (имена стандартные в FBNeo).
struct ToaPad {
    UINT8 *coin[2], *start[2];
    UINT8 *up[2], *down[2], *left[2], *right[2];
    UINT8 *b1[2], *b2[2], *b3[2];
};
static struct ToaPad g_toa_pad;
static void toa_input_cache(void) {
    memset(&g_toa_pad, 0, sizeof(g_toa_pad));
    for (UINT32 i = 0; i < 64; i++) {
        struct BurnInputInfo ii;
        memset(&ii, 0, sizeof(ii));
        BurnDrvGetInputInfo(&ii, i);
        if (!ii.szName || !ii.szName[0]) break;      // конец списка
        if ((ii.nType & 0x01) == 0) continue;        // BIT_DIGITAL
        UINT8* p = ii.pVal;
        if (!p) continue;
        UINT8 pl = (ii.szName[1] == '2') ? 1 : 0;    // "P1 "/"P2 "
        const char* n = ii.szName + 3;
        if      (!strcmp(n, "Up"))      g_toa_pad.up[pl] = p;
        else if (!strcmp(n, "Down"))    g_toa_pad.down[pl] = p;
        else if (!strcmp(n, "Left"))    g_toa_pad.left[pl] = p;
        else if (!strcmp(n, "Right"))   g_toa_pad.right[pl] = p;
        else if (!strcmp(n, "Button 1") || !strcmp(n, "Fire 1")) g_toa_pad.b1[pl] = p;
        else if (!strcmp(n, "Button 2") || !strcmp(n, "Fire 2")) g_toa_pad.b2[pl] = p;
        else if (!strcmp(n, "Button 3") || !strcmp(n, "Fire 3")) g_toa_pad.b3[pl] = p;
        else if (!strcmp(n, "Coin"))    g_toa_pad.coin[pl] = p;
        else if (!strcmp(n, "Start"))   g_toa_pad.start[pl] = p;
    }
}

static void toa_write_input(const HostPad* p1, const HostPad* p2)
{
    struct ToaPad* t = &g_toa_pad;
    const HostPad* p[2] = { p1, p2 };
    for (int pl = 0; pl < 2; pl++) {
        if (t->up[pl])    *t->up[pl]    = p[pl]->up    ? 1 : 0;
        if (t->down[pl])  *t->down[pl]  = p[pl]->down  ? 1 : 0;
        if (t->left[pl])  *t->left[pl]  = p[pl]->left  ? 1 : 0;
        if (t->right[pl]) *t->right[pl] = p[pl]->right ? 1 : 0;
        if (t->b1[pl])    *t->b1[pl]    = p[pl]->a     ? 1 : 0;
        if (t->b2[pl])    *t->b2[pl]    = p[pl]->b     ? 1 : 0;
        if (t->b3[pl])    *t->b3[pl]    = p[pl]->c     ? 1 : 0;
        if (t->coin[pl])  *t->coin[pl]  = p[pl]->select ? 1 : 0;
        if (t->start[pl]) *t->start[pl] = p[pl]->start ? 1 : 0;
    }
}

// r1613: Namco (System 1/86, Galaxian, Pac-Man, Rally X, Mappy, Pac-Land).
// Список входов драйвера читается ЗАНОВО КАЖДЫЙ КАДР: у его входов указатели
// ведут в static-массивы драйвера (DrvJoyN), и кэш, снятый один раз на старте,
// мог остаться пустым — тогда клавиши молча уходили в никуда (r1612).
// Стоимость — ~50 коротких strcmp на кадр, на фоне эмуляции незаметна.
// Имена у этих драйверов разнобойные («P1 Up»/«p1 up», «P1 Coin»/«Coin 1»,
// «P1 Button 1»/«p1 fire 1») — сравнение в нижнем регистре.
// r1624/r1625: шаг аналогового весла за кадр. Драйвер Arkanoid зовёт
// BurnTrackballFrame(0, Analog[0]*1.5, …): значение копится в BurnPaddleX,
// делится на 0x80 и превращается в скорость (кламп 1..0x3f) → счётчик TrackA
// (байт) в DrvInputs[2]. Кривая линейная (BurnTrackballInit → CURVE[i]=i).
// Нужно ~7 отсчётов/кадр на полный ход 256: 7*0x80/1.5 ≈ 0x250; берём 0x280
// с запасом (~0.6 с через весь экран). 0x30 давал 1 отсчёт/кадр — «ползло».
#define ARC_PADDLE_STEP 0x280

// r1697: полярность полей ввода. В FBNeo pVal обычно 1 = нажато, но часть
// драйверов (Galaga: input.ports[].current.bits) стартует с 0xff — там
// нажатие = 0. Полярность определяем по значению поля до первой записи:
// 0 → активная единица, иначе → активный ноль. Сбрасывается на каждую игру.
static UINT8 s_nam_idle[2][16];   // значение «отпущено» для каждого слота (r1818: 16)
static int   s_nam_pol_ready = 0;

static void nam_input_reset(void) {
    memset(s_nam_idle, 0, sizeof(s_nam_idle));
    s_nam_pol_ready = 0;
}

// r1836: поиск подстроки без учёта регистра («P1 Accelerator» → "accelerator").
static int name_has(const char* s, const char* sub)
{
    if (!s || !sub) return 0;
    size_t n = strlen(sub);
    for (; *s; s++) {
        size_t i = 0;
        while (i < n && s[i] &&
               ((s[i] >= 'A' && s[i] <= 'Z') ? (char)(s[i] + 32) : s[i]) == sub[i]) i++;
        if (i == n) return 1;
    }
    return 0;
}

static void nam_write_input(const HostPad* p1, const HostPad* p2)
{
    const HostPad* hp[2] = { p1, p2 };
    UINT8* dst[2][16];  // 0..3 направления, 4..9 B1..B6, 10 Coin, 11 Start,
                        // 12 Service, 13..15 Test Next/Slew Up/Slew Down (r1818)
    INT16* an[2] = { NULL, NULL };   // r1624: аналоговая ось (весло Arkanoid)
    INT16* ped[2] = { NULL, NULL };  // r1836: педаль газа (roadblst Accelerator)
    INT16* ax[2] = { NULL, NULL };   // r1837: ось X джойстика Atari (roadrunn Stick X)
    INT16* ay[2] = { NULL, NULL };   // r1837: ось Y джойстика Atari (roadrunn Stick Y)
    INT16* acc[2] = { NULL, NULL };  // r1861: газ Super Scaler (Z)
    INT16* brk[2] = { NULL, NULL };  // r1861: тормоз Super Scaler (X)
    memset(dst, 0, sizeof(dst));

    for (UINT32 i = 0; i < 96; i++) {
        struct BurnInputInfo ii;
        memset(&ii, 0, sizeof(ii));
        if (BurnDrvGetInputInfo(&ii, i)) break;      // 1 = конец списка
        if (!ii.szName || !ii.szName[0]) break;
        // r1819: маппим по szInfo («p1 up», «service2»), а не по szName
        // («Test Next Line»): у Taito сервисные входы названы только там.
        const char* src = (ii.szInfo && ii.szInfo[0]) ? ii.szInfo : ii.szName;
        if (!src || !src[0]) break;
        const int is_dig = (ii.nType & BIT_DIGITAL) != 0;
        const int is_rel = (ii.nType & BIT_ANALOG_REL) != 0;
        if (!is_dig && !is_rel) continue;            // DIP и абсолютные оси — не сюда
        UINT8* p = ii.pVal;
        if (!p) continue;

        char nm[64];
        int k = 0;
        for (const char* s = src; *s && k < (int)sizeof(nm) - 1; s++)
            nm[k++] = (*s >= 'A' && *s <= 'Z') ? (char)(*s + 32) : *s;
        nm[k] = 0;

        int pl = -1, slot = -1;
        const char* base = nm;
        if (nm[0] == 'p' && (nm[1] == '1' || nm[1] == '2') && nm[2] == ' ') {
            pl = nm[1] - '1';
            base = nm + 3;
        }

        // r1624: у Arkanoid весло объявлено BIT_ANALOG_REL («p1 right / left» →
        // Analog[0]); цифровой хост крутит ось шагом за кадр по left/right.
        if (is_rel) {
            // r1861: Super Scaler — руль (Steering), газ (Accelerate), тормоз (Brake),
            // наклон (Bank) объявлены как BIT_ANALOG_REL; раскладываем по осям.
            if (g_ssc && pl >= 0) {
                if (name_has(ii.szName, "steering")) { if (!an[pl]) an[pl] = (INT16*)p; }
                else if (name_has(ii.szName, "accelerate")) { if (!acc[pl]) acc[pl] = (INT16*)p; }
                else if (name_has(ii.szName, "brake")) { if (!brk[pl]) brk[pl] = (INT16*)p; }
                else if (name_has(ii.szName, "bank")) { if (!ay[pl]) ay[pl] = (INT16*)p; }
                continue;
            }
            // r1836: педаль газа (Road Blasters: «P1 Accelerator») объявлена
            // относительной осью, но игра читает её как кнопку через
            // ProcessAnalog(INPUT_MIGHTBEDIGITAL): полный газ = 0xffff.
            if (pl >= 0 && (name_has(ii.szName, "accelerator") || name_has(ii.szName, "pedal"))) {
                if (!ped[pl]) ped[pl] = (INT16*)p;
            } else if (pl >= 0 && name_has(ii.szName, "stick y")) {
                if (!ay[pl]) ay[pl] = (INT16*)p;
            } else if (pl >= 0 && name_has(ii.szName, "stick x")) {
                if (!ax[pl]) ax[pl] = (INT16*)p;
            } else if (pl >= 0 && !an[pl]) {
                an[pl] = (INT16*)p;
            }
            continue;
        }

        if      (!strcmp(base, "up"))       slot = 0;
        else if (!strcmp(base, "down"))     slot = 1;
        else if (!strcmp(base, "left"))     slot = 2;
        else if (!strcmp(base, "right"))    slot = 3;
        else if (!strcmp(base, "button 1") || !strcmp(base, "fire 1")) slot = 4;
        else if (!strcmp(base, "button 2") || !strcmp(base, "fire 2")) slot = 5;
        else if (!strcmp(base, "button 3") || !strcmp(base, "fire 3")) slot = 6;
        else if (!strcmp(base, "button 4") || !strcmp(base, "fire 4")) slot = 7;
        else if (!strcmp(base, "button 5") || !strcmp(base, "fire 5")) slot = 8;
        else if (!strcmp(base, "button 6") || !strcmp(base, "fire 6")) slot = 9;
        // r1697: кнопка без номера и буквой («P1 Fire», «P1 Button A»).
        else if (!strcmp(base, "button") || !strcmp(base, "fire") ||
                 !strcmp(base, "button a")) slot = 4;
        else if (!strcmp(base, "button b")) slot = 5;
        else if (!strcmp(base, "button c")) slot = 6;
        // r1663: T-unit (MK/MK2) объявляет удары словами, без «Button N».
        else if (!strcmp(base, "high punch") || !strcmp(base, "punch")) slot = 4;
        else if (!strcmp(base, "block"))    slot = 5;
        else if (!strcmp(base, "high kick") || !strcmp(base, "kick")) slot = 6;
        else if (!strcmp(base, "low punch"))  slot = 7;
        else if (!strcmp(base, "low kick"))   slot = 8;
        else if (!strcmp(base, "block 2"))    slot = 9;
        else if (!strcmp(base, "coin"))     slot = 10;
        else if (!strcmp(base, "start"))    slot = 11;
        else if (!strcmp(base, "service") || !strcmp(base, "service mode")) slot = 12;
        // r1818: setup-экраны Qix/Zoo Keeper — Test Next Line / Slew Up/Down.
        // A/B/C панели: C — следующая строка, A/B — перебор значения.
        else if (!strcmp(base, "service2")) slot = 13;
        else if (!strcmp(base, "service3")) slot = 14;
        else if (!strcmp(base, "service4")) slot = 15;
        // r1842: служебный вход Williams «Advance» тоже надо записывать,
        // иначе он остаётся 0 = зажат (active low) и на старте открывает
        // сервисное меню. Кнопок на нём нет — всегда отпущен.
        // r1865: «Tilt» не мапим вовсе: он садился в slot 15, а тот жмётся
        // кнопкой C — на всех Taito C давала tilt/сброс.
        else if (!strcmp(base, "diag")) slot = 13;

        // r1614: в galaxian-семействе (Amidar, Galaga, Kingball, Galaxian) имена
        // идут без префикса игрока: «Up»/«Fire 1» — это P1, а P2 там
        // «Up (Cocktail)» (его не маппим: на панели один игрок).
        // r1697: монета/старт/сервис с суффиксом — «Coin 1», «Coin A», «Bill 1»,
        // «Start 2», «Start 1 / Fire 1», «Service 1». Во всех аркадах нашего
        // хоста Coin = S, Start = Enter, Service = T; раньше эти входы уезжали
        // в kick1/kick2 (монета срабатывала на T/5/6). Номер/буква — игрок.
        if (slot < 0) {
            const char* sfx = NULL;
            if      (!strncmp(nm, "coin ", 5))    { slot = 10; sfx = nm + 5; }
            else if (!strncmp(nm, "bill ", 5))    { slot = 10; sfx = nm + 5; }
            else if (!strncmp(nm, "start ", 6))   { slot = 11; sfx = nm + 6; }
            else if (!strncmp(nm, "service ", 8)) { slot = 12; sfx = nm + 8; }
            if (sfx) {
                if (sfx[0] >= '1' && sfx[0] <= '2') pl = sfx[0] - '1';
                else if (sfx[0] == 'a') pl = 0;
                else if (sfx[0] == 'b') pl = 1;
                else pl = 0;               // без номера — первый игрок
            }
        }

        if (pl < 0 && slot >= 0) pl = 0;

        if (pl > 1) continue;                        // r1697: P3/P4 не поддерживаем
        if (pl < 0 || slot < 0) continue;
        if (!dst[pl][slot]) dst[pl][slot] = p;       // первый найденный
    }

    // r1697: снимок «отпущенного» значения до первой записи — по нему узнаём
    // полярность поля (0 → активная 1, 0xff → активный 0, как у Galaga).
    // Только Namco: у проверенных CPS/DataEast/Toaplan полярность всегда
    // активная единица, их поведение не трогаем.
    if (g_nam && !s_nam_pol_ready) {
        for (int pl = 0; pl < 2; pl++)
            for (int s = 0; s < 16; s++)
                if (dst[pl][s]) s_nam_idle[pl][s] = *dst[pl][s];
        s_nam_pol_ready = 1;
    }

    for (int pl = 0; pl < 2; pl++) {
         unsigned v[16] = { hp[pl]->up, hp[pl]->down, hp[pl]->left, hp[pl]->right,
                            hp[pl]->a, hp[pl]->b, hp[pl]->c,
                            hp[pl]->kick1, hp[pl]->kick2, hp[pl]->kick3,
                            hp[pl]->select, hp[pl]->start, hp[pl]->service,
                            hp[pl]->a, hp[pl]->b, hp[pl]->c };
        // r1860/r1863/r1867: Sega System E, Super Scaler и System 32 — вход
        // «Service Mode»/«Diagnostics» (szInfo "diag") попадал в slot 13, а он
        // жмётся игровой кнопкой A (Z): Z открывал тест. Даём diag Service (T).
        if (g_sea || g_ssc || g_s32) { v[13] = hp[pl]->service; v[14] = 0; v[15] = 0; }
        // r1624: кадр переворачивается на 180° (BDF_ORIENTATION_FLIPPED) —
        // направления зеркалим, иначе «вверх» уводит вниз.
        if (g_arc_flip) {
            unsigned t;
            t = v[0]; v[0] = v[1]; v[1] = t;
            t = v[2]; v[2] = v[3]; v[3] = t;
        }
        for (int s = 0; s < 16; s++) {
            if (!dst[pl][s]) continue;
            if (g_nam) {
                UINT8 idle = s_nam_idle[pl][s];
                *dst[pl][s] = v[s] ? (idle ? 0 : 1) : idle;   // r1697: полярность
            } else if (g_wil) {
                /* r1849: «Auto Up / Manual Down» в MAME — PORT_TOGGLE:
                   каждое нажатие T переключает режим, а не удерживает его.
                   Без защёлки из сервисного меню Defender не выйти. */
                int pressed = hp[pl]->service ? 1 : 0;
                if (pl == 0) {
                    if (pressed && !s_wil_service_prev) s_wil_manual ^= 1;
                    s_wil_service_prev = pressed;
                    // r1885: свежий NVRAM — Williams показывает «FACTORY
                    // SETTINGS RESTORED» и ждёт Advance (diag/slot 13).
                    // Через 5 с после старта один раз жмём Advance (8 кадров),
                    // чтобы выйти в аттракт без сервисной панели.
                    s_wil_frames++;
                    if (s_wil_frames == 300) s_wil_adv_frames = 8;
                    if (s_wil_adv_frames > 0) s_wil_adv_frames--;
                }
                if (s == 12)      *dst[pl][s] = (pl == 0) ? s_wil_manual : 0;
                else if (s == 13) *dst[pl][s] = (hp[pl]->kick3 ||
                                                 (pl == 0 && s_wil_adv_frames > 0)) ? 1 : 0;
                else if (s >= 14) *dst[pl][s] = 0;
                else              *dst[pl][s] = v[s] ? 1 : 0;
            } else {
                *dst[pl][s] = v[s] ? 1 : 0;
            }
        }
        // Весло: дельта за кадр (драйвер интегрирует её сам).
        // Весло/аналог: Atari System 1/2 (r1837) и Williams (r1846: у
        // Sinistar Stick X/Y — BIT_ANALOG_REL через 49-way PIA).
        if (g_atari || g_wil) {
            // r1837: Atari System 1 читает оси как обычный аналог (ProcessAnalog
            // без LINEAR, ±0x3f0 = полный ход): джойстик roadrunn — X и Y,
            // руль roadblst — ось X.
            INT16 x = (INT16)((hp[pl]->right ? 0x3f0 : 0) - (hp[pl]->left ? 0x3f0 : 0));
            // r1838: у roadrunn «вверх» — отрицательное значение оси Y
            // (проверено на стенде: r1837 давал зеркальное управление).
            INT16 y = (INT16)((hp[pl]->down ? 0x3f0 : 0) - (hp[pl]->up ? 0x3f0 : 0));
            if (ax[pl]) *ax[pl] = x;
            if (ay[pl]) *ay[pl] = y;
            if (an[pl]) *an[pl] = x;
        } else if (g_vec) {
            // r1892: Atari vector: Star Wars — Stick X/Y (DrvAnalogPort0/1,
            // дельта для BurnGunMakeInputs, 0x400 ≈ 4 px/кадр); Tempest —
            // Spinner (Analog[0], лежит в an[pl]). Без этой ветки оси Star Wars
            // не писались вовсе.
            INT16 x = (INT16)(((int)hp[pl]->right - (int)hp[pl]->left) * 0x400);
            INT16 y = (INT16)(((int)hp[pl]->down - (int)hp[pl]->up) * 0x400);
            if (ax[pl]) *ax[pl] = x;
            if (ay[pl]) *ay[pl] = y;
            if (an[pl]) *an[pl] = (INT16)(((int)hp[pl]->right - (int)hp[pl]->left) * ARC_PADDLE_STEP);
        } else if (an[pl]) {
            int d = (int)hp[pl]->right - (int)hp[pl]->left;
            *an[pl] = (INT16)(d * ARC_PADDLE_STEP);
        }
        // r1836: педаль газа — ось как кнопка: газ на A/B/C (или пад A).
        if (ped[pl])
            *ped[pl] = (hp[pl]->a || hp[pl]->b || hp[pl]->c) ? (INT16)-1 : 0;
        // r1861: Super Scaler — газ Z/C, тормоз X (крайние значения оси, как
        // roadblst) и наклон up/down шагом руля.
        if (g_ssc) {
            if (ay[pl]) *ay[pl] = (INT16)(((int)hp[pl]->down - (int)hp[pl]->up) * ARC_PADDLE_STEP);
            if (acc[pl]) *acc[pl] = (hp[pl]->a || hp[pl]->c) ? (INT16)-1 : 0;
            if (brk[pl]) *brk[pl] = hp[pl]->b ? (INT16)-1 : 0;
        }
    }

    // Диагностика: один раз на игру — сколько слотов входа реально нашлось.
    if (!g_nam_log_done) {
        g_nam_log_done = 1;
        int n1 = 0, n2 = 0;
        for (int s = 0; s < 10; s++) { n1 += dst[0][s] != 0; n2 += dst[1][s] != 0; }
        printf("ARC in: %s hw=%08X slots P1 %d/10 P2 %d/10\n",
               BurnDrvGetTextA(DRV_NAME), (unsigned)BurnDrvGetHardwareCode(), n1, n2);
    }
}


static void host_update_input(void)
{
    memset(CpsInp001, 0, sizeof(CpsInp001));
    memset(CpsInp000, 0, sizeof(CpsInp000));
    memset(CpsInp018, 0, sizeof(CpsInp018));
    memset(CpsInp011, 0, sizeof(CpsInp011));
    memset(CpsInp020, 0, sizeof(CpsInp020));
    memset(CpsInp021, 0, sizeof(CpsInp021));
    memset(CpsInp010, 0, sizeof(CpsInp010));
    if (g_neo_input) {
        memset(NeoJoy1, 0, 8); memset(NeoJoy2, 0, 8);
        memset(NeoButton1, 0, 32); memset(NeoButton2, 0, 8);
        NeoDiag[0] = 0;
    }

    // Клавиатура: usb_kbd_get_raw возвращает текущее УДЕРЖИВАЕМОЕ состояние.
    uint8_t keys[8];
    int n = usb_kbd_get_raw(keys, 8);

    HostPad p1 = {}, p2 = {};

    // P1 — ремап-платформа CPS-1
    p1.up     = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_UP,     keys, n);
    p1.down   = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_DOWN,   keys, n);
    p1.left   = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_LEFT,   keys, n);
    p1.right  = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_RIGHT,  keys, n);
    p1.a      = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_A,      keys, n);
    p1.b      = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_B,      keys, n);
    p1.c      = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_C,      keys, n);
    p1.select = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_SELECT, keys, n);   // Coin
    p1.start  = remap_kbd_pressed(REMAP_PLAT_CPS1, BTN_START,  keys, n);

    // Хардкод-клавиши (классика MAME) + P2 на WASD/JKL
    for (int i = 0; i < n; i++) {
        switch (keys[i]) {
            case 30:          p1.start  = 1; break;   // 1 = Start
            // r1614: Numpad5 — HID 0x5D (93), а не 0x5B (91 = Numpad3):
            // с 91 монета на цифровой клавиатуре не работала никогда.
            case 34: case 93: p1.select = 1; break;   // 5 / Numpad5 = Coin
            case 20:          p1.kick1  = 1; break;   // Q = Kick weak (CPS-2)
            case 8:           p1.kick2  = 1; break;   // E = Kick med
            case 21:          p1.kick3  = 1; break;   // R = Kick strong
            case 25:          p1.d      = 1; break;   // V = NEO Button D
            case 23:          p1.service = 1; break; // T = Service/Test (меню настроек автомата)
            case 26: p2.up    = 1; break;             // W
            case 22: p2.down  = 1; break;             // S
            case 4:  p2.left  = 1; break;             // A
            case 7:  p2.right = 1; break;             // D
            case 13: p2.a     = 1; break;             // J
            case 14: p2.b     = 1; break;             // K
            case 15: p2.c     = 1; break;             // L
            case 31: p2.start = 1; break;             // 2 = Start
            case 35: p2.select = 1; break;            // 6 = Coin
        }
    }

    // Sega-пад: НЕ МЕНЯТЬ прямое чтение — только pad_scan_combined() раз в кадр,
    // без фильтров/дебаунса на хосте. scan сам НЕ ощущается надёжным и уже
    // внутренне фильтрует фазы (тайминги эмпирические, sega_pad.c — отдельная
    // зона). Попытки фильтровать на хосте ломали ввод: usb_pad (3 скана)
    // глотал короткие X/Y/Z, «пересечение двух сканов» (r0.301) убивало пад
    // вовсе из-за кадрового интервала 16 мс.
    uint16_t sp = pad_scan_combined();
    if (sp & SP_UP)    p1.up     = 1;
    if (sp & SP_DOWN)  p1.down   = 1;
    if (sp & SP_LEFT)  p1.left   = 1;
    if (sp & SP_RIGHT) p1.right  = 1;
    if (sp & SP_A)     p1.a      = 1;
    if (sp & SP_B)     p1.b      = 1;
    if (sp & SP_C)     p1.c      = 1;
    if (sp & SP_START) p1.start  = 1;
    if (sp & SP_X)     p1.select = 1;   // Coin
    if (sp & 0x0800) p1.select = 1;   // Mode/плата Select -> Coin (r731: 8-кноп. плата даёт Select на 0x800)
    if (sp & SP_Y)     p1.kick1  = 1;
    if (sp & SP_Z)     p1.kick2  = 1;

    // --- CPS-1/2 регистры ---
    if (p1.up)     CpsInp001[3] = 1;
    if (p1.down)   CpsInp001[2] = 1;
    if (p1.left)   CpsInp001[1] = 1;
    if (p1.right)  CpsInp001[0] = 1;
    if (p1.a)      CpsInp001[4] = 1;
    if (p1.b)      CpsInp001[5] = 1;
    if (p1.c)      CpsInp001[6] = 1;
    if (p1.select) { CpsInp018[0] = 1; CpsInp020[4] = 1; }   // Coin
    if (p1.start)  { CpsInp018[4] = 1; CpsInp020[0] = 1; }   // Start
    if (p1.kick1)  CpsInp011[0] = 1;
    if (p1.kick2)  CpsInp011[1] = 1;
    if (p1.kick3)  CpsInp011[2] = 1;
    if (p2.up)     CpsInp000[3] = 1;
    if (p2.down)   CpsInp000[2] = 1;
    if (p2.left)   CpsInp000[1] = 1;
    if (p2.right)  CpsInp000[0] = 1;
    if (p2.a)      CpsInp000[4] = 1;
    if (p2.b)      CpsInp000[5] = 1;
    if (p2.c)      CpsInp000[6] = 1;
    if (p2.start)  { CpsInp018[5] = 1; CpsInp020[1] = 1; }
    if (p2.select) { CpsInp018[1] = 1; CpsInp020[5] = 1; }

    // --- NEOGEO/MVS ---
    if (g_neo_input) {
        if (p1.up)     NeoJoy1[0] = 1;
        if (p1.down)   NeoJoy1[1] = 1;
        if (p1.left)   NeoJoy1[2] = 1;
        if (p1.right)  NeoJoy1[3] = 1;
        if (p1.a)      NeoJoy1[4] = 1;
        if (p1.b)      NeoJoy1[5] = 1;
        if (p1.c)      NeoJoy1[6] = 1;
        if (p1.d)      NeoJoy1[7] = 1;
        if (p1.start)  NeoButton1[0] = 1;
        if (p1.kick1)  NeoButton2[2] = 1;   // Service
        if (p1.select) NeoButton2[0] = 1;   // P1 Coin
        if (p2.up)     NeoJoy2[0] = 1;
        if (p2.down)   NeoJoy2[1] = 1;
        if (p2.left)   NeoJoy2[2] = 1;
        if (p2.right)  NeoJoy2[3] = 1;
        if (p2.a)      NeoJoy2[4] = 1;
        if (p2.b)      NeoJoy2[5] = 1;
        if (p2.c)      NeoJoy2[6] = 1;
        if (p2.start)  NeoButton1[2] = 1;
        if (p2.select) NeoButton2[1] = 1;   // P2 Coin
    }

    // --- Toaplan/Cave/Sega: пишем по указателям входа драйвера ---
    if (g_toa || g_cave || g_sega)
        toa_write_input(&p1, &p2);

    // --- Namco/Taito/Data East/Psikyo: по списку входов драйвера каждый кадр ---
    if (g_nam || g_taito || g_de || g_psikyo || g_mid || g_irem || g_m92 || g_kon || g_tec || g_arc2 || g_sea || g_ssc || g_s32 || g_vec || g_c2 || g_s24 || g_sys1 || g_zax || g_arcade || g_atari || g_wil || g_cap9) nam_write_input(&p1, &p2);
}

// снять суффикс .zip/.ZIP
static void strip_zip_ext(char* s)
{
    size_t l = strlen(s);
    if (l >= 4 && (strcasecmp(s + l - 4, ".zip") == 0)) s[l - 4] = 0;
}

// ---- точка входа из rom_browser (emu.h) ----
// r1615: DIP-переключатели. Хост их никогда не выставлял — все DrvDips
// оставались нулями, а у Namco 0 в DIP0 = «Service Mode: On» (бит 0x80),
// поэтому игры стартовали в сервисном меню «настроек автомата» и не игрались.
// Дефолты берём из таблицы драйвера: строки с nFlags == 0xFF, где nInput —
// индекс входа BIT_DIPSWITCH, а его pVal и есть байт DrvDips. Маску применяем
// накопительно: в одном байте может быть несколько групп переключателей.
static void arc_dip_defaults(void)
{
    struct BurnDIPInfo bdi;
    INT32 dip_base = 0;
    for (UINT32 i = 0; BurnDrvGetDIPInfo(&bdi, i) == 0; i++) {
        // r1616: строка DIP_OFFSET (nFlags 0xF0) задаёт индекс первого
        // DIP-входа, а nInput в строках дефолтов отсчитывается ОТ НЕГО — так же,
        // как nDIPOffset в burner FBNeo. Без этого у galaga (offset 0x0B) и
        // System 2 (offset 0x14) дефолты писались в чужие входы, DIP оставались
        // нулями → «Service Mode: On» и меню настроек на старте.
        if (bdi.nFlags == 0xF0) { dip_base = bdi.nInput; continue; }
        if (bdi.nFlags != 0xFF || bdi.nInput < 0) continue;
        struct BurnInputInfo bii;
        memset(&bii, 0, sizeof(bii));
        if (BurnDrvGetInputInfo(&bii, (UINT32)(dip_base + bdi.nInput))) continue;
        if (!bii.pVal || bii.nType != BIT_DIPSWITCH) continue;
        *bii.pVal = (UINT8)((*bii.pVal & ~bdi.nMask) | (bdi.nSetting & bdi.nMask));
    }
}

// rom/size НЕ используются: элемент браузера = папка игры или zip-файл,
// host сам читает ROM-сет по имени (rom_name).
// BurnLibInit/BurnGameListInit НЕ вызываются: они копируют короткие имена
// драйверов в malloc-блоки и переписывают pDriver[i]->szShortName на них;
// эти копии затирались после пары запусков игр (имена становились пустыми,
// BurnDrvGetIndex переставал находить драйверы). Вместо этого оставляем
// pDriver[i]->szShortName константными строками rodata и выставляем
// nBurnDrvCount = CPS_DRV_COUNT один раз.

// r1776: адаптивный ресемплер звука. Драйвер отдаёт n сэмплов за
// эмулированный кадр; если реальный кадр длиннее номинала (fps ниже), кольцо
// I2S пустеет. Тянем блок линейно до 48000*dt реального времени: звук идёт
// синхронно с игрой (лёгкое понижение тона при просадке), кольцо не пустеет.
// r1795: потолок растяжения поднят с +25% до +50% (кадры до 25 мс), dt
// ограничен 30 мс — иначе пауза растягивала блок и тон уезжал в разы.
static int16_t s_rs_buf[2 * 2600];
static uint32_t s_last_audio_us;

static void host_audio_push(const int16_t* src, int n)
{
    if (!src || n <= 1) return;

    uint32_t now = h3_hs_timer_lo_us();
    uint32_t dt = s_last_audio_us ? (now - s_last_audio_us) : (uint32_t)emu_period_us;
    // r1795: пауза/лаг не должны растягивать блок в разы — потолок 30 мс
    // (при 60 Гц это 1440 пар, выше любого реального кадра M92/M107).
    if (dt > 30000u) dt = 30000u;
    s_last_audio_us = now;

    int target = (int)(((uint64_t)48000u * (uint64_t)dt + 500000u) / 1000000u);
    int lo = n - (n >> 3);          // -12.5%
    int hi = n + (n >> 1);          // +50%: кадры до 25 мс без недолива
    if (target < lo) target = lo;
    if (target > hi) target = hi;
    if (target < 2) target = 2;

    if (target == n) {
        i2s_push_block(src, (uint32_t)n);
        return;
    }

    uint32_t step = ((uint32_t)(n - 1) << 16) / (uint32_t)(target - 1);
    uint32_t pos = 0;
    for (int i = 0; i < target; i++) {
        uint32_t idx = pos >> 16;
        uint32_t frac = pos & 0xffffu;
        uint32_t idx2 = (idx + 1 < (uint32_t)n) ? idx + 1 : (uint32_t)n - 1;
        int32_t l0 = src[2 * idx],  r0 = src[2 * idx + 1];
        int32_t l1 = src[2 * idx2], r1 = src[2 * idx2 + 1];
        s_rs_buf[2 * i]     = (int16_t)(l0 + (int32_t)(((int64_t)(l1 - l0) * frac) >> 16));
        s_rs_buf[2 * i + 1] = (int16_t)(r0 + (int32_t)(((int64_t)(r1 - r0) * frac) >> 16));
        pos += step;
    }
    i2s_push_block(s_rs_buf, (uint32_t)target);
}

static void run_cps(const char* root, const uint8_t* rom, uint32_t size, const char* rom_name)
{
    (void)rom; (void)size;
    // r1804: систему задаёт папка ROM: /roms/arcade (dkong/invaders) или
    // /roms/namco (digdug/skykid/rallyx — тот же HARDWARE_MISC_PRE90S).
    g_root_arcade = (root && !strcmp(root, "/roms/arcade")) ? 1 : 0;
    // r1835: Atari System 1 живёт в /roms/AtariST1, но помечен в FBNeo как
    // HARDWARE_MISC_PRE90S (тот же код, что Namco) — различаем по папке.
    g_root_atarisy1 = (root && !strcmp(root, "/roms/AtariST1")) ? 1 : 0;
    g_root_atarisy2 = (root && !strcmp(root, "/roms/AtariST2")) ? 1 : 0;
    // r1840: Williams 6809 (defender/joust/robotron/sinistar/bubbles) — тот же
    // HARDWARE_MISC_PRE90S; система определяется папкой ROM.
    g_root_williams = (root && !strcmp(root, "/roms/williams")) ? 1 : 0;
    g_root_capcom = (root && !strcmp(root, "/roms/capcom")) ? 1 : 0;
    g_root_technos = (root && !strcmp(root, "/roms/technos")) ? 1 : 0;
    g_root_classics2 = (root && !strcmp(root, "/roms/classics2")) ? 1 : 0;
    g_root_segae = (root && !strcmp(root, "/roms/segae")) ? 1 : 0;
    g_root_sscaler = (root && !strcmp(root, "/roms/superscaler")) ? 1 : 0;
    g_root_segas32 = (root && !strcmp(root, "/roms/segas32")) ? 1 : 0;
    g_root_atarivec = (root && !strcmp(root, "/roms/atarivec")) ? 1 : 0;
    emu_prepare();
    emulog_begin("ARC");
    emulog_field("ARC", "sys", "%s", root);
    emulog_field("ARC", "rom", "%s", rom_name ? rom_name : "?");
    // r1183: CPS1 пишет в FB_ADDR напрямую — двойная буферизация не участвует.
    fb_flip_set(0);

    if (!rom_name || !rom_name[0]) {
        emulog_field("ARC", "init", "FAILED: no game name");
        emulog_end("ARC");
        emu_audio_stop();   /* r1278: emu_prepare уже включил кольцо/замер */
        return;
    }

    char game[FAT_NAME_LEN];
    int gl = 0;
    for (const char* s = rom_name; *s && gl < FAT_NAME_LEN - 1; s++) game[gl++] = *s;
    game[gl] = 0;
    strip_zip_ext(game);
    // FAT отдаёт имена регистром как на диске (KOD/3WONDERS), а BurnDrvGetIndex
    // сравнивает регистрозависимо — приводим к нижнему.
    for (char* s = game; *s; s++) if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + 32);

    // путь ROM-источников (root = "/roms/cps1", "/roms/cps2" или "/roms/neogeo")
    g_dir[0] = 0; g_zip_data = NULL; g_zip_size = 0;
    g_parent_dir[0] = 0; g_parent_zip[0] = 0; g_zip_parent_data = NULL; g_zip_parent_size = 0;
    snprintf(g_dir, sizeof(g_dir), "%s/%s", root, game);
    snprintf(g_bios_dir, sizeof(g_bios_dir), "%s/neogeo", root);
    snprintf(g_bios_zip, sizeof(g_bios_zip), "%s/neogeo.zip", root);

    static int g_lib_inited = 0;
    if (!g_lib_inited) {
        nBurnDrvCount = CPS_DRV_COUNT;
        g_lib_inited = 1;
    }

    int idx = BurnDrvGetIndex(game);
    if (idx < 0) {
        // r1786: причина — в emulog (ниже), отдельная printf была дублем.
        fb_clear();
        fb_text_center("CPS-1: unknown game", 200, 2, 0x00FF4444);
        fb_text_center(game, 240, 2, 0x00FFFFFF);
        fb_flush();
        emulog_field("ARC", "init", "FAILED: no driver");
        emulog_end("ARC");
        emu_audio_stop();   /* r1278 */
        return;
    }
    nBurnDrvActive = (UINT32)idx;

    // прогресс-бар загрузки
    strncpy(g_load_name, game, sizeof(g_load_name) - 1);
    g_load_name[sizeof(g_load_name) - 1] = 0;
    s_prog_done = 0;
    s_prog_total = 0;

    // Родитель (для клонов): недостающие ROM ищем в папке/zip родителя
    {
        char* parent = BurnDrvGetTextA(DRV_PARENT);
        if (parent && parent[0] && strcmp(parent, game) != 0) {
            snprintf(g_parent_dir, sizeof(g_parent_dir), "%s/%s", root, parent);
            snprintf(g_parent_zip, sizeof(g_parent_zip), "%s/%s.zip", root, parent);
        }
    }

    // zip игры — целиком в буфер (браузер ROM_BUF больше не использует)
    char zipname[FAT_NAME_LEN];
    snprintf(zipname, sizeof(zipname), "%s.zip", game);
    fat_entry_t zf;
    int have_zip = fat_find(root, zipname, &zf) && zf.size > 0;
    if (have_zip && (uint32_t)zf.size > ZIP_MAX_BIG) have_zip = 0;
    if (have_zip) {
        uint8_t* zbuf = ((uint32_t)zf.size <= ZIP_MAX) ? ZIP_BUF1 : ZIP_BUF_BIG;
        load_progress("(zip)");   // чтение большого архива может идти секунды
        if (fat_read_file(&zf, 0, zbuf, (uint32_t)zf.size) >= 0) {
            g_zip_data = zbuf;
            g_zip_size = (uint32_t)zf.size;
        }
    }
    // zip родителя — во второй буфер (только если есть и отличается)
    if (g_parent_zip[0]) {
        snprintf(zipname, sizeof(zipname), "%s.zip", BurnDrvGetTextA(DRV_PARENT));
        fat_entry_t pf;
        if (fat_find(root, zipname, &pf) && pf.size > 0 && (uint32_t)pf.size <= ZIP_MAX2) {
            if (fat_read_file(&pf, 0, ZIP_BUF2, (uint32_t)pf.size) >= 0) {
                g_zip_parent_data = ZIP_BUF2;
                g_zip_parent_size = (uint32_t)pf.size;
            }
        }
    }

    // BIOS-zip (NEOGEO): neogeo.zip лежит в корне системы; грузим во второй
    // буфер, если он не занят родительским zip (у NEOGEO нет родительских клонов).
    if (!g_zip_parent_data && g_bios_zip[0]) {
        fat_entry_t bf;
        if (fat_find(root, "neogeo.zip", &bf) && bf.size > 0 && (uint32_t)bf.size <= ZIP_MAX2) {
            load_progress("(bios)");
            if (fat_read_file(&bf, 0, ZIP_BUF2, (uint32_t)bf.size) >= 0) {
                g_bios_zip_data = ZIP_BUF2;
                g_bios_zip_size = (uint32_t)bf.size;
            }
        }
    }

    if (check_romset(game)) {
        // r1786: причина — в emulog (ниже), отдельная printf была дублем.
        fb_clear();
        fb_text_center("CPS: ROM set incomplete", 210, 2, 0x00FF4444);
        fb_text_center(game, 250, 2, 0x00FFFFFF);
        fb_flush();
        emulog_field("ARC", "init", "FAILED: romset");
        emulog_end("ARC");
        return;
    }

    load_progress("");   // старт загрузки ROM (прогресс пойдёт по слотам)

    // кадровый буфер FBNeo
    pBurnDraw = (UINT8*)g_frame;
    nBurnPitch = CPS1_W * 2;
    nBurnBpp = 2;

    // r607: звук FBNeo на I2S. Драйверы рендерят звук ТОЛЬКО если
    // pBurnSoundOut не NULL (иначе всё за if(pBurnSoundOut)). Ставим
    // 48 кГц стерео (пары int16), буфер на nBurnSoundLen (≈ nBurnFPS*?).
    // nBurnSoundLen заполняется в BurnDrvInit по nBurnSoundRate/nBurnFPS.
    static int16_t cps_snd[4096];
    nBurnSoundRate = 48000;
    pBurnSoundOut = cps_snd;
    // r1357: FBNeo отдаёт уже DC-свободный поток (микшер чипов), поэтому
    // ФВЧ 119 Гц (shift=6) только срезал бас аркадной музыки — «плохой звук».
    // shift=9 → fc = 48000/(512·2π) ≈ 15 Гц: DC/инфразвук давится, низ
    // остаётся. Для аркад это безопасно (в отличие от NGP/CPC, где DC есть).
    i2s_dc_shift_set(9);
    // r1637: включаем итоговую статистику ring→FIFO (emu_audio_stop напечатает
    // AUDIO-END: fill=.. drop=.. under=..) — проверяем версию «рвётся со
    // временем из-за переполнения кольца»: 810 пар/кадр при 59.3 Гц дают
    // ~48 030 пар/с против 48 000 у I2S.
    i2s_audio_diag_set(1);
    // r944: target кольца адаптивный (emu_throttle) — не хардкодим.

    BurnExtLoadRom = host_ext_load_rom;
    BurnHighCol = host_high_col;   // иначе вендорный filler даёт белый экран

    // r1615: флаги систем считаем ДО BurnDrvInit — от них зависит DIP-профиль
    // (драйвер читает DIP в DrvDoReset внутри init). Код железа доступен сразу
    // после выбора драйвера.
    // ВАЖНО: проверять по ТОЧНОМУ публичному коду, а не по `& HARDWARE_SNK_NEOGEO`:
    // HARDWARE_SNK_NEOGEO (0x05010000) пересекается по битам с
    // HARDWARE_CAPCOM_CPS2 (0x07010000) и CPS1 (0x01010000) — из-за этого
    // CPS-игры определялись как NEOGEO и брали чужой pitch/ширину
    // (dimahoo: 384-кадр читался как 304 → верх внизу, полосы).
    INT32 hw = BurnDrvGetHardwareCode() & HARDWARE_PUBLIC_MASK;
    g_neo_input = (hw == HARDWARE_SNK_NEOGEO || hw == HARDWARE_SNK_MVS ||
                   hw == HARDWARE_SNK_NEOCD  || hw == HARDWARE_SNK_DEDICATED_PCB) ? 1 : 0;
    g_toa = ((BurnDrvGetHardwareCode() & 0xFF000000) == HARDWARE_PREFIX_TOAPLAN) ? 1 : 0;
    g_cave = ((BurnDrvGetHardwareCode() & 0xFF000000) == HARDWARE_PREFIX_CAVE) ? 1 : 0;
    // r1788: Sega System C2 (HARDWARE_SEGA_MISC = 0x030Axxxx) и System 24
    // (0x030Bxxxx) идут с префиксом SEGA, но это другие платы: у S16 свой
    // путь кадра/ввода, поэтому вычитаем их из g_sega по точному коду.
    // r1799: код HARDWARE_SEGA_MISC делят C2 и Zaxxon — различаем по
    // DRV_SYSTEM («C» у C2, «Zaxxon» у Zaxxon/Super Zaxxon/Futspy/Ixion/
    // Congo Bongo); System 1 идёт отдельным HARDWARE_SEGA_SYSTEM1 (0x0309).
    g_zax  = (hw == HARDWARE_SEGA_MISC && !strcmp(BurnDrvGetTextA(DRV_SYSTEM), "Zaxxon")) ? 1 : 0;
    // r1800: Arcade-классика (Donkey Kong, Space Invaders) — тот же код
    // MISC_PRE90S, что у Namco; отличаем по DRV_SYSTEM «Miscellaneous».
    // r1804: MISC_PRE90S делят Arcade (dkong/invaders) и Namco (digdug,
    // skykid, rallyx — тоже «Miscellaneous»): систему задаёт папка ROM.
    g_arcade = (hw == HARDWARE_MISC_PRE90S && g_root_arcade) ? 1 : 0;
    // r1835: Atari System 1 — тот же HARDWARE_MISC_PRE90S; кадр и ввод идут
    // общей Namco-веткой, флаг нужен для тега лога и явного учёта ввода.
    // r1835/r1839: Atari System 1 и 2 — тот же HARDWARE_MISC_PRE90S, что у
    // Namco; различаем по папке ROM.
    g_atari = (hw == HARDWARE_MISC_PRE90S && (g_root_atarisy1 || g_root_atarisy2)) ? 1 : 0;
    // r1840: Williams 6809 — кадр 292×240, входы по стандартным именам.
    g_wil = (hw == HARDWARE_MISC_PRE90S && g_root_williams) ? 1 : 0;
    // r1890: Atari vector (Tempest/Star Wars/Battlezone/Asteroids/Asteroids
    // Deluxe) — HARDWARE_MISC_PRE90S; система определяется папкой ROM.
    g_vec = (hw == HARDWARE_MISC_PRE90S && g_root_atarivec) ? 1 : 0;
    // r1851: Capcom pre90s — 1942/1943/gng/gunsmoke/bionicc/sonson/blktiger идут
    // с HARWARE_CAPCOM_MISC (0x14000000), sidearms — с HARDWARE_MISC_PRE90S;
    // различаем по папке ROM /roms/capcom.
    g_cap9 = (g_root_capcom && (hw == HARDWARE_MISC_PRE90S ||
              (BurnDrvGetHardwareCode() & 0xFF000000) == HARDWARE_PREFIX_CAPCOM_MISC)) ? 1 : 0;
    // r1853: Technos — ddragon/ddragon2/wwfsstar/ddragon3/wwfwfest идут с
    // HARDWARE_TECHNOS (0x16xxxxxx), bogeyman/chinagat помечены MISC_PRE90S;
    // система определяется папкой ROM /roms/technos.
    g_tec = (g_root_technos && (hw == HARDWARE_TECHNOS || hw == HARDWARE_MISC_PRE90S)) ? 1 : 0;
    // r1855: Classics Vol. 2 (Rygar, Solomon's Key, Ninja Kid II, Punch-Out!!,
    // Popeye, Mr. Do!) — все на HARDWARE_MISC_PRE90S; система по папке ROM.
    // r1893: Snow Bros (snowbros) помечен HARDWARE_MISC_POST90S — тоже CL2.
    g_arc2 = (g_root_classics2 && (hw == HARDWARE_MISC_PRE90S || hw == HARDWARE_MISC_POST90S)) ? 1 : 0;
    // r1857: Punch-Out!! — кадр 256×448 (портрет); выводим повёрнутым на 270°.
    g_rot270 = (g_arc2 && !strcmp(game, "punchout")) ? 1 : 0;
    // r1859: Sega System E (Fantasy Zone II) — тот же HARDWARE_SEGA_MISC;
    // система определяется папкой /roms/segae, из g_c2 исключаем.
    g_sea = (g_root_segae && hw == HARDWARE_SEGA_MISC) ? 1 : 0;
    g_c2   = (hw == HARDWARE_SEGA_MISC && !g_zax && !g_sea) ? 1 : 0;
    g_sys1 = (hw == HARDWARE_SEGA_SYSTEM1) ? 1 : 0;
    g_s24  = (hw == HARDWARE_SEGA_SYSTEM24) ? 1 : 0;
    // r1861: Sega Super Scaler (Hang-On, Enduro Racer, Out Run, Super Hang-On) —
    // HARDWARE_SEGA_HANGON/OUTRUN; система по папке, из g_sega исключаем.
    g_ssc = (g_root_sscaler && (hw == HARDWARE_SEGA_HANGON || hw == HARDWARE_SEGA_OUTRUN)) ? 1 : 0;
    // r1866: Sega System 32 (V60 + 68000 + Z80) — система по папке ROM.
    g_s32 = (g_root_segas32 && hw == HARDWARE_SEGA_SYSTEM32) ? 1 : 0;
    g_sega = (((BurnDrvGetHardwareCode() & 0xFF000000) == HARDWARE_PREFIX_SEGA) && !g_c2 && !g_s24 && !g_sys1 && !g_zax && !g_ssc) ? 1 : 0;
    // r1612/r1614: Namco — по префиксу железа: System 1/86 — MISC_PRE90S,
    // System 2 — MISC_POST90S, Pac-Man/Galaxian — своими префиксами. Только не
    // NeoGeo/Toaplan/Cave/Sega: у них свои регистры ввода.
    {
        INT32 pf = BurnDrvGetHardwareCode() & 0xFF000000;
        g_nam = (!g_neo_input && !g_toa && !g_cave && !g_sega && !g_arcade && !g_atari && !g_wil && !g_vec && !g_cap9 && !g_tec && !g_arc2 && !g_sea && !g_ssc && !g_s32 &&
                 (pf == HARDWARE_PREFIX_MISC_PRE90S || pf == HARDWARE_PREFIX_MISC_POST90S ||
                  pf == HARDWARE_PREFIX_PACMAN || pf == HARDWARE_PREFIX_GALAXIAN)) ? 1 : 0;
        // r1623: Taito — свой префикс (HARDWARE_TAITO_* = 0x0Bxxxxxx); ввод у
        // его драйверов тоже в собственных массивах (TC0220IOC/DrvJoy).
        g_taito = ((BurnDrvGetHardwareCode() & 0xFF000000) == HARDWARE_PREFIX_TAITO) ? 1 : 0;
        // r1624: Arkanoid помечен BDF_ORIENTATION_FLIPPED — кадр нужно перевернуть
        // на 180° (и вместе с ним направления). Включаем только для Taito, чтобы
        // не тронуть уже проверенные на стенде семейства.
        g_arc_flip = (g_taito && (BurnDrvGetFlags() & BDF_ORIENTATION_FLIPPED)) ? 1 : 0;
        // r1626: Data East (HARDWARE_PREFIX_DATAEAST = 0x13xxxxxx) — DEC0 и
        // Karnov: входы в собственных массивах, читаем их по именам.
        g_de = (pf == HARDWARE_PREFIX_DATAEAST) ? 1 : 0;
        // r1627: Psikyo PS3 (HARDWARE_PREFIX_PSIKYO = 0x0Dxxxxxx) — 68EC020+Z80,
        // входы те же стандартные имена («P1 Up», «P1 Button 1»).
        g_psikyo = (pf == HARDWARE_PREFIX_PSIKYO) ? 1 : 0;
        // r1660: Midway T-unit (HARDWARE_PREFIX_MIDWAY = 0x1Bxxxxxx) — кадр
        // 400×254/256, входы по стандартным именам («P1 Button 1»).
        g_mid = (pf == HARDWARE_PREFIX_MIDWAY) ? 1 : 0;
        // r1670: Irem M72 (HARDWARE_IREM_M72 = 0x1103xxxx) — V30+Z80, кадр
        // 384×256, входы по стандартным именам («P1 Button 1»).
        // r1793: Irem M92/M107 (HARDWARE_IREM_M92/MISC) — V33 (nec), GA20;
        // из g_irem исключены, иначе шли бы по M72-ветке кадра.
        g_m92 = (hw == HARDWARE_IREM_M92 || hw == HARDWARE_IREM_MISC) ? 1 : 0;
        g_irem = ((pf == HARDWARE_PREFIX_IREM) && !g_m92) ? 1 : 0;
        // r1787: Konami 68000 (HARDWARE_PREFIX_KONAMI = 0x03xxxxxx) — TMNT,
        // X-Men, Simpsons, Vendetta, G.I. Joe, Sunset Riders. Входы объявлены
        // по именам «P1 Fire N» (их понимает nam_write_input), кадр 320×224.
        g_kon = (pf == HARDWARE_PREFIX_KONAMI) ? 1 : 0;
    }

    // r1615: DIP до init — драйвер читает их в DrvDoReset внутри BurnDrvInit.
    // Namco/Taito/Data East/Psikyo: дефолты из таблиц драйвера
    // (Service Mode/Coinage/Free Play). Остальным не включаем — годами жили
    // с нулевыми DIP.
    if (g_nam || g_taito || g_de || g_psikyo || g_mid || g_irem || g_m92 || g_kon || g_tec || g_arc2 || g_sea || g_ssc || g_s32 || g_vec || g_c2 || g_s24 || g_sys1 || g_zax || g_arcade || g_atari || g_wil || g_cap9)
        arc_dip_defaults();

    // r1890: векторный рендер FBNeo фиксируем на 512×384 — влезает в g_frame
    // (CPS_MAX_W×CPS_MAX_H) и масштабируется в HDMI; драйверы рисуют через
    // pBurnDraw/BurnHighCol (RGB565).
    if (g_vec) BurnDrvSetVisibleSize(512, 384);

    // r1654: Normal-путь FBNeo для YM2610 (gunbird): чип рендерится сразу в
    // 48 кГц. Native 55.5 кГц + децимация в 48 (r1640) давала алиасинг —
    // слышимое «рычание»; на стенде звук сравнялся с s1945/tengai. Precalc
    // инициализирован (r1633), поэтому путь с ним рабочий. s1945/tengai идут
    // через YMF278B — на них флаг не влияет. Значение задаём для КАЖДОГО
    // драйвера, иначе 3 протёк бы в NEOGEO. Возврат к 3 — только по решению
    // владельца, с ФНЧ перед децимацией.
    nFMInterpolation = 0;

    // r1655: мягкий лимитер ДО жёсткого клипа ядра — только Psikyo. Клип
    // живёт внутри BurnYM2610Update (FM + AY×1.2) и BurnYMF278BUpdate
    // (OPL4×2.80), поэтому ограничитель в цикле кадра (r1651) получал уже
    // срезанный сигнал. NEOGEO и прочие — штатный BURN_SND_CLIP.
    bYM2610SoftLimit = g_psikyo ? 1 : 0;
    bYMF278BSoftLimit = g_psikyo ? 1 : 0;

    // r1633: таблица Precalc (её читает INTERPOLATE4PS_16BIT) заполняется
    // только в BurnLibInit(), а хост его не зовёт (см. выше про имена).
    // Без неё YMF278B (Psikyo PS3) умножал на нули — микс живой, выход 0.
    BurnSoundInit();

    if (BurnDrvInit() != 0) {
        // r1786: причина — в emulog («FAILED: BurnDrvInit»), printf убрана.
        // что пошло не так: список требуемых драйвером ROM (имена FBNeo)
        for (int r = 0; r < 64; r++) {
            struct BurnRomInfo rri;
            rri.nType = 0; rri.nLen = 0;
            BurnDrvGetRomInfo(&rri, (UINT32)r);
            if (rri.nType == 0 && rri.nLen == 0) break;
            if (rri.nLen == 0) continue;
            char* rn = NULL;
            BurnDrvGetRomName(&rn, (UINT32)r, 0);
            printf("CPS1 ROM %d: %s 0x%x\n", r, rn ? rn : "?", (unsigned)rri.nLen);
        }
        fb_clear();
        fb_text_center("CPS-1: load failed", 200, 2, 0x00FF4444);
        fb_text_center(game, 240, 2, 0x00FFFFFF);
        fb_flush();
        /* r1278 (A-02): провал BurnDrvInit оставлял частично выделенные
           ресурсы и инициализированные чипы до следующего запуска. */
        BurnDrvExit();
        emulog_field("ARC", "init", "FAILED: BurnDrvInit");
        emulog_end("ARC");
        emu_audio_stop();
        return;
    }
    // r1621: пометить палитру драйвера на пересчёт — ровно это делает
    // VidRecalcPal() в эталонном фронтенде сразу после BurnDrvInit.
    // Драйверы, которые считают палитру ТОЛЬКО по флагу DrvRecalc (Mappy-
    // семейство: gaplus, todruaga, superpac), без этого отдают нулевую палитру
    // и чёрный кадр — при живом CPU и заполненном pTransDraw.
    BurnRecalcPal();


    // NEOGEO: ядро само адресует строки как nNeoScreenWidth (304/320, не
    // 384), поэтому nBurnPitch обязан совпасть с реальной шириной драйвера —
    // иначе строки съезжают по диагонали. CPS-драйверы как раз 384.
    // Флаги g_neo_input/g_toa/g_cave/g_sega/g_nam посчитаны до BurnDrvInit (r1615).
    if (g_neo_input) {
        // NEOGEO: ядро адресует строки как nNeoScreenWidth (304/320).
        extern INT32 nNeoScreenWidth;
        nBurnPitch = nNeoScreenWidth * 2;
        g_frame_h = CPS1_H;
        g_frame_w = nBurnPitch >> 1;
} else if (g_toa) {
        // Toaplan: выводим ТОЧНО то, что рисует ядро — как на родном железе.
        // Кадр всегда «альбомный» nw×nh: GP9001 и generic-платы рисуют буфер
        // 320×240/280×240 без программной ротации (bToaRotateScreen=false);
        // вертикальные игры ядро кладёт «боком» — так же, как в оригинальный
        // аркадный монитор ДО физического поворота оператором. Наша панель
        // стоит портретно ФИЗИЧЕСКИ, поэтому программное транспонирование НЕ
        // нужно: обычный contain-рендер кадра как есть + поворот панели даёт
        // ровную вертикальную/горизонтальную картинку (масштаб — по меньшей
        // стороне панели 600, центр, чёрные поля), ничего не режется.
        // r0.390 (S4): nh не может превышать высоту буфера g_frame (320) —
        // иначе ядро пишет за пределы BSS-массива.
        INT32 fw = 0, fh = 0, vw = 0, vh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        BurnDrvGetVisibleSize(&vw, &vh);
        int vert = (BurnDrvGetFlags() & BDF_ORIENTATION_VERTICAL) != 0;
        // r0.417 (H4 аудита): высота кадра драйвера НЕ может превышать буфер
        // g_frame (384×320) — иначе BurnTransferCopy пишет за BSS-массив.
        // Текущий набор: fh≤240 (вертикали 240×320 возвращают fh=240).
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : TOA_W;
        int nh = fh;
        nBurnPitch = nw * 2;                   // stride копии BurnTransferCopy
        g_frame_w = nw;                        // полный кадр ядра: без кропа (не 304),
        g_frame_h = nh;                        // без свопов/транспонирования
        printf("TOA: game %s full=%dx%d visible=%dx%d vert=%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, (int)vw, (int)vh, vert,
               g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_cave) {
        // Cave (ранняя 68K-эра): как Toaplan — кадр ядра как есть (без кропа/
        // транспонирования), вертикали ставит физический поворот панели.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        // r0.417 (H4): отказ, если кадр не влезает в g_frame (384×320)
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : TOA_W;
        int nh = fh;   // S4: буфер 384×320
        nBurnPitch = nw * 2;
        g_frame_w = nw;
        g_frame_h = nh;
        printf("CAV: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_sega || g_ssc || g_s32) {
        // Sega System 16 (r0.383): 68K+Z80, кадр как есть; панель
        // физически портретная — вертикалки (скроллеры) встают сами.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        // r0.417 (H4): отказ, если кадр не влезает в g_frame (384×320)
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : TOA_W;
        int nh = fh;   // S4: буфер 384×320
        nBurnPitch = nw * 2;
        g_frame_w = nw;
        g_frame_h = nh;
        printf("S16: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_wil) {
        // r1840: Williams 6809 — кадр драйвера как есть (292×240 у defender/
        // joust/robotron/sinistar/bubbles), GSU масштабирует в экран.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("WIL: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_cap9) {
        // r1851: Capcom pre90s — кадр драйвера как есть (1942/1943 — 224×256,
        // вертикальные шутеры), GSU масштабирует в экран.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("CAP9: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);    } else if (g_atari) {
        // r1839: Atari System 1 (336×240) и 2 (512×384) — кадр драйвера как
        // есть: field не обрезаем (у ST2 картинка 512×384, Namco-ветка
        // ограничена CPS1_W=384), GSU масштабирует в экран.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("ASI: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_vec) {
        // r1890: Atari vector — внутренний кадр 512×384 (BurnDrvSetVisibleSize
        // до BurnDrvInit); vector.cpp пишет RGB565 в pBurnDraw.
        g_frame_w = 512;
        g_frame_h = 384;
        nBurnPitch = 512 * 2;
        printf("VEC: game %s -> %dx%d pitch=%d\n",
               game, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_nam) {
        // r1614: Namco — кадр драйвера как есть (Pac-Man 288×224, Galaga
        // 224×288, System 1 288×224, System 2 224×288): при CPS-размере
        // 384×224 картинка уезжала и обрезалась, а вертикали ломали масштаб.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        // Отказ, если кадр не влезает в буфер g_frame (384×320).
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : CPS1_W;
        nBurnPitch = nw * 2;
        g_frame_w = nw;
        g_frame_h = fh;
        printf("NAM: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_taito) {
        // r1623: Taito — кадр драйвера как есть (Rastan 320×240, Rainbow
        // Islands 320×224, Volfied 320×240, Arkanoid 224×256, Bubble Bobble
        // 256×224). Буфер g_frame 384×320 — высоту проверяем.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : CPS1_W;
        nBurnPitch = nw * 2;
        g_frame_w = nw;
        g_frame_h = fh;
        printf("TAI: game %s full=%dx%d -> %dx%d pitch=%d flip=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch, g_arc_flip);
    } else if (g_de) {
        // r1626: Data East DEC0/Karnov — кадр как у драйвера (DEC0 и Karnov
        // 256×240); видео у драйвера своё, общий deco16ic не задействован.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : CPS1_W;
        nBurnPitch = nw * 2;
        g_frame_w = nw;
        g_frame_h = fh;
        printf("DE: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_psikyo) {
        // r1627: Psikyo PS3 — кадр как у драйвера: s1945/gunbird 224×320
        // (вертикаль, панель портретная — ставим как есть), tengai 320×224.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320) {
            fb_clear();
            fb_text_center("FBNeo: frame too tall", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too tall (%d)", (int)fh);
            emulog_end("ARC");
            emu_audio_stop();   /* r1278 */
            return;
        }
        int nw = (fw > 0 && fw <= CPS1_W) ? fw : CPS1_W;
        nBurnPitch = nw * 2;
        g_frame_w = nw;
        g_frame_h = fh;
        printf("PSI: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_mid) {
        // r1660: Midway T-unit (MK/MK2) — кадр 400×254/256: ScanlineRender
        // TMS34010 пишет строки прямо в pTransDraw (400 px), TUnitDraw
        // копирует его в pBurnDraw с питчем nBurnPitch. g_frame вмещает.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320 || fw <= 0 || fw > CPS_MID_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("MID: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_m92) {
        // r1793: Irem M92/M107 (Hook, In the Hunt, R-Type Leo, Gunforce,
        // Undercover Cops, Ninja Baseball Batman, Lethal Thunder, Dream
        // Soccer '94) — кадр до 384×256, драйвер отдаёт его BurnTransferCopy
        // как есть (pitch = ширина). Лимит — общий CPS_MAX (496×384).
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("M92: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_irem) {
        // r1670: Irem M72 (R-Type, R-Type II, Image Fight…) — кадр 384×256,
        // драйвер рисует его BurnTransferCopy как есть (pitch = ширина).
        // Вертикальные игры (rtype) выводятся без поворота: панель ставится
        // вертикально, как у Toaplan/Cave (g_rot в порте не используется).
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320 || fw <= 0 || fw > CPS1_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("IRM: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_kon) {
        // r1787: Konami 68000 (TMNT, X-Men, Simpsons, Vendetta, G.I. Joe,
        // Sunset Riders) — кадр 320×224, драйвер отдаёт его BurnTransferCopy
        // как есть (pitch = ширина). Панель в порте горизонтальная: поворот
        // не нужен, g_rot у этих драйверов нет.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320 || fw <= 0 || fw > CPS1_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("KON: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_tec) {
        // r1853: Technos (Double Dragon 1/2/3, China Gate, Bogeyman, WWF) —
        // кадр 256×240/320×240; драйвер отдаёт его BurnTransferCopy как есть
        // (pitch = ширина), поворот не нужен.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > 320 || fw <= 0 || fw > CPS1_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("TEC: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_arc2) {
        // r1855: Classics Vol. 2 (Rygar, Solomon's Key, Ninja Kid II,
        // Punch-Out!!, Popeye, Mr. Do!) — кадр до 512×448 (popeye/punchout
        // в удвоенном разрешении), BurnTransferCopy отдаёт как есть;
        // вертикальные (popeye/mrdo) — как Toaplan. r1893: bbros 384×240,
        // snowbros 256×224 — тот же путь BurnTransferCopy.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("CL2: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_sea || g_c2 || g_s24) {
        // r1788: Sega System C2 (Columns, Puyo Puyo 1/2) и System 24
        // (Gain Ground, Hot Rod, Bonanza Bros) — драйвер отдаёт кадр
        // 320×224 через BurnTransferCopy как есть (pitch = ширина).
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("%s: game %s full=%dx%d -> %dx%d pitch=%d\n",
               g_c2 ? "C2" : "S24", game, (int)fw, (int)fh,
               g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_sys1 || g_zax) {
        // r1799: Sega System 1 (Flicky, My Hero, Wboy, Congo Bongo — 256×224)
        // и Zaxxon (Zaxxon/Super Zaxxon/Futspy/Ixion — 224×256, монитор
        // вертикальный). Драйвер отдаёт кадр BurnTransferCopy как есть.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("%s: game %s full=%dx%d -> %dx%d pitch=%d\n",
               g_zax ? "ZAX" : "S1", game, (int)fw, (int)fh,
               g_frame_w, g_frame_h, (int)nBurnPitch);
    } else if (g_arcade) {
        // r1800: Arcade-классика (Donkey Kong, Space Invaders) — кадр 224×256,
        // монитор вертикальный; драйвер отдаёт его BurnTransferCopy как есть.
        INT32 fw = 0, fh = 0;
        BurnDrvGetFullSize(&fw, &fh);
        if (fh <= 0 || fh > CPS_MAX_H || fw <= 0 || fw > CPS_MAX_W) {
            fb_clear();
            fb_text_center("FBNeo: frame too big", 210, 2, 0x00FF4444);
            fb_text_center(game, 250, 2, 0x00FFFFFF);
            fb_flush();
            BurnDrvExit();
            emulog_field("ARC", "init", "FAILED: frame too big (%dx%d)", (int)fw, (int)fh);
            emulog_end("ARC");
            emu_audio_stop();
            return;
        }
        nBurnPitch = fw * 2;
        g_frame_w = fw;
        g_frame_h = fh;
        printf("ARC: game %s full=%dx%d -> %dx%d pitch=%d\n",
               game, (int)fw, (int)fh, g_frame_w, g_frame_h, (int)nBurnPitch);
    } else {
        nBurnPitch = CPS1_W * 2;
        g_frame_h = CPS1_H;
        g_frame_w = CPS1_W;
    }
    // Кадровый буфер хоста (static BSS) переживает выход из эмулятора —
    // без очистки при повторном входе виден мусор предыдущей игры.
    memset(g_frame, 0, sizeof(g_frame));
    // r1512: сброс флага аппаратного скейлера ПРИ КАЖДОМ входе (урок r1496):
    // static переживает сессию, без сброса повторный запуск = чёрный экран.
    g_cps_hw_scaler_active = 0;
    g_cps_gsu_w = 0;
    g_cps_gsu_h = 0;
    g_nam_log_done = 0;      // диагностика Namco-ввода печатается на каждую игру
    nam_input_reset();       // r1697: полярность полей ввода снимается заново
    g_cps_hw_tried = 0;      // DE2 GSU пробуем заново
    g_cps_scaler_logged = 0; // r1789: строку «через какой скалер» — заново
    host_render_reset();     // иначе поля кадра не перерисуются (старый фон)
    // r1512: LUT RGB565→XRGB8888 нужна и программному пути, и GSU.
    lut_init();
    if (g_toa || g_cave || g_sega)
        toa_input_cache();   // входные массивы драйвера — static в его файле
    // r1612: Namco — по префиксу железа (System 1/86/2 и Galaga идут как
    // MISC_PRE90S, Pac-Man/Galaxian — своими префиксами); у CPS/NeoGeo/Toaplan
    // входы пишутся в свои регистры, чужой путь им не нужен.
    // r1695: печать «CPS: … frame … pitch» убрана — размер и питч уже выводит
    // строка драйвера («<PRE>: game … full=WxH -> WxH pitch=N»).

    // r1786: подсказка одной строкой по таблице систем (было 9 почти
    // одинаковых printf); NEO и CPS1 отличаются раскладкой — отдельно.
    if (g_neo_input) {
        printf("NEO keys: P1 arrows+Z/X/C(A/B/C) V=D, 1/Enter=Start, S/5=Coin; P2 WASD+J/K/L, 2=Start, 6=Coin; pad A/B/C, X=Coin; ESC=exit\n");
    } else {
        const char* tag = NULL;
        int svc = 0;
        if (g_toa) tag = "TOA";
        else if (g_cave) tag = "CAV";
        else if (g_ssc) tag = "SSC";
        else if (g_s32) tag = "S32";
        else if (g_sega) tag = "S16";
        else if (g_atari) { tag = "ASI"; svc = 1; }
        else if (g_wil) { tag = "WIL"; svc = 1; }
        else if (g_vec) { tag = "VEC"; svc = 1; }
        else if (g_cap9) { tag = "CAP9"; svc = 1; }
        else if (g_nam) { tag = "NAM"; svc = 1; }
        else if (g_taito) { tag = "TAI"; svc = 1; }
        else if (g_de) { tag = "DE"; svc = 1; }
        else if (g_psikyo) { tag = "PSI"; svc = 1; }
        else if (g_mid) { tag = "MID"; svc = 1; }
        else if (g_irem) { tag = "IRM"; svc = 1; }
        else if (g_m92) { tag = "M92"; svc = 1; }
        else if (g_kon) { tag = "KON"; svc = 1; }
        else if (g_tec) { tag = "TEC"; svc = 1; }
        else if (g_arc2) { tag = "CL2"; svc = 1; }
        else if (g_sea) { tag = "SEA"; svc = 1; }
        else if (g_c2) { tag = "C2"; svc = 1; }
        else if (g_s24) { tag = "S24"; svc = 1; }
        else if (g_sys1) { tag = "S1"; svc = 1; }
        else if (g_zax) { tag = "ZAX"; svc = 1; }
        else if (g_arcade) { tag = "ARC"; svc = 1; }
        if (tag)
            printf("%s keys: P1 arrows+Z/X/C, 1=Start, 5=Coin%s; P2 WASD+J/K/L, 2=Start, 6=Coin;%s ESC x3=exit\n",
                   tag, svc ? ", T=Service" : "", svc ? " pad A/B/C, X=Coin;" : "");
        else
            printf("CPS1 keys: P1 arrows+Z/X/C, 1/Enter=Start, S=Coin; P2 WASD+J/K/L, 2=Start, 6=Coin; pad=A/B/C, X=Coin; ESC=exit\n");
    }

    // r1695: «ARC: video» убрана — размер кадра печатает драйвер (см. выше).
    emulog_field("ARC", "machine", "%s", BurnDrvGetTextA(DRV_SYSTEM));
    emulog_field("ARC", "init", "OK");

    // r0.390 (Sega 16 «подтормаживает»): ядро тикает на частоте ДРАЙВЕРА
    // (nBurnFPS, напр. S16 59.6 Гц / CPS 60.00), а throttle стоял на общих
    // 60.00 Гц → биение фаз давало периодические подтормаживания и дрейф.
    // Синхронизируем период с драйвером (паттерн MSX 50 Гц, r0.210) и
    // возвращаем общий период на выходе.
    uint16_t saved_period = emu_period_us;
    if (nBurnFPS > 0) {
        uint32_t p = 100000000u / (uint32_t)nBurnFPS;   // 1e8/fps*100 = мкс
        if (p >= 15000 && p <= 25000) emu_period_us = (uint16_t)p;
        printf("CPS: throttle %u Hz (period %u us)\n",
               (unsigned)(nBurnFPS / 100), (unsigned)emu_period_us);
    }

    emu_set_border_color(0x00000000);
	emu_throttle_reset();
	emu_esc_hold_reset();

	// r1832: perf-логи — отладочный спам, в релизе выключены (0).
	// 1 — печать FPS и разбивки кадра run/snd/draw раз в 120 кадров.
	// Диагностика (machine/roms/keys/throttle/scaler/ошибки) не затрагивается.
#ifndef ARC_PERF_LOG
#define ARC_PERF_LOG 0
#endif
#if ARC_PERF_LOG
	// r1824: диагностика фактического fps (раз в 120 кадров) — целевой
	// throttle не показывает просадку, нужен реальный темп.
	// r1825: плюс разбивка кадра: run (BurnDrvFrame), snd, draw.
	static uint32_t s_perf_t0 = 0;
	static int s_perf_n = 0;
	static uint32_t s_perf_run = 0, s_perf_snd = 0, s_perf_draw = 0;
#endif

	for (;;) {
#if ARC_PERF_LOG
		if (s_perf_n == 0) s_perf_t0 = h3_hs_timer_lo_us();
		uint32_t t0 = h3_hs_timer_lo_us();
#endif
		host_update_input();
		BurnDrvFrame();
#if ARC_PERF_LOG
		uint32_t t1 = h3_hs_timer_lo_us();
		s_perf_run += t1 - t0;
#endif

        // r607: звук FBNeo → I2S. Драйвер заполнил pBurnSoundOut (стерео
        // пары int16, nBurnSoundLen сэмплов/кадр @48к). Выводим напрямую.
        {   // r1326 (A1): блоком вместо цикла push_sample (dsb на пару).
            extern INT32 nBurnSoundLen;
            int n = nBurnSoundLen;
            if (n > 2048) {
                // r1642 (A-06): раньше хвост кадра молча отбрасывался —
                // теперь видно, что nBurnSoundLen выходит за буфер cps_snd.
                static int warned = 0;
                if (!warned) {
                    printf("CPS: sound len %d > 2048, tail dropped\n", n);
                    warned = 1;
                }
                n = 2048;
            }
            // r1651: маршруты Psikyo перегружены (OPL4 2.8, AY 1.2) — жёсткий
            // BURN_SND_CLIP в ядре режет пики, слышно «рычание» на ярких
            // звуках. Мягкое ограничение выше 0.7 FS: громкость до порога
            // сохраняется, выше — плавное сжатие вместо обрезания.
            if (g_psikyo && n > 0 && pBurnSoundOut) {
                const int psi_t = 22937;              // 0.7 FS
                const int psi_r = 32767 - psi_t;
                for (int i = 0; i < n * 2; i++) {
                    int v = pBurnSoundOut[i];
                    int a = v < 0 ? -v : v;
                    if (a > psi_t) {
                        int d = a - psi_t;
                        int y = psi_t + (d * psi_r) / (d + psi_r);
                        pBurnSoundOut[i] = (int16_t)(v < 0 ? -y : y);
                    }
                }
            }
            if (n > 0 && pBurnSoundOut)
                host_audio_push(pBurnSoundOut, n);
        }
#if ARC_PERF_LOG
        uint32_t t2 = h3_hs_timer_lo_us();
        s_perf_snd += t2 - t1;
#endif
        // r1512: аппаратный DE2 GSU — кадр из pBurnDraw → XRGB8888 → GSU
        // (contain на весь экран). r1616: условие было инвертировано —
        // cps_render_frame() (она же поднимает слой и ставит флаг) не вызывалась
        // НИКОГДА, поэтому все аркадные системы шли программным путём: отсюда
        // «нет бордюра, виден старый фон». Пробуем слой один раз, при неудаче
        // остаёмся на программном contain.
        // r1857: Punch-Out!! — поворот кадра на 270° до рендера (оба пути:
        // DE2 GSU и программный); pBurnDraw/размеры подменяются на кадр.
        // r1866: System 32 (rad rally/slip stream) меняет 416↔320 на ходу —
        // перечитываем full size перед кадром и перекалибровываем GSU.
        if (g_s32) {
            INT32 fw = 0, fh = 0;
            BurnDrvGetFullSize(&fw, &fh);
            if (fw > 0 && fh > 0 && fw <= CPS_MAX_W && fh <= CPS_MAX_H &&
                (fw != g_frame_w || fh != g_frame_h)) {
                g_frame_w = fw;
                g_frame_h = fh;
                nBurnPitch = fw * 2;
                g_cps_gsu_w = 0;
                g_cps_gsu_h = 0;
            }
        }
        const uint16_t* saved_draw = (const uint16_t*)pBurnDraw;
        int saved_w = g_frame_w, saved_h = g_frame_h, saved_pitch = nBurnPitch;
        int rot = 0;
        if (g_rot270 && saved_draw && saved_w > 0 && saved_h > 0 &&
            saved_w <= CPS_MAX_W && saved_h <= CPS_MAX_H &&
            saved_w * saved_h <= ROT_BUF_PIX) {
            int sstride = nBurnPitch >> 1;
            if (sstride <= 0 || sstride > CPS_MAX_W) sstride = saved_w;
            rot270_copy(saved_draw, saved_w, saved_h, sstride, g_rot_buf);
            pBurnDraw = (UINT8*)g_rot_buf;
            nBurnPitch = saved_h * 2;
            g_frame_w = saved_h;
            g_frame_h = saved_w;
            rot = 1;
        }
        if (g_cps_hw_scaler_active || !g_cps_hw_tried) {
            g_cps_hw_tried = 1;
            cps_render_frame();
        }
        if (!g_cps_hw_scaler_active)
            host_render_frame();
        if (rot) {
            pBurnDraw = (UINT8*)saved_draw;
            nBurnPitch = saved_pitch;
            g_frame_w = saved_w;
            g_frame_h = saved_h;
        }

        // r1789: одна строка за сессию — каким путём идёт кадр: аппаратный
        // DE2 GSU или программный contain на CPU. Раньше путь нужно было
        // вычислять по строке «scaler:» из cps_render_frame, которая при
        // успешном GSU печаталась, а при программном пути — только если
        // cps_render_frame до него дошла.
        if (!g_cps_scaler_logged) {
            g_cps_scaler_logged = 1;
            emulog_field("ARC", "scaler", "%s %dx%d",
                         g_cps_hw_scaler_active ? "hw DE2 GSU" : "sw CPU host_render_frame",
                         g_frame_w, g_frame_h);
        }

		fb_flush();
#if ARC_PERF_LOG
		uint32_t t3 = h3_hs_timer_lo_us();
		s_perf_draw += t3 - t2;
		s_perf_n++;
		if (s_perf_n >= 120) {
			uint32_t dt = h3_hs_timer_lo_us() - s_perf_t0;
			printf("FPS: %.1f (%.0f us) run=%lu draw=%lu snd=%lu\n",
			       120000000.0f / (float)dt, (float)dt / 120.0f,
			       (unsigned long)(s_perf_run / 120), (unsigned long)(s_perf_draw / 120),
			       (unsigned long)(s_perf_snd / 120));
			s_perf_run = s_perf_draw = s_perf_snd = 0;
			s_perf_n = 0;
		}
#endif
		emu_throttle();
		if (emu_esc_hold()) break;
    }

    // r1512: вернуть DE2 слой на буфер меню (иначе экран держит последний
    // кадр аркады и меню не видно) + бордюр обратно чёрный, как у 32X r1493.
    {
        extern void h3_de2_ui_restore(void);
        extern void h3_de2_set_bkcolor(uint32_t argb);
        h3_de2_ui_restore();
        h3_de2_set_bkcolor(0xFF000000u);
    }
    BurnDrvExit();
    emu_period_us = saved_period;   // r0.390: вернуть общий период (60 Гц)
    emu_audio_stop();   /* r1278: сброс кольца и честный AUDIO-END на выходе */
    fb_clear(); fb_flush();
    emulog_end("ARC");
}

// ---- обёртки для rom_browser (emu.h) ----
void emu_run_cps1(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/cps1", rom, size, rom_name);
}

void emu_run_cps2(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/cps2", rom, size, rom_name);
}

void emu_run_neogeo(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/neogeo", rom, size, rom_name);
}

void emu_run_toaplan(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/toaplan", rom, size, rom_name);
}

// Cave (68K, ранняя эра) — отдельный корень /roms/cave (r0.383).
void emu_run_cave(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/cave", rom, size, rom_name);
}

// Sega System 16 — корень /roms/segasys (r0.383, V2 семейств).
void emu_run_segasys(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/segasys", rom, size, rom_name);
}

// Namco (r1610): Galaxian/Pac-Man/Rally X/Gaplus/Mappy/System 1/86/Super
// System 2 — корень /roms/namco.
void emu_run_namco(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/namco", rom, size, rom_name);
}

// Taito (r1623): d_taitomisc (Rastan/Rainbow Islands/Volfied), d_bublbobl,
// d_arkanoid — корень /roms/taito.
void emu_run_taito(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/taito", rom, size, rom_name);
}

// Data East (r1626): d_dec0 (Robocop/Bad Dudes/Heavy Barrel) и d_karnov —
// корень /roms/dataeast.
void emu_run_dataeast(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/dataeast", rom, size, rom_name);
}

// Psikyo PS3 (r1627): d_psikyo (Strikers 1945, Tengai) — корень /roms/psikyo.
void emu_run_psikyo(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/psikyo", rom, size, rom_name);
}

// Midway T-unit (r1660): d_tunit (Mortal Kombat 1/2 и клоны) — TMS34010,
// корень /roms/midway. Звук: MK1 — ADPCM (M6809+YM2151+MSM6295), MK2 — DCS.
void emu_run_midway(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/midway", rom, size, rom_name);
}

// Irem M72 (r1670): d_m72 (R-Type, R-Type II, Image Fight, X Multiply, Gallop),
// корень /roms/irem. Звук: Z80 + YM2151 + DAC.
void emu_run_irem(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/irem", rom, size, rom_name);
}

// Irem M92/M107 (r1793): d_m92 (Hook, In the Hunt, R-Type Leo, Gunforce 1/2,
// Undercover Cops, Ninja Baseball Batman, Lethal Thunder) и d_m107 (Dream
// Soccer '94) — корень /roms/m92. Звук: GA20 (iremga20), YM2151, OKI.
void emu_run_m92(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/m92", rom, size, rom_name);
}

// Sega System 1 + Zaxxon (r1799): d_sys1 (Flicky, My Hero, Wboy, Choplift,
// Teddy Boy Blues, Congo Bongo) и d_zaxxon (Zaxxon, Super Zaxxon, Futspy,
// Ixion, Tip Top) — корень /roms/segasys1. Звук: SN76496 + сэмплы.
void emu_run_segasys1(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/segasys1", rom, size, rom_name);
}

// Arcade-классика (r1800): d_dkong (Donkey Kong 1-3, хак-версии) и
// d_invaders (Space Invaders, Ozma Wars) — корень /roms/arcade.
void emu_run_arcade(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/arcade", rom, size, rom_name);
}

// Atari System 1 (r1835): d_atarisy1 (Marble Madness, Indiana Jones, Road
// Blasters, Road Runner, Peter Pack Rat) — корень /roms/AtariST1. CPU M6502,
// звук JSA (YM2151+MSM6295+POKEY+TMS5220), видео MO.
void emu_run_atarisy1(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/AtariST1", rom, size, rom_name);
}

// Atari System 2 (r1839): d_atarisy2 (Paperboy, 720, Super Sprint,
// Championship Sprint, APB) — корень /roms/AtariST2. CPU PDP-11 (T11) +
// M6502 (звук), видео MO, кадр 512×384.
void emu_run_atarisy2(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/AtariST2", rom, size, rom_name);
}

// Williams 6809 (r1840): d_williams (Defender, Joust, Robotron, Sinistar,
// Bubbles) — корень /roms/williams. CPU M6809 + M6800 (PIA 6821), звук
// DAC/HC55516, кадр 292×240.
void emu_run_williams(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    /* r1849: новая игра — режим Auto Up (защёлка Manual Down сброшена). */
    s_wil_manual = 0;
    s_wil_service_prev = 0;
    s_wil_frames = 0;
    s_wil_adv_frames = 0;
    run_cps("/roms/williams", rom, size, rom_name);
}

// Capcom pre90s (r1851): d_1942, d_1943, d_gng, d_commando, d_gunsmoke,
// d_bionicc, d_sidearms, d_sonson, d_blktiger — корень /roms/capcom.
// CPU Z80/M6809/M68000 (+mcs51 защита), звук AY8910/YM2203/YM2151.
void emu_run_capcom(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/capcom", rom, size, rom_name);
}
// Konami 68000 (r1787): d_tmnt (TMNT, Sunset Riders), d_xmen, d_simpsons,
// d_vendetta, d_gijoe — корень /roms/konami.
void emu_run_konami(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/konami", rom, size, rom_name);
}

// Technos (r1853): d_ddragon (Double Dragon 1/2), d_chinagat, d_bogeyman,
// d_wwfsstar (pre90s); d_ddragon3, d_wwfwfest (pst90s) — корень /roms/technos.
void emu_run_technos(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/technos", rom, size, rom_name);
}

// Classics Vol. 2 (r1855): rygar/solomon/ninjakd2/punchout/popeye/mrdo —
// корень /roms/classics2.
void emu_run_classics2(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/classics2", rom, size, rom_name);
}

// Sega System E (r1859): d_segae (Fantasy Zone II) — корень /roms/segae.
void emu_run_segae(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/segae", rom, size, rom_name);
}

// Sega Super Scaler (r1861): hangon/enduror/outrun/shangon — корень /roms/superscaler.
void emu_run_sscaler(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/superscaler", rom, size, rom_name);
}

// Sega System 32 (r1866): ga2/radm/spidman/sonic/dbz/dbz2 — корень /roms/segas32.
void emu_run_segas32(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/segas32", rom, size, rom_name);
}

// Atari vector (r1890): Tempest, Star Wars, Battlezone, Asteroids, Asteroids
// Deluxe — корень /roms/atarivec.
void emu_run_atarivec(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/atarivec", rom, size, rom_name);
}

// Sega System C2 / System 24 (r1788): d_segac2 (Columns, Puyo Puyo 1/2) и
// d_sys24 (Gain Ground, Hot Rod, Bonanza Bros) — корень /roms/segac2.
void emu_run_segac2(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    run_cps("/roms/segac2", rom, size, rom_name);
}

void emu_run_fbneo(const uint8_t* rom, uint32_t size, const char* rom_name)
{
    // Общий корень FBNeo: для любой игры, чей драйвер есть в driverlist
    // (CPS-1/2, NEOGEO, Toaplan ныне; другие наборы довиваются позже).
    run_cps("/roms/fbneo", rom, size, rom_name);
}