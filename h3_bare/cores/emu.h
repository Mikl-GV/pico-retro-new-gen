#ifndef EMU_H3_H
#define EMU_H3_H

#include <stdint.h>

void emu_clear_fb(void);
void snd_manifest(const char* sys, const char* cores);   // r0.385: звуковой манифест (лог)

/* r1363: единый hot-swap дискет по F12. Хост регистрирует число приводов,
   допустимые расширения и callback вставки; emu_disk_poll() вызывается
   раз в кадр ДО чтения клавиатуры. */
typedef struct {
    int drives;                 /* 1..N, для меню выбора привода */
    const char* exts;           /* "dsk;do;po;nib;woz" (без точек) */
    uint8_t in_memory;          /* 1 = ядру нужны байты в общем буфере (2 МБ) */
    /* drive — 0..N-1; path — полный путь (ядра с файловым API читают сами);
       data/size — тот же файл в общем буфере (in_memory); name — имя файла.
       0 = успех. */
    int (*insert)(int drive, const char* path, const uint8_t* data,
                  uint32_t size, const char* name);
} emu_disk_ops_t;

void emu_disk_set_dir(const char* dir);
void emu_disk_register(const emu_disk_ops_t* ops);
int  emu_disk_poll(void);

// Единая подготовка ПЕРЕД запуском любого эмулятора: сброс bump-пула ядровых
// malloc + очистка EMU_FB и HDMI-кадра. Вызывать в начале каждого emu_run_*,
// иначе при повторном входе на экране остаётся «загруженное до этого».
void emu_prepare(void);
void emu_audio_stop(void);   // r939: финализация звука на выходе (кольцо+sounder)

// Throttle 60 FPS — вызывать раз в кадр
void emu_throttle(void);

// r1747: лог горячего цикла — в RAM-буфер, UART только в простое throttle.
void emu_log_printf(const char* fmt, ...);
void emu_log_flush_idle(uint32_t budget_us);
void emu_log_flush_all(void);

// Сброс фазы throttle (вызывать перед циклом кадров системы)
void emu_throttle_reset(void);

// Задать период кадра throttle в мкс (по умолчанию 16667 = 60 Гц).
// Системы с PAL-частотой (C64/C128 50 Гц) ставят свой период до цикла кадров,
// чтобы throttle не «догонял» чужую частоту и не копил переработку (r989).
void emu_set_period_us(uint32_t us);

// r1350: то же, но период задаётся в 16.16 мкс (q16). Нужно системам, у которых
// реальная частота кадра не целая в микросекундах (MD/SMS: 16688.44 мкс NTSC,
// 20120.13 мкс PAL). Без дробной части throttle медленно копит дрейф (~1 пара/с).
void emu_set_period_us_ex(uint32_t us_q16);

// Единый выход по удержанию ESC (~0.9 с). Вызывать раз в кадр в цикле
// эмулятора; 1 = пора выходить. emu_esc_hold_reset() — перед входом в цикл.
void emu_esc_hold_reset(void);
int  emu_esc_hold(void);

// Nearest-neighbour scale: src (в левом верхнем углу EMU_FB) растягивается
// на всю высоту экрана (600), ширина пропорционально, по бокам чёрные поля
void emu_scale(int src_w, int src_h);

// Скейл произвольного RGB565-кадра (шаг строки — stride_px пикселей) прямо в
// HDMI FB: для ядер, которые отдают кадр не в EMU_FB (Amiga/PUAE — 320×256,
// 640×256, 640×512, в т.ч. чересстрочно).
void emu_scale_rgb565_src(const uint16_t* src, int sw, int sh, int stride_px);

// r1252: то же, но с заданным аспектом кадра (num/den). Нужно для Amiga PAL:
// кадр 320x256 — это 4:3 при НЕквадратном пикселе. Пропорциональный скейл по
// источнику даёт 1.25 и текст выглядит сжатым по X.
void emu_scale_rgb565_src_aspect(const uint16_t* src, int sw, int sh,
                                 int stride_px, int num, int den);

// r1236: прямой вывод кадра без масштабирования, если он влезает в HDMI
// (Amiga 720×574 в 1024×600): пиксель в пиксель по центру, поля — border.
void emu_show_rgb565_native(const uint16_t* src, int w, int h, int stride_px);

// r1401: прямой вывод RGBA-кадра (0x00RRGGBB, как отдают ядра) в HDMI FB с
// ЦЕЛЫМ множителем: каждый исходный пиксель становится mul×mul. Без
// промежуточного RGB565-буфера и без дробного nearest (у Apple II 280×192 при
// растяжении на 600 строк давал рваные столбцы — «слипшиеся» символы).
void emu_show_rgba_int(const uint32_t* src, int sw, int sh, int stride_px);

// Целочисленный scale (integer scale) для портативных: каждый пиксель
// исходника = N×N на экране, поля по периметру. Максимальный целый множитель,
// влезающий в 1024×600. Чёткая картинка без мыла.
void emu_scale_int(int src_w, int src_h);

// r1170: сбросить кэш геометрии целочисленного скейла (бордюры будут залиты
// заново на следующем кадре). Нужен после полной очистки экрана.
void emu_scale_int_invalidate(void);

// Цвет полей по бокам (XRGB8888). Вызывается перед циклом кадров системы,
// чтобы поля были своего цвета; 0 = чёрный (по умолчанию).
void emu_set_border_color(uint32_t rgb888);

// r703 (C3): double-buffer HDMI для систем, пишущих напрямую в HDMI FB
// (BK-0010 / Vectrex). ВЫКЛЮЧЕН по умолчанию (CONFIG_HDMI_DOUBLE_BUF=0) — DE2/TCON1
// в этом биндинге не дают дешёвого vsync-флага, безусловный flip рискует сломать
// уже работающий HDMI на стенде. При 0 — no-op (поведение прошивки не меняется).
// При 1 — bk/vecx пишут в back buffer, а emu_hdmi_flip() переключает BOT_LADDR.
void emu_hdmi_flip(void);

// rom_name может быть NULL
void emu_run_a2600_mcume(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_a2600(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1525: Stella вместо MCUME
void emu_run_a7800(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_a5200(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_sms(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_gg(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_sg1000(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1190
void emu_run_portfolio(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_gameboy(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_gba(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_lynx(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_ngp(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_gw(const uint8_t* rom, uint32_t size, const char* rom_name);  // r1544: G&W / Электроника

void emu_run_nes(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_snes(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_megadrive(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_32x(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_msx(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_vectrex(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_coleco(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_pce(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_fuse(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_bk(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_uknc(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_cps1(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_ms1504(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_pxt(const uint8_t* rom, uint32_t size, const char* rom_name);       // r1412: IBM PC/XT-286
/* Сборка игрового образа МС1504 из папки (ms1504_build.c). Малые игры —
 * FAT12-дискета (активирует g_ms1504_active_img), большие — флоппи A: +
 * FAT16 HDD 0x80 (активирует ещё g_ms1504_hdd_img). Возвращают 0 при успехе. */
int m15_build_floppy(const char* dir, const char* main);
int m15_build_hdd(const char* dir, const char* main);
/* Главный файл игры (эвристика из .bat/имён). Возвращает 0 при успехе. */
int m15_find_main(const char* dir, const char* dirname,
                  char* out, int outsz);
void emu_run_cps2(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_neogeo(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_toaplan(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_cave(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_segasys(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_namco(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_taito(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1623
void emu_run_dataeast(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1626
void emu_run_psikyo(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1627
void emu_run_midway(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1660
void emu_run_irem(const uint8_t* rom, uint32_t size, const char* rom_name);     // r1670
void emu_run_m92(const uint8_t* rom, uint32_t size, const char* rom_name);      // r1793
void emu_run_segasys1(const uint8_t* rom, uint32_t size, const char* rom_name); // r1799
void emu_run_arcade(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1800
void emu_run_atarisy1(const uint8_t* rom, uint32_t size, const char* rom_name); // r1835
void emu_run_atarisy2(const uint8_t* rom, uint32_t size, const char* rom_name); // r1839
void emu_run_atarivec(const uint8_t* rom, uint32_t size, const char* rom_name); // r1890
void emu_run_williams(const uint8_t* rom, uint32_t size, const char* rom_name); // r1840
void emu_run_capcom(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1851
void emu_run_konami(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1787
void emu_run_technos(const uint8_t* rom, uint32_t size, const char* rom_name);  // r1853
void emu_run_classics2(const uint8_t* rom, uint32_t size, const char* rom_name); // r1855
void emu_run_segae(const uint8_t* rom, uint32_t size, const char* rom_name);    // r1859
void emu_run_sscaler(const uint8_t* rom, uint32_t size, const char* rom_name); // r1861
void emu_run_segas32(const uint8_t* rom, uint32_t size, const char* rom_name); // r1866
void emu_run_segac2(const uint8_t* rom, uint32_t size, const char* rom_name);   // r1788
void emu_run_fbneo(const uint8_t* rom, uint32_t size, const char* rom_name);
void emu_run_atari800(const uint8_t* rom, uint32_t size, const char* rom_name);   // r778
void emu_run_cpc(const uint8_t* rom, uint32_t size, const char* rom_name);        // r963
void emu_run_frodo(const uint8_t* rom, uint32_t size, const char* rom_name);      // r1284 Frodo
void emu_run_agat(const uint8_t* rom, uint32_t size, const char* rom_name);       // r1297 Агат-9
void emu_run_apple2(const uint8_t* rom, uint32_t size, const char* rom_name);     // r1360 Apple II+
void emu_run_apple2_pom2(const uint8_t* disk, uint32_t disk_size,
                         const char* name);                                       // r1388 Apple II на ядре POM2
void emu_run_rk86(const uint8_t* rom, uint32_t size, const char* rom_name);       // r1185
void emu_run_atari_st_cw(const uint8_t* rom, uint32_t size, const char* rom_name); // r1567: Atari ST (Castaway)
void emu_run_amiga(const uint8_t* rom, uint32_t size, const char* rom_name);      // r1243 UAE4All (было r1191 PUAE)
void emu_run_amiga_wb(void);   // r1232: вшитый диск Workbench 1.3 (DF0)
void emu_run_ep(const uint8_t* rom, uint32_t size, const char* rom_name);         // Enterprise 64/128 (ep128emu)
void ep_set_model(int model64);                                                    // 0=64, 1=128
void ep_set_rom_dir(const char* dir);   // r1354: каталог выбранного файла (игра из нескольких файлов)

#endif