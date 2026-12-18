# Архитектура

Bare-metal мультисистемный эмулятор для Allwinner H3 (Orange Pi Lite).
Без ОС, без фреймворков. HDMI-стек — из `lib-h3` (MIT).

## Слои

```
┌───────────────────────────────────────────────────────────────┐
│                         main.c                                │
│          меню → браузер ROM → диспетчер эмуляторов            │
│   (a2600/…/sms/gameboy/…/zxspectrum/bk0010/model-диалоги)      │
├───────────────────────────────────────────────────────────────┤
│  a2600/    a5200/    a7800/    fceumm/    gpgx/     portfolio/│
│  (Stella)  (A5200)   (A7800)   (NES)   (MD+SMS)      (8088)   │
│  gameboy/ (binjgb)   lynx/ (Handy)   snes/ (Snes9x 2005)      │
│  ngp/ (RACE)  vecx/ (Vectrex, реализован, статус READY)  gearcoleco/ (Coleco)  │
│  msx/ (fMSX)  fuse/ (ZX Spectrum)  pce_fast/ (PC Engine)      │
│  bk/ (BK-0010/0011M)                                          │
├───────────────────────────────────────────────────────────────┤
│  host-слои: system_atari_h3.cpp  system_a5200_h3.cpp          │
│  system_a7800_h3.cpp  nes_host_fceumm.cpp  system_gpgx_h3.c   │
│  gameboy_host.cpp  lynx_host.cpp  snes_host.cpp  ngp_host.cpp │
│  vecx_host.c (Vectrex)  gba_mgba_host.c  msx_host.c (MSX)    │
│  coleco_host.cpp  fuse_host.c  pce_host.c  bk_host.c          │
│  portfolio/system_portfolio.cpp (+ pofo_compat_h3.h)          │
├───────────────────────────────────────────────────────────────┤
│  emu.c (циклы + emu_scale)  menu.c  rom_browser.c  settings.c │
│  usb_kbd.c  usb_ohci.c  sd.c  fat.c  led.c  fb_text.c         │
│  uart.c  printf.c  libc_min.c  cxx_runtime.cpp                │
│  cheatdb.c (чит-менеджер, парсер .cht)  gp_cheats.c (GPGX)    │
│  sega_pad.c (Sega 6-btn геймпад, PCF8574@0x20)  i2s.c (звук: 15 систем на I2S)  │
├───────────────────────────────────────────────────────────────┤
│  CPU1 (tft_drv.c): SPI0 ILI9486 480×320 + тач TSC2046I (CS PC4 с r703) │
│  зв′язь — SRAM A1 (0x34..0x70), heartbeat — PL10              │
├───────────────────────────────────────────────────────────────┤
│  HDMI: h3_de2 + h3_hdmi + dw_hdmi + h3_lcd                    │
│  (1024×600, DE2 → TCON1 → HDMI PHY)                            │
├───────────────────────────────────────────────────────────────┤
│  startup.S  linker.ld  udelay  h3_hs_timer                     │
│  (ARM entry → SVC → BSS=0 → VFP/NEON → main())                │
└───────────────────────────────────────────────────────────────┘
```

## Эмуляторы

| Система | Ядро | Язык | Рендер | Ввод |
|---------|------|:----:|--------|------|
| Atari 2600 | **Stella 2014 (libretro)** | C++ | 160×N (NTSC ~210, PAL до 256) → EMU_FB 320×240 → GSU | usb_kbd_get_raw + sega_pad + ремап A2600 |
| Atari 5200 | pico5200 (Atari800) | C (gnu89) | 320×240 → EMU_FB | usb_kbd_get_raw + sega_pad |
| Atari 7800 | ProSystem | C++ | 320×240 через maria_LineReady → EMU_FB | usb_kbd_get_raw + sega_pad |
| NES / Famicom | **FCEUmm** (FCE Ultra) | C | 256×240 → EMU_FB | usb_kbd_get_raw + SuborKB + sega_pad |
| SMS / GG / SG-1000 / MD | **Genesis Plus GX** | C | 256×192 / 160×144 / 320×224 → EMU_FB | usb_kbd_get_raw + sega_pad |
| Sega 32X | **PicoDrive** | C | 320×224 (NTSC) / 320×240 (PAL) → EMU_FB | usb_kbd_get_raw + sega_pad |
| Game Boy / GBC | binjgb | C | 160×144 → EMU_FB | usb_kbd_get_raw + sega_pad |
| Game Boy Advance | **mGBA-core** | C | 240×160 → EMU_FB | usb_kbd_get_raw + sega_pad |
| Atari Lynx | Handy | C++ | 160×102 → EMU_FB | usb_kbd_get_raw + sega_pad |
| Neo Geo Pocket / Pocket Color | **RACE** | C++ | 160×152 → EMU_FB | usb_kbd_get_raw + sega_pad |
| Game & Watch / Электроника | **murmulator (SM500/SM5A/SM510/SM511)** | C | 320×240 → EMU_FB → DE2 GSU ×2 (640×480) | usb_kbd_get_raw + sega_pad + ремап GW |
| Atari Portfolio | Fake86 (8088) | C++ | 320×240 через compat-слой → EMU_FB | USB-клава + UART (полная клавиатура) |
| SNES / Super Famicom | **Snes9x 2005** (libretro) | C | 256×224/240 → GFX.Screen → EMU_FB | usb_kbd_get_raw + sega_pad |
| MSX / MSX2 (YIS-503III) | **fMSX 6.0** | C | 256×212 → V9938 → EMU_FB | usb_kbd_get_raw + sega_pad |
| GCE Vectrex | **libretro-vecx** | C | 330×410 (векторы → растр) → прямая запись в HDMI FB (не EMU_FB) | usb_kbd_get_raw + sega_pad |
| ColecoVision | **Gearcoleco** | C++ | 256×192 → g_col_fb → построчно → EMU_FB | usb_kbd_get_raw + sega_pad (full keypad) |
| ZX Spectrum | **Fuse (libretro)** | C | 320×240 → EMU_FB (fuse_host.c) | usb_kbd + sega_pad (порт 2 клавиатуры) |
| PC Engine / TG | **Beetle PCE Fast** | C | 256×240 → EMU_FB (pce_host.c) | usb_kbd + sega_pad |
| БК-0010/0011М | **BK-Terak-Emu (libretro)** | C | 512×256 → прямая запись в HDMI FB (bk_host.c:163-174, НЕ через EMU_FB/emu_scale) | usb_kbd (полная клава) + sega_pad |
| Радио-86РК | **RK8266 (i8080)** | C | 78×30 знакомест 6×8 → прямая запись в HDMI FB (rk86_host.c) | usb_kbd (матрица 8×8) |
| Commodore Amiga | **UAE4All (Cyclone; r1243, был PUAE)** | C++/asm | 320×240 RGB565 (`u4a_gfx_mem`) безусловно → **EMU_FB** (uae4all_host.c) | usb_kbd (HID→RETROK) + sega_pad (D-Pad+A/B) |

Каждый эмулятор:
- `*_init_game(rom, size)` — загрузка, инициализация
- `*_run_frame()` — один кадр (CPU + видео + звук)
- опционально `*_render_frame()` — блит в EMU_FB если не built-in

Пиксели всех систем складываются в **общий буфер EMU_FB** (0x5F800000, 320×240 RGB565),
затем `emu_scale(src_w, src_h)` растягивает на весь HDMI (1024×600) — высота 600,
ширина пропорционально, поля по бокам. Так же выводится Sega 32X (r1177): 320×224
даёт 857×600, PAL 320×240 — 800×600.

### EMU_FB / масштабирование

- `EMU_FB` — 320×240 × 2 байта = 150 КБ, один на все системы
- Каждый эмулятор пишет кадр в левый верхний угол своего родного разрешения
  (160×192, 256×240, 256×192, 320×240)
- `emu_scale(w, h)` — nearest neighbour на всю высоту (600), центрирование по X
- `emu_scale_int(w, h)` — целочисленный множитель `min(1024/w, 600/h)`: пиксель
  исходника = N×N, поля по периметру. Бордюры заливаются только при смене
  геометрии/цвета полей (`emu_scale_int_invalidate()` из `emu_prepare`), в
  остальные кадры `fb_flush` чистит лишь прямоугольник картинки. Используется
  Game Gear, Game Boy/GBC, GBA и Lynx (r1347; у 32X — `emu_scale`, r1177)
- Период кадра консолей берётся из региона ядра (r1179..r1182): MD — `vdp_pal`,
  SMS — `gpgx_pal()`, SNES — `Settings.PAL`, NES — `FSettings.PAL`; 50 Гц —
  20000 мкс, 60 Гц — 16667 мкс (`emu_set_period_us`). 32X/5200/7800 — по выбору
  TV-режима, см. «Settings» ниже
- Вызывается в `emu_run_*()` после каждого кадра
- `emu_set_border_color(rgb888)` — цвет полей по бокам (XRGB8888), свой для каждой
  системы: A2600 — тёмно-янтарный, A5200 — синий, A7800 — бордовый, NES — бордовый,
  SMS — синий, MD — тёмно-синий, Game Boy — зелёный, Lynx — фиолетовый, Portfolio — оливковый,
  SNES — тёмно-синеватый, NGP — тёмно-синий
- `emu_scale`/`emu_scale_int` клампят вход к 320×240 (`emu.c:65-66,143-144`):
  hi-res SNES (512 колонок) читается без выхода за EMU_FB.
- Vectrex (`vecx_host.c`) и аркады (`cps1_host.cpp`) пишут напрямую в HDMI FB,
  минуя EMU_FB — у них свои таблицы колонок и буферы кадра.
- `.a8_bss` (Atari 800) — 0x5F000000..0x5F1D7310, между zip-зоной и EMU_FB;
  пересечений нет, верхняя граница закрыта `ASSERT` в `linker.ld` (r1156).
- `.frodo_bss` (C64/Frodo, r1284) — 0x52000000..0x524A77B8, NOLOAD, ~4.65 МБ; между
  ROM_BUF и zip-зоной аркад (адрес переиспользуем: параллельных запусков нет).
  Обнуляется в `startup.S`. (до r1284 — `.vice_bss`, VICE, ~31 МБ)

### system_a7800_h3.cpp (A7800, ProSystem)

- Пул памяти: статический `a7_rom_data[1MB]` под ROM + `a7_ram[16K]` под writable RAM
  (`a7800_set_memory()` обязательно вызывается в init — иначе memory_ram=NULL и memory_Reset() пишет по нулю)
- `maria_LineReady()` — построчный рендер с масштабированием visibleArea → 240 строк
- Кнопки: pad-маска из usb_kbd, маппинг в 17-байтовый input-массив RIOT

### system_a5200_h3.cpp (A5200, Atari800-derived)

- Пул памяти: `a5_memory_pool[68K]` (64K RAM + резерв)
- `a5_DrawLinePal16()` — строка 320px → EMU_FB
- Заглушки StateSav/SndSave/emuFile — ядро Atari800 тянет много legacy

### system_gpgx_h3.c (SMS/GG/SG-1000/MD, Genesis Plus GX)

- Ядро: `gpgx/core/` (genesis.c, vdp_*, mem68k, m68k/z80, sound, cart_hw, cd_hw — без CHD/MP3-декодеров)
- `gpgx_init_game()`: копирует ROM в `cart.rom`, детект SMS (TMR SEGA) / MD, byte-swap
  для 16-бит, конфиг `t_config`, инициализация `bitmap.data[720×576]` (как libretro.c)
- Звук: вся семейка GPGX (MD/SMS/GG/SG-1000) — «вывод как у эмулятора», DC-фильтр CPU2
  отключён (`i2s_dc_bypass(1)` в `gpgx_init_game` и `gg_init_game`, r1145/r1149);
  `config.filter=0` (без low-pass/EQ ядра). `emu_prepare` сбрасывает bypass перед
  каждой системой (bypass не «протекает» в NES/SNES/Lynx).
- Рендер: `bitmap.data` (RGB565) + viewport → EMU_FB, MD 320×224, SMS/SG 256×192, GG 160×144
- Ввод: USB-клавиатура → 6-кнопочный геймпад MD (Z=A X=B C=C A=X S=Y D=Z Q=Mode Enter=Start),
  для SMS/SG-1000: 2 кнопки (Z/X), S=Pause (только SMS), Enter=Start
- SG-1000 (r1190): у SG-картриджей нет сигнатуры «TMR SEGA» — host форсирует
  `SYSTEM_SG` (`g_force_sg`), VDP встаёт в TMS99xx (`vdp_z80_data_w_sg`/`vdp_tms_ctrl_w`),
  порты — `z80_sg_port_*` (PSG+RAM+VDP), ввод — 2 кнопки (`io_reg[0x0F]=0xF5`),
  звук — PSG `PSG_DISCRETE`. Вход через `sg_init_game`/`sg_run_frame` → `emu_run_sg1000`.
- Вспомогательные: `gpgx_missing.c` (rf*/crc32/BIOS-пути/load_archive заглушки).
  Математика (`sin/cos/pow/log/exp/sqrt/floor/ceil/fabs`) — настоящая newlib `-lm`
  (самодельная `gpgx_math.c` удалена: её приближения переопределяли libm в ОБЪЕКТЕ
  и через `--allow-multiple-definition` побеждали настоящую math во всей прошивке,
  ломая FM-таблицы YM2612/YM2413 и звук PUAE — см. r1351).
- Фикс Comix Zone: в `cart_hw/sram.c` отключён авто-SRAM для игр с `"COMIX ZONE"`
  в заголовке (2MB картридж без батарейки — авто-SRAM по умолчанию ломал зеркало ROM в `$200000`)

### uae4all_host.c (Commodore Amiga, UAE4All/Cyclone; r1243)

- Вендор: `h3_bare/cores/uae4all/` (libretro-порт UAE4All, ядро **Cyclone** —
  ARM-ассемблерный m68k; также fame/ — не используется). Эталон не изменялся —
  копия `emulator-refs/uae4all` (dcd93aa); рабочая копия в дереве. Из неё
  вычищены standalone-файлы (od-joy, sdlgfx, dingoo, sound*, homedir, menu/*,
  fame.s, assets, profile); добавлены `deps/libz` (из puae/deps/libz) и
  `uae4all_stubs.c` (glob/globfree/usleep).
  - Адаптации под bare-metal: `sysconfig.h` — снят `HAVE_DIRENT_H` (newlib
    `#error <dirent.h> not supported`); `sysdeps.h` — `<cstdlib>` для C++
    и `extern "C" strcasestr`; `SDL_thread.h` — pthread/semaphore → int
    (потоков нет, bare-metal последовательный); libretro-core.cpp — C-обёртки
    `u4a_pre_main_c/u4a_leave_program_c/u4a_Retro_PollEvent_c`.
  - Сборка: `-O3 -fomit-frame-pointer` (hosted newlib, БЕЗ `-ffreestanding`),
    `-fno-exceptions -fno-rtti -fno-threadsafe-statics`, Cyclone включён
    (`-DCYCLONE_CORE -DUSE_CYCLONE_CORE -DUSE_CYCLONE_MEMHANDLERS`),
    `-DOS_WITHOUT_MEMORY_MANAGEMENT`, zlib `-DUSE_ZFILE=1` (вшитая копия libz),
    rename `u4a_`-префикс (`uae4all_rename.sh`, аналог puae_rename.sh).
    В отличие от PUAE, **malloc/calloc/free остаются глобальными** (UAE4All
    ходит в gb-пул, собственной арены нет).
- Host (`uae4all_host.c`): `emu_run_amiga()` — ADF через `a8_fs_register`
  (fs_layer, как C64), `u4a_retro_init()`; холодный init на каждый вход:
  `u4a_retro_load_game` → `u4a_pre_main_c()` (под `__LIBRETRO__` — только
  init, без цикла) → цикл `u4a_retro_run` + `emu_scale(320,240)` +
  `fb_flush` + `emu_throttle`; выход `u4a_leave_program_c()` +
  `emu_audio_stop()` + `fb_clear()`.
  - Видео: `u4a_gfx_mem` — 320×240 RGB565 (pitch 640) → EMU_FB 320×240.
  - Звук: UAE4All синтезирует 32000 Гц стерео → ресемплер в тракте 48 кГц
    (CPU2/i2s; правило владельца «звук не трогать»).
  - Ввод: USB-клава (HID→RETROK) + Sega-пад (D-Pad = стрелки, A = Fire 1,
    B = Fire 2); GUI-моды — RETROK_LMETA/RMETA.
  - Kickstart: НЕ грузится с SD (правило владельца). Вшит через
    `u4a_kickstart_data.o` (переиспользует `puae/kickstart_data.S`,
    `.incbin` `puae/bios/kick34005.A500`, символ `puae_kick13_rom`) +
    Workbench 1.3 (`puae_wb13_adf`). Системные директории — `"."`.
  - Стабы: `glob/globfree/usleep` (uae4all_stubs.c).
- r1243: PUAE удалён из сборки (пуае_host.o/puae_*.o не линкуются) — его
  отсутствие подтверждено `nm build/h3_bare.elf`; собственного аллокатора на
  sbrk и арены PUAE нет → рост brk между входами Amiga исключён.

### rk86_host.c (Радио-86РК, порт RK8266)

- Ядро CPU: `rk86/i8080.c` — модель Intel 8080/КР580ВМ80А (Alexander Demin,
  GPL-2+), проходит 8080 Exerciser. Отступления при встраивании: `index` →
  `i8080_index` (конфликт с `index()` newlib), таблицы чётности/полупереноса —
  `static` (дубль `parity_table` с Fuse/CPS1).
- `rk86/rk86_machine.c` — карта памяти и портов:
  `0x0000..0x7FFF` ОЗУ, `0x8000..0x9FFF` ВВ55 (порты 0..3: скан-линия, данные
  клавиатуры, модификаторы/лента), `0xA000..0xBFFF` доп. ОЗУ 8К,
  `0xC000..0xDFFF` ВГ75 (`0x00`/`0x80` — формат/курсор) и знакогенератор
  (A10=1, страница A12..A11), `0xE000..0xFFFF` ПЗУ монитора (с 0xF800),
  `0xE000..0xE00F` — КР580ВТ57 (адрес видео-ОЗУ).
- Вшитые образы: `rk86_data.c` — монитор 2К (CRC32 `BF1CEEA5`, совпадает с
  `bios.rom` MAME radio86) и знакогенератор 1К (построчный, бит=пиксель).
- `rk86/rk86_video.c` — разбор текстовой памяти ВГ75 (управляющие байты,
  атрибуты, псевдографика, конец строки/экрана) и отрисовка 78×30 знакомест
  6×8 с интервалом 2 пикселя прямо в HDMI FB: 2× (936×600), поля 44 px.
- `rk86_host.c` — 35600 тактов на кадр (1.78 МГц / 50 Гц), `emu_set_period_us(20000)`,
  после каждого кадра — `rk86_vg75_vsync()` (SREG_IR, иначе монитор висит в
  ожидании кадра), ввод HID → матрица 8×8 (РУС/ЛАТ по CapsLock, Shift=СС,
  Ctrl=УС), выход по удержанию ESC. Образ >2К считается программой: 10 кадров
  прогрева монитора, затем `rk86_load_program()` (`.rk`/`.rkr`/`.gam`/`.pki` —
  start/end big-endian после необязательного 0xE6, `.bin` — с 0x0000) и прыжок
  на entry; ≤2К — образ ПЗУ монитора. Рендер инкрементальный: кэш 30×78
  знакомест, перерисовываются только изменившиеся ячейки, в `fb_flush` уходит
  bounding box (иначе полная заливка 2.4 МБ давала мерцание). Такты ПДП ВГ75
  вычитаются из бюджета кадра (`screen_w*screen_h*4`, 78×30 → 9360 из 35600),
  эффективная частота 1.31 МГц — как `1780000 - dma_usage*4*50` в RK8266.
  Звука у машины нет; лента не реализована.

### 32x_host.c (Sega 32X, PicoDrive)
- Ядро: `picodrive/` (вендор libretro-picodrive, картриджный путь; CD/SVP/игровые
  копирайты собраны, но для 32X-ROM не активируются). Каталог ROM — `/roms/sega32x/`
- `sega32x_init_game()`: `PicoIn.opt = 0` (иначе опции протекают между запусками),
  затем `POPT_EN_32X` — без него записи 68000 в регистры 0x5100 игнорируются и ядро
  работает в MD-ветке. `PicoDrawSetOutFormat(PDF_RGB555, 1)` ставится на init и
  повторно в кадре, когда `PicoIn.AHW & PAHW_32X` (32X-слой включается ADEN-записью
  в рантайме; без повторной установки он рисует во встроенный DefOutBuff)
- `PicoDrawSetOutBuf(EMU_FB, 640)` — перед каждым `PicoFrame()`
- DRC SH2 включён (`PICO_DRC ?= 1`); дальние переходы JIT — через литерал
- Рендер: 320×224 (NTSC) / 320×240 (PAL) → `emu_scale` (r1177), поля по бокам
- Звук: PWM/PSG PicoDrive → ресемплер → I2S; DC-фильтр CPU2 отключён
  (`i2s_dc_bypass(1)`, r1178), внутренние фильтры ядра выключены
- Период кадра: `emu_set_period_us(vdp_pal ? 20000 : 16667)`; PAL-определение — из
  заголовка ROM ядром
- Диагностика `32X diag`: fps/GPU-время/аудио-андерраны в UART (r1173: счёт кадров
  в `uint64_t` — иначе переполнение на длинном интервале)

### nes_host_fceumm.cpp (NES/Famicom, FCEUmm)

- Ядро: `fceumm/` (fceu.c, x6502, ppu, sound, cart/ines, boards/ 432 маппера, input/ SuborKB)
- Стаб libretro: `libretro.h` + `libretro_compat.c` (filestream/memstream/string/sscanf/ctype)
- Рендер: XBuf[256×240] + XDBuf (деэмфазис) → palette LUT → EMU_FB
- Ввод: USB-клавиатура → геймпад (Z=A X=B S=Select Enter=Start) + SuborKB-клавиатура
  (Сюбор/LIKO-картриджи; таблица HID-сканкод → SuborKeyboardData[0x65], подключается
  только когда FCEUmm определил inputfc=SIFC_SUBORKB/FKB по CRC-базе)
- ESC: одиночный → SuborKB (Break), выход — по удержанию ~0.9 с

### gameboy_host.cpp (Game Boy / GBC, binjgb)

- Ядро binjgb (облегчённая сборка: emulator.c, memory.c, joypad.c; common.c заменён stubs)
- Менеджер памяти — bump-аллокатор `gb_heap` (24 МБ) в gameboy_stubs.c, `gb_heap_reset()`
  (сброс позиции в `emu_prepare()`; резерв `_gb_heap_start/end` в linker.ld между BSS и sbrk-ареной).
- Рендер: RGBA-буфер → RGB565 → EMU_FB (160×144)
- Ввод: USB-клавиатура → кнопки Game Boy (Z=B, X=A, S=Select, Enter=Start, стрелки=D-Pad)
- Звук: 48000 Гц стерео пары (binjgb u8→s16), выводится в I2S (r596)

### gba_mgba_host.c (Game Boy Advance, mGBA-core)

- Ядро: `gba_mgba/` (mGBA-core: gba+arm+core+util+gb+third-party/inih+include; без
  debugger/test/gui/image/scripting/SIO — сеть для картриджа не нужна)
- Старое ядро gpSP (`gba_sp/`, `gba_host.c`) удалено в r1167; mGBA работает с r1133
  (gpSP давал белый экран RnRR при живом звуке)
- Host: `mCoreCreate(GBA)` → `init` → `loadROM(VFileMemChunk)` → `loadBIOS` (вшитый
  `open_gba_bios`, `bios_data.S`) → `setVideoBuffer(EMU_FB, stride 320)` → `runFrame()`
- Видео: software-рендер mGBA пишет RGB565 прямо в EMU_FB (240×160) → `emu_scale`
- Звук: mGBA 32768 Гц стерео → полифазный ресемплер 48 кГц → `i2s_push_block` (r1135);
  DC-фильтр CPU2 отключён по решению владельца (r1145)
- Ввод: битмаска `GBA_KEY_*` → `setKeys` (USB-клавиатура + Sega-геймпад)
- Вендорный лог mGBA подавлен тихим дефолтным логгером в host (r1134); вендор не правится
- Переименование коллизий с другими ядрами — `mgba_rename.sh` (`crc32`/`strlcpy` → `mgba_*`)

### msx_host.c (MSX / MSX2, fMSX 6.0)

- Ядро: `msx/` (fMSX 6.0: fMSX/, Z80/, EMULib/, NukeYKT/ — C-код, C99)
- Host: `msx_host.c` — кадровый цикл RunZ80, рендер V9938 (TEXT80 / SCREEN6-7, PAL 50 Гц) → EMU_FB
- Ввод: USB-клавиатура + Sega-геймпад → KeyState; запуск «BASIC / Load cartridge» из main.c
- `msx_compat.c` — стабы rf*/sscanf/time поверх вшитых BIOS и FAT SD; BIOS MSX2.ROM + MSX2EXT.ROM вшиты
- objcopy-переименование конфликтующих символов (MSX_RENAME) — изоляция от CPU/RAM/rf* других ядер
- `_sbrk` — рабочий bump-аллокатор (libc_min.c, от `SBRK_START=_gb_heap_end` 0x4BF00000 до `SBRK_LIMIT` 0x4EF00000; НЕ от `_hend`)

### snes_host.cpp (SNES / Super Famicom, Snes9x 2005)

- Ядро: `snes/` (Snes9x 2005, libretro, 39 C-файлов + libretro-common-заглушки)
- `snes_init_game()`: `S9xInitMemory → InitAPU → InitDisplay → InitGFX → InitSound → LoadROM (прямое копирование в Memory.ROM) → S9xReset`. `Settings.Mute=false` с r600; звук стерео 48 кГц выводится в I2S
- Рендер: `GFX.Screen` (RGB565, pitch = IMAGE_WIDTH×2 = 1024) → EMU_FB. Разрешение 256×224/240 (H32/H40, NTSC/PAL); hi-res 512 колонок клампится к 320 (`snes_host.cpp:294-310`)
- Ввод: USB-клавиатура → геймпад SNES (Z=B, X=Y, A=A, S=X, Q=L, W=R, Space=Select, Enter=Start)
- Выход: ESC-удержание ~0.9 с
- Сборка с `-DLAGFIX`: иначе `S9xMainLoop` не возвращается (бесконечный цикл без флага `finishedFrame`)

### lynx_host.cpp (Atari Lynx, Handy)

- Порт Handy (K. Wilkins) — работает (рендер починен: pitch байты, сброс heap 3 МБ перед init,
  страховка DISPCTL.DMAEnable)
- `handy_compat.h` — заглушки libretro-common (filestream/strlcpy/string) для bare-metal
- C++ runtime — `cxx_runtime.cpp` (operator new/delete поверх malloc, __cxa_pure_virtual)
- Рендер: Handy рисует в собственный буфер 160×102 через callback → EMU_FB
- Ввод: USB-клавиатура → кнопки Lynx (Z=A X=B S=Option1 Enter=Option2)

### coleco_host.cpp (ColecoVision, Gearcoleco)

- Ядро Gearcoleco (Ignacio Sanchez), C++, сборка с `-DGEARCOLECO_DISABLE_DISASSEMBLER`
  (дизассемблер выделяет record на каждую инструкцию из bump-пула — в играх не нужен).
- OS-7 BIOS вшит (`coleco_bios_data`, 8 КБ, CRC32 0x3AA93EF3 из bios_data.S, .bin в .gitignore).
  Порядок загрузки как в эталоне libretro (`load_colecovision_firmware`): **сначала
  `GetMemory()->LoadBiosFromBuffer()`, затем `LoadAdamFirmware(GC_ADAM_FIRMWARE_OS7)`** —
  без BIOS в Memory `IsBiosLoaded()=false` и машина никогда «ready».
- Рендер: ядро рисует 256×192 подряд (pitch 256) в свой буфер `g_col_fb[256×192]`,
  host построчно (`memcpy` ×192) переносит в EMU_FB (pitch 320) → `emu_scale(256,192)`.
  (Прямая запись в EMU_FB давала «дубль со сдвигом» из-за разницы pitch.)
- Ввод: D-Pad + Fire1(левая)/Fire2(правая) + **полный keypad**: цифры 1..9,0, `*`, `#`.
  Клавиатура: 1..9,0=keypad, Q=`*`, W=`#`, Z=Fire1, X=Fire2, Enter=Start(keypad8), S=`#`.
  Sega-пад: крестовина=D-Pad, A=Fire1, B=Fire2, Start=keypad8, Mode=`#`.
  Передача в ядро — `KeyPressed/KeyReleased` по факту (keypad независим от джойстика:
  `Input::KeyPressed`, key>0x0F → m_Gamepad, key<=0x0F → m_KeypadState).
- Конфликт blargg с Lynx (r0.193): обе системы делят blip-код; `gc_rename.sh` добавляет
  суффикс `_gc` всем blargg-символам в gc-объектах по ЖЁСТКОМУ списку токенов
  (Blip_Buffer/Blip_Synth/Effects_Buffer/Multi_Buffer/Stereo_Buffer/Silent_Blip_Buffer)
  и читает символы через `$NF` (у U-символов нет колонки адреса). Иначе `gc_Sms_Apu.o`
  линковался с Lynx-версией Blip_Buffer → рассинхрон → Data Abort в `new Sms_Apu()`.
- Звук: `RunToVBlank(..., col_snd, &col_snd_count, ...)` — моно s16 48 кГц (PSG SN76489 + AY8910 микс) выводится в I2S (r605)

### ngp_host.cpp + ngp/ (Neo Geo Pocket / Pocket Color, RACE)

- Ядро RACE (alekmaul): TLCS-900H (tlcs900h.cpp) + Z80 (z80.cpp), память (memory.cpp),
  рендер Thor (graphics.cpp), флеш-картриджи (flash.cpp), звук TI SN76496 (neopopsound.cpp)
- BIOS: koyote.bin (12 КБ) вшит в koyote_bin.h; `loadBIOS()` возвращает 0 — mem_init()
  строит таблицу векторов/BIOS-вызовов сам (ветка NGPC в memory.cpp)
- Большие буферы — в BSS: `mainrom[4MB]`, `mainram[224KB]`, `cpurom[256KB]`,
  `drawBuffer[SIZEX×152]`, `totalpalette[32768]` (~4.7 МБ суммарно)
- Рендер: `myGraphicsBlitLine()` в `graphicsBlitLine(160×152)` → drawBuffer (pitch SIZEX=320)
  → `blit_to_fb()` копирует 160×152 в левый верхний угол EMU_FB → emu_scale(160,152)
- Ввод: USB-клавиатура → ngpInputState (Up=0x01 Down=0x02 Left=0x04 Right=0x08
  A=0x10 (Z) B=0x20 (X) Select=0x40 (S) Start=0x80 (Enter)); читается в 0x6F82
- Палитра: totalpalette (RGB565) заполняется palette_init16(0xF800,0x07E0,0x001F) в graphics_init

### led.c (светодиоды) — роли с r155

- **PL10** — зелёный, «проц жив»: мигает 0.5/0.5 с с **CPU1** (`led_heartbeat_cpu1`).
  Вынесен на R_PIO специально — CPU1 не трогает PA_DAT (меньше RMW-гонки с падом/тачем).
- **PA15** — красный, «обращение к SD» (`led_sd_on/off` в sd.c). Фактический
  владелец PA_DAT: **core0** — PA10/PA15 через `led.c` (`pa_dat_set`); **CPU1** —
  PA2 (RST TFT) только на этапе `tft_init`; **CPU2** порт A не пишет. RMW-гонка
  возможна лишь в узком окне инициализации CPU1 (см. `docs/ARCHITECTURE.md` §3, PA_DAT).
- Активный уровень HIGH (проверено на железе: горит при DAT=1)
- R_PIO требует включения тактирования (PRCM) — настраивается через U-Boot `gpio set PL10`
  в boot.scr (или остаётся в функции 7)

### a2600_host.cpp (A2600, Stella 2014 libretro)

- Ядро: `h3_bare/cores/a2600/{emucore,common,cheat,stubs}` (Stella 2014 libretro,
  `emulator-refs/stella2014-libretro`); старый `mcume/` (x2600/PocketVCS) и
  `system_atari_h3.cpp` в сборке остаются, но НЕ вызываются (r1525;
  `emu_run_a2600_mcume` в `emu.c` помечен LEGACY).
- `OSystem` + `Settings` + `Cartridge::create(AUTO)` + `Console`; кадр TIA
  160×N индексов палитры → `a2600_render_tia_to_fb()` в `EMU_FB` (RGB565
  320×240, горизонталь ×2, вертикаль N→240) → `a2600_render_frame()`:
  XRGB8888 `a26_rgb32` (`.noinit_fbn`) + DE2 GSU (800×600, dx=112).
- Регион (r1526/r1538): меню «Atari 2600 TV mode» трёхпозиционное — Auto
  (дефолт), NTSC или PAL; `Display.Format` пишется в `Properties` до
  `new Console` всегда: `"AUTO"` (по картриджу), `"NTSC"` или `"PAL"` — пустое
  свойство Stella автоопределением не считает (`Console.cxx:114`). Период
  кадра — из фактической частоты консоли (`a2600_frame_period_us()`:
  NTSC 1498/25 → 16 689 мкс, PAL 1248/25 → 20 032 мкс), поэтому Auto на
  PAL-игре идёт 50 Гц.
- Сложность P1 (r1526): из меню «A2600 Difficulty» (`a2600_diff_expert`,
  дублируется в SRAM 0x70) начальное состояние `ConsoleLeftDiffA/B`; тумблер
  по ремап-кнопке `BTN_DIFF` работает по фронту нажатия и обновляет ту же
  переменную, что и меню. Правая сложность (r1533, `BTN_RDIFF`) — тоже по
  фронту, живёт в сессии (`a26_rdiff_expert`); выставляется РОВНО один из
  `ConsoleRightDiffA/B` (позиция A проверяется первой).
- Ввод (r1531): `build_input()` заполняет `Event` (джойстик/пад, коммутаторы,
  клавиатура через ремап), затем **`console->riot().update()`** переводит
  Event в пины `Controller`/`Switches` — без него `Joystick::update()` и
  `Switches::update()` не вызываются и ввод не доходит. Порядок кадра:
  `build_input()` → `riot().update()` → `tia.update()`.
- Коммутаторы (r1535): Reset/Select — УРОВНИ `Event::ConsoleReset/Select`
  (игра сама опрашивает SWCHB; `System::reset()` по кнопке НЕ вызывается —
  это перезапускало CPU в момент нажатия). Color/B&W (r1531: сброс в новой
  игре), диффы и Fry (`Console::fry()` по фронту — `Event::Fry` ядром не
  читается) — по фронту нажатия.
- Тип контроллеров (r1534): база DefProps не подключена, поэтому
  `Controller.Left/Right` выбирает `a2600_ctrl.c` по MD5 (179 записей
  PADDLES*/KEYBOARD) плюс эвристик по имени; лог
  `A2600: controller L=… R=… swap=…`. Keypad-игры получают
  `Event::KeyboardZero*/One*` с верхнего ряда 1..0 и numpad. Ограничение:
  второй paddle (порт 1) не кормится.
- Звук (r1537/r1539): `Sound::processFragment` — `31400×den/num` сэмплов на кадр
  (NTSC 1498/25 → 524, PAL 1248/25 → 629, потолок 1024; как в эталоне
  `libretro.cxx:1766`); сырьё TIA — амплитуда 0..30 (`AUDV` 0..15 на канал),
  поэтому `A26_GAIN 1024` (0..30720), затем линейный ресемплер 31400→48000
  (`A26_RS_INC = (31400<<16)/48000 = 42871`) → `i2s_push_block`; DC-смещение
  снимает DC-блокер CPU2.
- Привязки (r1533, ремап `REMAP_PLAT_A2600`): стрелки = D-Pad, Z = Fire,
  R = Game Reset, Enter = Game Select, Q/W = диффы L/R, C = Color/B&W,
  E = Fry; геймпад: A/B = Fire, Start = Reset, Mode = Select.

### portfolio/system_portfolio.cpp (Atari Portfolio, Fake86 8088)

- 8088 CPU (Fake86) + PIC 8259 + PIT 8253 + HD61830 LCD-контроллер
- ROM 256K (cart+BIOS) и chargen (лат/кир) — вшиты в заголовки
- RAM 128K — один статический блок `pofo_ram[0x20000]`
- `pofo_compat_h3.h` — слой совместимости display/joypad/uart/timer поверх H3
- Ввод: полная USB-клавиатура (HID→сканкод матрицы Portfolio), UART-канал (PuTTY),
  экранная клавиатура по Insert
- Вывод: HD61830 VRAM → LCD-рендер → EMU_FB → emu_scale
- UART-эхо экрана (текст DIP DOS в терминал, только изменившиеся строки, \r\n),
  команды PIN/APPS/HELP/EXIT; `PIN` — анимированный «взлом кода» в стиле Terminator 2
  (рендер `pofo_render_pin`: >TEST.0.0 → >ENTRY CODE + бегущий код → ACCESS DENIED)
- Вход с UART защищён от зависания: каждый `uart_getc` предваряется `uart_is_readable()`

## Управление

Полная карта — в `docs/HARDWARE.md`. Кратко:

| Клавиша | NES | A2600 | A5200 | A7800 | SMS/GG | Game Boy | Lynx | NGP | Mega Drive | Portfolio |
|---------|:---:|:-----:|:-----:|:-----:|:------:|:--------:|:----:|:---:|:----------:|:---------:|
| ↑ ↓ ← → | D-Pad | D-Pad | D-Pad | D-Pad | D-Pad | D-Pad | D-Pad | D-Pad | D-Pad | курсор/VK |
| Z | A | Fire | Fire | B1(A) | Button1 | B | A | **A** | **A** | буква Z |
| X | B | — | Pause | B2(B) | Button2 | A | B | **B** | **B** | буква X |
| C | — | — | — | — | — | — | — | — | **C** | — |
| A | — | — | — | — | — | — | — | — | **X** | — |
| S | Select | Select | Start | Select | **Pause** | Select | Opt1 | **Select** | **Y** | буква S |
| D | — | — | — | — | — | — | — | — | **Z** | — |
| Q | — | — | — | — | — | — | — | — | Mode | — |
| Enter | Start | Reset | Key3 | Start | Start | Start | Opt2 | **Start** | Start | Enter |
| Insert | — | — | — | — | — | — | — | — | — | VK (экранная клава) |
| ESC | Выход | Выход | Выход | Выход | Выход | Выход | Выход | Выход | Выход | удерж. ~1с — выход или EXIT |

## Настройки (Settings)

| # | Функция |
|---|---------|
| 1 | Создать папки ROM на SD (основная + alt_dir для NES/SMS, двойное подтверждение) |
| 2 | Input Test (тест кнопок NES) |
| 3 | Atari 2600 Difficulty: Novice ⇄ Expert (Enter или ←/→) |
| 4 | Sega 6-button gamepad — тест скана геймпада (сырые чтения, биты, время; UART при смене) |
| 5 | Keyboard remap (по системам, `/retro.cfg`) |
| 6 | Touch Calibration (TFT, тач TSC2046I) |
| 7 | ROM partition info (справка по разметке SD) |

Порядок отображения задаёт `set_order[]` в `settings.c` (не значения enum — от них
зависят TFT-индексы и `switch`): WiFi Transfer, Audio test tone, Volume,
A2600 Difficulty, A2600/A5200/A7800 TV mode, Input Test,
Sega pad, Keyboard remap, Touch Calibration, ROM partition info, Create folders.
Пунктов 13, окно — 12 (`SET_VISIBLE`), меню скроллится (`^`/`v` в правом верхнем/
нижнем углу), значения переключаются ←/→ или Enter.

> Настройки частоты кадра вручную **убраны** (r158). С r1179..r1182 период
> 50/60 Гц берётся автоматически из региона ядра (MD/SMS/SNES/NES); TV-режим
> 2600/5200/7800 выбирается пунктами меню. Собственный темп ядра сохранён:
> Lynx — 75 Гц (плюс слежение за потреблением I2S, r559/r560), NGP — ~61.7 Гц
> (16200 мкс), GBA — адаптивный период по TX Sample Counter (r562).

## Ввод (usb_kbd.c / usb_ohci.c)

- USB-клавиатура (boot protocol), автоповтор; OHCI1/OHCI2 (два порта)
- `usb_input_poll()` — общий ввод меню. **Клавиатура и Sega-геймпад равноправны (r155)**:
  фронт джоя обрабатывается всегда, одновременное клавиатурное событие не теряется
  (`g_kbd_saved`), затем тач-экран (если USB-устройство энумерировано) по зонам:
  верх = Up, низ = Down, середина слева = ESC, справа = Enter; только фронт касания
- USB-тач (Waveshare GT911, VID 0EEF / PID 0005): парсер HID-пакета — Report ID 0x01,
  Status бит0 = нажатие, X/Y 16-бит Little-Endian, диапазон 0..4095; `usb_touch_poll()`
- **SPI-тач TFT TSC2046I** — на CPU1 (tft_drv.c): протокол XPT2046 (Mode 1 только),
  CS=PC4 (с r703, спец. ревизия — перепаяно с PA21), калибровка 5 мишеней.
  Подробно в `docs/HARDWARE.md`

## Sega-геймпад 6-button (sega_pad.c)

> **⚠️ НЕ ЛАЗИТЬ без стенда** — подробно в начале `sega_pad.c`. Тайминги и фазы
> подобраны эмпирически; изменения ломают детект 6-btn. Проверка любого изменения —
> Settings → Sega 6-button test (C3: Z/Y/X/Mode при отпущенной крестовине).

- `sega_pad_scan()` — классический протокол Sega 6-button через PCF8574@0x20
  (bit-bang I2C ~370 кГц, TWI0 PA11=SCL/PA12=SDA): 8 уровней TH, старшие кнопки
  в ур.7 после маркера 6-btn (ур.6), скан ~1.4 мс < окна чипа 1.6 мс, idle TH=1.
  **Clash-защита линий D0-D3 (r157)**: старшая кнопка выдаётся только если линия
  не занята крестовиной (иначе «вправо» давало «фантом Mode/Select»).
- Маска пада: UP=0x01 DOWN=0x02 LEFT=0x04 RIGHT=0x08 A=0x10 B=0x20 C=0x40
  START=0x80 X=0x100 Y=0x200 Z=0x400 MODE=0x800
- **Два режима использования**: меню — слой `usb_pad_update` (кэш 12 мс + антидребезг
  3 скана); игры — прямой `sega_pad_scan()` раз в кадр из host-слоёв.
- **Re-init пада** на входе/выходе эмулятора (`sega_pad_init`) + **выход Start+Mode
  ~0.9 с** (armed + sticky в emu.c).
- **Пауза = Start, а не Mode** (r155): у всех систем правит правило маппингов в docs/HARDWARE.md.
- Встроен в меню (`usb_input_poll`) и во все хосты; Atari Portfolio — клавиатурный
  компьютер, геймпад не подключается.
- Статус: `sega_pad_get_status()` (ACK/PAD/PAD6), `sega_pad_get_scan_us()`, `sega_pad_get_raw()`

## Читы (cheatdb.c / gp_cheats.c)

> r0.181: **UI-точка входа читов убрана** (меню по S/Mode в `rom_browser.c`
> удалено). Модули cheatdb/gp_cheats и применение в ядрах остаются в коде
> (пользователь отказался от функции UI, модули не вычищены).

- `cheatdb.c/h` — менеджер: парсер `.cht` базы libretro (`/cheats/<система>/<ром>.cht`),
  регистронезависимый поиск по имени файла, включение/выключение читов, ручной ввод кода
- Применение по системам:
  - **GPGX (MD/SMS/GG)** — `gp_cheats.c`: декодеры Game Genie 8/16-бит + Action Replay;
    ROM-патчи через `z80_readmap` (переживают банкинг, `ROMCheatUpdate` вызывается ядром),
    RAM-патчи в `work_ram` раз в кадр (`RAMCheatUpdate`)
  - **NES (FCEUmm)** — `FCEUI_DecodeGG`/`DecodePAR` + `FCEUI_AddCheat`,
    `FCEU_ApplyPeriodicCheats` каждый кадр в ядре
  - **SNES (Snes9x)** — `S9xGameGenieToRaw`/`ProActionReplayToRaw` + `S9xAddCheat`,
    `Settings.ApplyCheats=true`
  - **Game Boy (binjgb)** — декодер Game Genie GB в `gameboy_host.cpp`
    (патч всех банков ROM напрямую, с compare-условием)
  - **RAW-читы `AAAA:VV[:CC]`** — универсальный формат (адрес:значение[:байт-условие])
    для систем без своего движка. Парсинг — `cheats_parse_raw`, применение каждый кадр:
    - **A2600 (Stella 2014)** — RAW-читы к новому ядру не подключены (старый
      путь `theRam[addr & 0x7F]` из MCUME ушёл вместе с ядром; читы в проекте
      отключены с r500)
    - **A5200** — `memory[addr & 0xFFFF]` (RAM 64K)
    - **A7800** — `memory_ram[addr & 0x3FFF]` (RAM 16K)
    - **Lynx (Handy)** — `Peek_RAM`/`Poke_RAM` (RAM 64K)
    - **NGP/NGPC (RACE)** — `tlcsMemReadB`/`tlcsMemWriteB` (карта памяти TLCS-900H)

## HDMI

Как в оригинальном lib-h3, без изменений:
1. PLL_DE → 432 МГц, PLL_VIDEO → 297 МГц
2. DE2 mixer0 → UI канал → framebuffer XRGB8888
3. TCON1 → LCD0 → HDMI PHY/DW-HDMI
4. Force-hotplug

Разрешение: **1024×600 @ 60 Гц**, pixel clock 51.2 МГц.

## Принципы памяти (единственный активный эмулятор)

Проект работает по модели **«в любой момент запущен ровно один эмулятор»**:
никаких параллельных запусков и совмещённых сессий. Из этого правила
вытекает вся раскладка памяти:

- **Пулы перезанимаются между запусками.** `emu_prepare()` (emu.c) перед
  каждым эмулятором сбрасывает: bump-пул ядра `gb_heap_reset()` (24 МБ,
  0x4A700000; для Atari 800 оставлен флаг `g_emu_keep_heap` — ядро кэширует
  указатели на пул между запусками) и newlib-кучу `newlib_heap_reset()`
  (sbrk-арена до 0x4EF00000). Итог: «кто запущен — тот и владелец кучи».
- **Адресные зоны переиспользуются разными ядрами.** `ROM_BUF`
  (0x50000000..0x51800000) — буфер браузера ROM для любого эмулятора, и тот
  же адрес аркады используют как ZIP_BUF1 (≤64 МБ, `cps1_host.cpp`);
  zip-зона FBNeo (0x5C000000..0x5F000000) и пул `.noinit_fbn`
  (0x54000000..0x5BF43900) свободны, когда запущен не аркадо-эмулятор.
- **BSS больших ядер вынесен в жёсткие секции с ASSERT.** `.a8_bss`
  (0x5F000000, ~1.84 МБ) и `.frodo_bss` (0x52000000, ~4.65 МБ, r1284) — NOLOAD,
  обнуляются `startup.S`, `linker.ld` держит границы `ASSERT`. Адресно они
  не пересекаются с рабочими зонами; при единичном запуске зону неактивного
  ядра можно переиспользовать под будущие (например, положить новый `.xxx_bss`
  в свободный диапазон 0x524A77C0..0x5C000000 ≈ 160 МБ или в пул FBNeo).
- **Обнуление при старте**: `.a8_bss`/`.frodo_bss` — `startup.S` (один раз при
  boot); кольцо/флаги звука — SRAM A1 (CPU2 видит без MMU).

## Карта памяти (актуально r1870; источник истины — `docs/ARCHITECTURE.md`; ниже инварианты, числа сверять `nm`)

Секция `.ring_buf` удалена из `linker.ld` (r1009): кольцо звука целиком в
SRAM A1 (r957), она была пустой (NOLOAD, ноль объектов) и не использовалась.
Согласованно удалён и её блок обнуления из `startup.S` (без меток
`_ring_buf_*` он игнорировался). С r1357 кольцо — 8192 пары:
L=0x1000..0x4FFF, R=0x5000..0x8FFF.

| Адрес | Назначение |
|-------|------------|
| 0x00000000..0x0000BFFF | **SRAM A1** (48 КБ, вне кэшей): трамплин secondary CPU `0x0..0x13`; one-shot-гейт абортов `0x18`; SMP-magic CPU2 `0x20`, CPU1 `0xC4`; статус CPU1 `0x24`, CPU2 `0x90`; пробы `0x28..0x30`; SRAM-почта калибровки/кнопок/настроек `0x34..0x8C`; A2600 diff `0x70`; флаг «игра активна» `0x74`; готовность/кольцо/флаги звука `0x94..0xC0`; diag исключений `0x880..0x8A8`; TTBR0 загрузчика `0x8B0`; кольцо L `0x1000..0x4FFF`, R `0x5000..0x8FFF`; видео-почта CPU1 `0x9000..0x9024` (выключена с r1694); MMU/ACTLR/счётчики CPU1 `0x9040..0x9070` |
| 0x40000000 | Образ (подряд): `.text` → `.init_array` → `.rodata` → `.ARM.extab/.exidx` → `.data` → `.bss` → бесплатный хвост; `.noinit_fbn` (r1191) закреплён на 0x54000000 (см. ниже) |
| 0x40000000..0x410016F4 | `.text` + init_array (0x10016F4, r1893); векторы `_vectors`=0x40000000 |
| 0x41001700..0x416B2388 | `.rodata` (0x6B0C88, r1893) — внутри вшиты Kickstart 1.3 и Workbench 1.3 (`puae_kick13_rom`, `puae_wb13_adf`), BIOS/шрифты ядер, `kSysDisk` УКНЦ 0x4122ac58 (0x12C00) |
| 0x416B86D0..0x41C99584 | `.data` (0x5E0EB4, r1893; копируется из образа; перед ним `.ARM.extab/.exidx` 0x416B2388..0x416B86D0) |
| 0x41C9A000..0x44BD96A8 | `.bss` (`_bstart1.._bend1`, 0x2F3F6A8 ≈ 47.3 МиБ, обнуляется в `startup.S`; r1544 — `ms1504_scr` в `.noinit_fbn`; r1545 — GW-буферы в `.noinit_fbn`; r1876/1877 — UKNC; r1882 — `s_fb640` в `.rgb_hi`; r1890 — `g_rot_buf` 448×256 (−224 КБ), зазор до ZIP_BUF_BIG 0x44C00000 ≈ 154 КБ) |
| 0x4A400000..0x4A402A40 | `.libh3_coherent` (DMA-структуры OHCI; NC перевод — no-op r1206). L1-копии LPAE: 0x4A40C000 (L0) + 0x4A410000..0x4A420000 (L1 ×4) |
| 0x4A420000..0x4A620000 | `.swap_buf` (2 МБ, NOLOAD, r1363) — общий буфер hot-swap дискет `cores/disk_swap.c`; заполняется из файла перед вставкой, `ASSERT` — до `.gb_heap` |
| 0x4A700000..0x4BF00000 | `_gb_heap_start.._gb_heap_end` — bump-пул кучи **24 МБ** (все ядра; `malloc/free` из `gameboy_stubs.c` в том же пуле) |
| 0x4BF00000..0x4EF00000 | **sbrk-арена** (`_sbrk`, 48 МБ) — newlib (r1243: PUAE-аллокатора больше нет); `SBRK_LIMIT=0x4EF00000` |
| 0x4F000000 | `_menu_arena` (512 слотов + имена); граница `_sbrk` |
| 0x50000000..0x51800000 | `ROM_BUF` — буфер браузера ROM (24 МБ). Аркады используют этот же адрес как ZIP_BUF1 (≤64 МБ, `cps1_host.cpp:173`); ZIP_BUF_BIG — 0x44C00000 (≤88 МБ), поэтому «24 МБ» — граница только для `rom_browser.c`, не физическая |
| 0x52000000..0x524A78A0 | `.frodo_bss` (≈ 4.65 МБ, NOLOAD, r1284/r1347) — BSS C64 (Frodo, `Retro_Screen` 4 МБ); обнуляется в `startup.S` (до r1284 — `.vice_bss`, VICE, ~31 МБ) |
| 0x53E00000..0x53E00CE4 | `.fs_bss` (r1010/r1354, NOLOAD) — ЕДИНЫЙ файловый слой прошивки `cores/fs_layer.c` (r1014: вынесен из `atari800/a8_fs.c`; глобальные `fopen/fread/open/stat` + слоты `g_files`/`g_rom_*`/`g_fd_*` + доп. файлы образа r1354); слоты валидируются magic `0xA85A5A5A` (r1011), `setvbuf`/`setbuf` перехвачены как no-op; `atari800/a8_fs.c` — мост `a8_fs_register`→`fs_register`; обнуляется в `startup.S` |
| **0x54000000..0x5BF43900** | **`.noinit_fbn` (NOLOAD, ≈127 МиБ, r1191/r1733)** — bump-пул FBNeo (`pool_mem`) и большие буферы ядер (pxt VIDEORAM/RAM/UMB/HMA/XMS, `ms1504_scr`, EP `ep_rgb32`); НЕ обнуляется при старте; блоки обнуляются владельцем при выдаче; ASSERT ≤0x5C000000. UKNC `s_fb640` — в `.rgb_hi` (r1882), не здесь |
| 0x5F000000..0x5F1D7310 | `.a8_bss` (r778, ≈ 1.84 МБ, NOLOAD) — BSS Atari 800; обнуляется в `startup.S` |
| 0x5F800000..0x5F825800 | `EMU_FB` — общий буфер эмуляторов (320×240 RGB565) |
| 0x5F900000..0x5FB58000 | HDMI framebuffer (1024×600 XRGB8888) |
| 0x5FDFD000..0x5FE01000 | стеки CPU1 (исключения + SVC, TFT-ядро) |
| 0x5FF00000..0x5FF04000 | стеки исключений core0 |
| 0x60000000 | SVC-стек core0 (растёт вниз) |

Пересечений нет. `_hend` — конец ОБРАЗА сразу после `.bss` (0x44BD96A8 на r1893),
не граница кучи и не конец DRAM (r1278, см. `h3_bare/platform/linker.ld`);
`.coherent`, `_menu_arena` и framebuffer'ы —
фиксированные адреса вне образа. Проверка адресов: `nm build/h3_bare.elf`,
`arm-none-eabi-size build/h3_bare.elf`, `arm-none-eabi-readelf -lW`.
**Числа-размеры плавают с составом прошивки:** актуальные адреса/размеры —
`docs/ARCHITECTURE.md` §2; проверка — `arm-none-eabi-readelf -SW build/h3_bare.elf`
и `nm -S`. На r1893: `.text` 0x10016F4, `.rodata` 0x6B0C88, `.data` 0x5E0EB4,
`.bss` 0x2F3F6A8, `.noinit_fbn` 0x7F43900, `.rgb_hi` 0x2E2000;
образ `h3_bare.bin` = 29 988 228 Б.
Ядро 68000 — только Musashi (Cyclone удалён в r1767), флагов выбора ядра нет.
Рендер Sega — отдельный слой `cores/cps1_opt/sys16_gfx_opt.cpp`; звук аркад —
адаптивный ресемплер `host_audio_push()` в `cps1_host.cpp`.

## Загрузочная карта памяти (r502)

### Последовательность запуска

```
SD/MMC: U-Boot SPL -> U-Boot (SPL в SRAM, U-Boot в DRAM)
-> U-Boot: gpio-настройка светодиодов, `fatload mmc 0 0x40000000 h3_bare.bin` -> `go 0x40000000` (ARM state)
   (или FEL: `sunxi-fel write 0x40000000 h3_bare.bin execute 0x40000000`)
-> startup.S @ 0x40000000: SVC mode; таблица векторов (VBAR=0x40000000);
   BSS=0 (_bstart1.._bend1, ≈47.4 МиБ, NEON-магазины r502); .noinit_fbn (пул FBNeo) НЕ
   обнуляется; .coherent NOLOAD-зона; MMU + mmu_mark_uncached(libh3_coherent_region);
   UART0 115200, LED, main()
-> main(): USB/OHCI/TFT/SD-инициализация -> меню -> эмулятор
```

### Что где лежит при загрузке/работе

| Фаза | Адрес | Что |
|---|---|---|
| U-Boot SPL | SRAM 0x0000xxxx | минимальный загрузчик из MBR SD |
| U-Boot | DRAM (низкие адреса, вне образа) | fatload/go, потом НЕ трогаем |
| Образ | 0x40000000..0x41C59ACC | h3_bare.bin целиком: .text/.rodata/.data (BSS/.noinit_fbn — NOBITS, не в файле; актуальный размер 29 723 340 Б, r1870) |
| Векторы CPU | 0x40000000 (VBAR) | startup.S, хранится в .text |
| SRAM A1 | 0x00000000..0x0000BFFF | межъядерная почта: гейт `0x18`, SMP `0x20/0xC4`, статусы `0x24/0x90`, пробы `0x28..0x30`, настройки `0x34..0x8C`, diff `0x70`, флаг «игра» `0x74`, звук `0x94..0xC0`, diag `0x880..0x8A8`, кольцо `0x1000..0x8FFF`, видео/MMU CPU1 `0x9000..0x9070` |
| Куча эмуляторов | 0x4A700000..0x4BF00000 | bump 24 МБ (`_gb_heap_start.._gb_heap_end`); маллок всех ядер |
| Пулы FBNeo/gpgx | 0x54000000..0x5BF43900 | `.noinit_fbn` 133.4 МБ (pool_mem 108 МБ с 0x55343900, не обнуляется стартом, r1191) |
| sbrk-арена (newlib) | 0x4BF00000..0x4EF00000 | растёт вверх от `_gb_heap_end` до `SBRK_LIMIT` (0x4EF00000, перед `_menu_arena` 0x4F000000); r1243: только newlib (PUAE-аллокатор удалён) |
| coherent (uncached номинально) | 0x4A400000 (резерв 1 МБ) | OHCI ED/TD/HCCA, USB-отчёты, `g_cal_*`, L1-копии (0x4A40C000..0x4A420000). NC-перевод no-op (r1206), атрибут WB от U-Boot; когерентность — SRAM-кольцо/индексы + cache_clean/invalidate USB. Данные кольца звука НЕ здесь — они в SRAM A1 (r957) |
| Меню | 0x4F000000 | `_menu_arena` |
| SAT ROM | 0x50000000..0x51800000 | `ROM_BUF` — образы ROM с SD (24 МБ) |
| Видео | 0x5F800000 (EMU_FB 150 КБ), 0x5F900000 (HDMI 2.4 МБ) | кадр эмулятора 320×240 RGB565 -> апскейл 1024×600 XRGB8888 |
| Стеки | 0x5FDFD000 (CPU1), 0x5FF00000 (core0 exc), 0x60000000 (SVC core0 вниз) | — |

### Почему так

- Образ начинается с 0x40000000 — это адрес, куда U-Boot/FEL прыгает `go`, и
  одновременно адрес векторов (VBAR); startup.S сразу ставит SVC и таблицу векторов.
- BSS/куча/коварент уезжают вверх при росте кода — линкер считает `_gb_heap_start/end`
  и `libh3_coherent_region` заново; коварент помечается MMU uncached по **символу**,
  а не хардкоду (см. `src/main.c: mmu_mark_uncached`).
- Фреймбуферы/стеки/ROM_BUF — фиксированные адреса в верхнем DRAM, вне образа,
  чтобы рост кода их не задевал.

## Загрузка

```
U-Boot SPL → U-Boot → (boot.scr: gpio-настройка светодиодов) → fatload mmc 0 0x40000000 h3_bare.bin → go 0x40000000
→ startup.S → SVC mode → BSS=0 → main()
```

Или через FEL: `sunxi-fel write 0x40000000 h3_bare.bin execute 0x40000000`

## Производительность

A2600 (Stella 2014, r1525): точное ядро (M6502 + TIA + M6532), кадр считается
`tia.update()`, бюджет кадра 16667 мкс; замер fps на железе — после стендовой
проверки (прежние цифры MCUME — `mainloop` 7600 инструкций, `tv_draw_count`,
2–5.8 мс — к Stella не относятся). Более тяжёлые системы (A5200 — ANTIC 140K,
A7800 — MARIA 55K вызовов/кадр, Portfolio — 8088 интерпретация + LCD-рендер)
тяжелее, но укладываются.
512 МБ DRAM + Cortex-A7 @ 1.2 ГГц — запас достаточен.
### Системы сверх таблицы (добавлены после базового описания)

К базовой таблице эмуляторов (см. выше) добавлены (r0.38x..r577, все READY
в `systems.h`, точки входа в `emu.h`/`emu.c`/host-слоях):

- **Аркады (FinalBurn Neo, ядро `cps1/`, host `cps1_host.cpp`)**: CPS-1/CPS-2,
  NeoGeo/MVS, Toaplan, Cave 68K, Sega System 16, общий fbneo — рендер через
  `g_frame` (384×320) → HDMI FB; ввод через `toa_input_cache`. Элемент
  браузера — папка игры или `.zip`; Enter на папке сразу запускает набор
  (r1362; внутрь каталога браузер не входит).
- **БК-0010/0011М** — см. таблицу (прямая запись в HDMI FB).
- **МС 1504** (8088, `ms1504/ms1504_host.c`, BIOS PK300 вшит) — рендер, ввод.
- **Радио-86РК** (i8080, `rk86/` + `rk86_host.c`, монитор и знакогенератор вшиты,
  r1185) — см. раздел `rk86_host.c`.
- **Enterprise 64/128** (ep128emu, `ep128emu/` + `ep_host.cpp`, r1354) — Z80,
  видео Nick 768×288 → RLE → RGB565 → **прямая запись в HDMI FB** 768×576
  (удвоение строк, поля 128/12); звук Dave стерео 44100; 64/128 подменю
  (BASIC/EXOS вшиты), автозагрузка «имя файла + F1 START»; игры из нескольких
  файлов — `fs_register_extra()` (файлы каталога игры в ROM_BUF, ключи
  нормализованы как в ядре). C++ с RTTI+exceptions; кадровый буфер `ep_rgb32`
  (884 КБ) — в `.noinit_fbn` (адрес сверять `nm`). Папка игры в браузере — элемент запуска
  (r1362): host выбирает main-файл (`start.com`/`start`, имя каталога,
  первый `.com`/`.bas`), вызывает `ep_set_rom_dir()` и грузит остальные файлы
  каталога.
- **Apple II+ / Apple II** (`h3_bare/cores/pom2_host.c` + `h3_bare/ports/pom2/`,
  r1388) — отдельное ядро **POM2** (GPL-3.0, `ports/pom2/COPYING`), не Agat.
  Срез порта собирается целью `make pom2-port` в `build/libpom2port.a`
  (`-std=gnu++17`, RTTI включён, `-fno-exceptions -fno-threadsafe-statics`;
  `-ffreestanding` для файлов порта запрещён) и линкуется в прошивку после
  `$(OBJ)`. Платформенный слой `pom2_h3.cpp`: ПЗУ и образ диска приходят
  БАЙТАМИ (`Memory::loadAppleIIRom`, `DiskImage::loadBuffer` +
  `DiskIICard::installDisk`) — файловой системы на железе нет; кадр
  `Apple2Display` → RGBA `uint32_t` (до 560×320, `pom2_h3_pixels`) → напрямую в
  HDMI-фреймбуфер (`emu_show_rgba_int`), звук
  `SpeakerDevice` → `i2s_push_block` парами 48 кГц, клавиатура
  `setKeyHeld`/`queueKey` (`$C000`/`$C010`), джойстик
  `setPaddle`/`setPaddleButton` (`$C061-$C067`/`$C070`). ПЗУ Apple II+ 12 КБ
  вшито (`agat_rom_apple2p`, `apple2p.rom`, грузится на `$D000`); формат
  образа определяется по расширению (`.dsk .do .po .nib .woz`). Агат-9
  остаётся на Agat Emulator (`agat_host.c`, `SYSTEM_9`).
- **Game & Watch / Электроника** (`h3_bare/cores/gw` + `gw_host.cpp`, r1544;
  murmulator, GPLv3) — чиповый эмулятор Sharp SM500/SM5A/SM510/SM511. ROM —
  формат LCD-Game-Shrinker (`.gwm`, заголовок 150 Б) приходит из rom_browser в
  ROM_BUF; `gw_romloader` раскладывает секции (фон-индексы, сегменты, программа,
  клавиатура, музыка). Рендер: ядро пишет 8-бит индексы кадра 320×240 в
  `gw_frame_indices` (`.noinit_fbn`), каждый кадр буфер предзаполняется фоном
  (`gw_background`, эталон `gw_set_background`); host конвертирует в RGB565
  (EMU_FB) и выводит через **DE2 GSU ×2** (640×480 по центру 1024×600,
  32bpp-буфер `gw_rgb32` в `.noinit_fbn`; fallback — CPU ×2; на выходе
  `h3_de2_ui_restore()`). Звук: пьезо 544 байта/кадр → ресемпл 32768→48000 →
  `i2s_push_block`. Вход: 8 бит ядра (D-Pad, GAME A/B, TIME, GAME) плюс
  программные биты 10/11 (TIME-режим/ALARM); сброс — `gw_system_reset()` по
  фронту. Меню: пункт «Game & Watch» раскрывает подменю IM-XX
  (`/roms/gw/RUS`) / G&W (`/roms/gw/ENG`).
- **Hot-swap дискет (F12, r1363)** — `cores/disk_swap.c`. Хост регистрирует
  `emu_disk_ops_t` (число приводов, расширения, `in_memory`, callback вставки)
  и зовёт `emu_disk_poll()` в начале кадра до чтения клавиатуры. F12 открывает
  список образов каталога, где запущена игра (`emu_disk_set_dir` из
  `rom_browser.c`). Файл читается в `.swap_buf`
  и передаётся callback-вставки; клавиши после оверлея
  дожидаются отпускания. Подключены: Apple II+ (POM2, 2 привода, r1396),
  Агат (Agat FDD, 1 привод), Fuse (disk
  control API), C64/Frodo (`IEC::SwapDrive`, 2), CPC (`cpc_dsk_load`, 2),
  Amiga/ UAE4All
  (`amiga_swap_disk`, 1), Atari 800 (`SIO_Mount`, 1), MSX (r1369: fMSX WD1793 +
  вшитые DISK.ROM/MSXDOS2, `ChangeDisk`+`rfopen`, 1), Enterprise (r1369:
  `setDiskImageFile` на WD177x через файловый слой fs_layer, 1).
  MS1504/BK образов дисков не используют.
- **Плановые компьютеры** (в `systems.h`, ядер в дереве нет): CPC (8 «готово-консольных», см. отдельно), остальные — см. `docs/ROADMAP.md`.
  C64 — READY (Frodo, r1284), Atari 8-bit — READY (r975 звук).

### Звук (актуально, r1351)

Вывод звука **возвращён** (r895..r902, решение владельца отменяет r777):
`i2s.c` — рабочий слой (ring в SRAM A1 → CPU2 доливает TX FIFO,
guard `TXE_CNT`, темп = аппаратный FIFO 48 кГц), аппаратный I2S0
инициализируется (`i2s_init`, PLL 24.576 МГц, PMC0 PA18/19/20, PA10-SD),
`cpu2_audio_entry` — вечный цикл долива. Синтез в ядрах и host-слоях
**сохранён** (правило владельца): вызовы `i2s_push_sample()` / `i2s_*`
остаются и реально выводятся. Ресемплеры host-слоёв (GBA 32→48, NGP/ZX/PCE
44.1→48, A8/CPS 44.1→48 (r975), BK, Lynx, NES, SNES, аркады) работают в
боевом режиме; Frodo (C64) — 44.1 кГц, ресемплер в 48 кГц I2S.
Детали дельт — `docs/HANDOVER.md` (r895..r902, r957, r975), меню настроек: «Audio test
tone» и «Volume» (r896..r898).

### CPU2 (аудио-ядро; долив I2S с r895)

CPU2 стартует рано (`main.c: h3_cpu_start(2, cpu2_entry)` ДО `i2s_init`), его
точка входа `cpu2_audio_entry` (`i2s.c`) — вечный цикл: приём команд почты
(PAUSE/RESUME), `i2s_poll_fill()` (долив ring → TX FIFO, burst, NOP-backoff
при пустом кольце/полном FIFO). Стек — 0x5FC01000, свои банки исключений,
NEON включается в `startup.S` до C-кода. **Данные кольца и индексы wr/rd/sync —
в SRAM A1** (r1357: L=0x1000..0x4FFF, R=0x5000..0x8FFF, 8192 пары — обмен
данных через DRAM между ядрами ненадёжен в обе стороны); почты `g_audio_*` —
в `.coherent` (write-back; NC-перевод — no-op r1206), флаги CPU2 — SRAM-дубли.

Задел: H3 = 4 ядра; CPU3 свободен (оффлоад рендера/скейла — отдельная дельта).


## Карта памяти и правила размещения

# MEMORY — карта памяти и правила размещения (актуально r1893)

> Источник истины по адресам: `linker.ld` + `nm/readelf build/h3_bare.elf`.
> Таблицы DRAM пересняты на r1893:
> `.text` = 0x40000000, размер 0x10016F4; `.rodata` = 0x41001700, 0x6B0C88;
> `.data` = 0x416B86D0, 0x5E0EB4; `.bss` = 0x41C9A000..0x44BD96A8
> (0x2F3F6A8 ≈ 47.3 МиБ), `_bstart1`=0x41C9A000, `_bend1`=`_hend`=0x44BD96A8,
> `_coherent_end`=0x4A402A40, `h3_bare.bin` = 29 988 228 Б (r1893, Pang/Snow Bros).
> Cyclone/cz80 удалены в r1767 — отдельных сборок ядра 68000/Z80 нет.
> При изменении состава секций — обновлять этот файл.
> Правила безопасной работы с MMU — `docs/PITFALLS.md`; модель памяти —
> `docs/ARCHITECTURE.md`.

---

### 1. Главный принцип

**В любой момент запущен ровно один эмулятор.** Из этого следует:

- пулы перезанимаются между запусками: `emu_prepare()` сбрасывает
  `gb_heap_reset()` (bump-пул `.gb_heap`) и `newlib_heap_reset()`
  (sbrk-арена); `puae_heap_reset()` — отдельно для Amiga;
- при выходе из эмулятора: `emu_audio_stop()`/`i2s_ring_reset()`, DE2
  возвращается на штатный буфер;
- «зоны разных ядер» могут пересекаться по адресам, потому что simultaneity
  нет (например ROM_BUF и zip-буфер аркад, `.noinit_fbn` и DRAM-пулы).

**Правило:** память берём при запуске, отдаём при выходе; не добавляем
новых «жёстких» секций без `ASSERT` в `linker.ld` и без записи здесь.

---

### 2. DRAM: разделы образа (linker.ld, `readelf/nm` r1893)

| Диапазон | Размер | Секция | Что это |
|---|---|---|---|
| `0x40000000..0x410016F4` | ≈16.0 МБ | `.text` | код + init_array (0x10016F4, r1893), векторы `_vectors`=0x40000000 |
| `0x41001700..0x416B2388` | ≈6.7 МБ | `.rodata` | константы, вшитые BIOS/шрифты ядер |
| `0x416B86D0..0x41C99584` | ≈5.9 МБ | `.data` | инициализированные данные; внутри Kickstart 1.3 (`puae_kick13_rom`) и Workbench 1.3 (`puae_wb13_adf`); адреса плавают с порядком объектов — сверять `nm` |
| `0x41C9A000..0x44BD96A8` | ≈47.3 МиБ | `.bss` | `_bstart1`=`0x41C9A000`, `_bend1`=`_hend`=`0x44BD96A8` (r1893; растёт с ядрами — всегда сверять `nm`); внутри: `tft_fb`=0x41CEB4A0 (0x4B000), `vx_fb`=0x42BB0680 (0x42108), `g_hdd_stream`=0x43951420 |
| `_bend1`..`0x44C00000` | 0x26958 (≈154 КБ) | **свободно** | от конца `.bss` до ZIP_BUF_BIG; при запуске аркад зона перекрывается ZIP_BUF_BIG (`0x44C00000..0x4A400000`, ≤88 МБ). Запас меньше 256 КБ — новые буферы сюда не ставить без `ASSERT` |
| `0x4A400000..0x4A402A40` | 10816 Б | `.libh3_coherent` | `_coherent_start`=`0x4A400000`, `_coherent_end`=`0x4A402A40` (r1870; внутри `g_mbr` 0x4A402300) |
| `0x4A402A40..0x4A40C000` | ≈37.5 КБ | **свободно** | под таблицы/буферы (занято guard-маркерами r1245: 128 Б) |
| `0x4A40C000..0x4A410000` | 4 КБ | **L0-таблица (LPAE)** | копия, `TTBR0` указывает сюда (r1202) |
| `0x4A410000..0x4A420000` | 16 КБ | **L1-таблицы (LPAE)** | 4 копии, по 4 КБ: 0x4A410000/…11…/…12…/…13… |
| `0x4A420000..0x4A620000` | 2 МБ | `.swap_buf` | буфер hot-swap дискет (`disk_swap.c`, NOLOAD, r1363); содержимое заполняется из файла перед вставкой, `ASSERT` — до `.gb_heap` |
| `0x4A620000..0x4A700000` | ≈896 КБ | **свободно** | между `.swap_buf` и `.gb_heap` |
| `0x4A700000..0x4BF00000` | 24 МБ | `.gb_heap` | bump-пул `malloc/calloc/realloc/free` ядер (`gameboy_stubs.c`) |
| `0x4BF00000..0x4EF00000` | 48 МБ | **sbrk-арена** | newlib `_sbrk` (PUAE-аллокатор удалён r1243) |
| `0x4EF00000..0x4F000000` | 1 МБ | резерв | граница sbrk |
| `0x4F000000` | — | `_menu_arena` | 512 слотов меню + имена |
| `0x50000000..0x51800000` | 24 МБ (номинал) | `ROM_BUF` | `rom_browser.c:24`: сюда грузится образ ROM; `fs_layer` (A8/C64) смотрит на этот же адрес. Аркады берут его как `ZIP_BUF1` (только zip ≤64 МБ) — см. §5 |
| `0x51800000..0x52000000` | 8 МБ | **свободно** | — |
| `0x52000000..0x524A78A0` | ≈4.65 МБ | `.frodo_bss` | BSS C64 (Frodo, `Retro_Screen` 4 МБ и пр.), NOLOAD, обнуляется startup.S |
| `0x524A78A0..0x53E00000` | ≈25 МБ | **свободно** | |
| `0x53E00000..0x53E00CE4` | 3300 Б | `.fs_bss` | единый файловый слой `fs_layer.c` (+ доп. файлы образа, r1354), NOLOAD |
| `0x53E00CE4..0x54000000` | ≈2 МБ | **свободно** | |
| `0x53000000..0x532E2000` | 2.88 МБ | `.rgb_hi` | r1650: кадровые буферы `cps_rgb32` (0x5305A000, 0x1C0000), `s32x_rgb32` (0x5321A000, 0x4B000), `g_fb` (0x53265000, 0x7D000, Atari ST Castaway), NOLOAD; r1882 — `s_fb640` УКНЦ (0x53000000, 0x5A000) стоит первым; `_rgb_hi_end`=0x532E2000 (`ASSERT` — до 0x53E00000). Зона 0x524A78A0..0x53E00000 свободна (выше `frodo_Retro_Screen`) |
| `0x54000000..0x55343900` | ≈19.3 МБ | начало `.noinit_fbn` | 32-битные кадровые буферы (`sg_rgb32` 0x54107700, `sms_rgb32` 0x54137700, `md_rgb32` 0x54167700, `gg_rgb32` 0x541B2700, `gba_rgb32` 0x541C8F00, `pce_rgb32` 0x5430B700, `vecx_rgb32` 0x54392700 (0x84210) и др.) — лежат ПЕРЕД пулом FBNeo, поэтому не отнимают у него память; адреса плавают, сверять `nm` |
| `0x55343900..0x5BF43900` | 108 МБ | пул FBNeo | `pool_mem` (`BurnInitMemoryManager`) = 0x55343900, size 0x06C00000, NOLOAD, НЕ обнуляется. `_hend` — это конец ОБРАЗА (`_bend1`), а не конец пула (r1278); `ASSERT` размера `.noinit_fbn`: ≤0x08000000 (верх 0x5C000000) |
| `0x5BF43900..0x5C000000` | ≈0.75 МБ | **свободно** | запас между концом пула FBNeo (r1650) и ZIP_BUF2 |
| `0x54000000..0x54800000` | 8 МБ | `.gbc_bss` | копия ROM Game Boy (`g_gb_rom_copy`, gameboy_host.cpp) — НАЛОЖЕНА на начало пула `.noinit_fbn` (r1550): владелец времени один, GB и FBNeo/CPS одновременно не работают, зоны переиспользуются |
| `0x54800000..0x54AE8D80` | ≈3.1 МБ | **свободно** | r1582: `.ast_bss` удалена вместе со старым ядром Atari ST (WinUAE); ядро Castaway держит BSS в общем `.bss` |
| `0x5C000000..0x5F000000` | 48 МБ | `ZIP_BUF2` (аркады) | `cps1_host.cpp:116`: zip BIOS/родительского сета; занимается только при запуске FBNeo/CPS |
| `0x5F000000..0x5F1D7310` | ≈1.84 МБ | `.a8_bss` | BSS Atari 800, NOLOAD |
| `0x5F1D7310..0x5F400000` | ≈2.2 МБ | **свободно** | |
| `0x5F400000..0x5F660000` | 2.4 МБ | `FB_ADDR_BACK` | второй HDMI-кадр (double buffer, r1183) |
| `0x5F660000..0x5F800000` | ≈1.6 МБ | **свободно** | |
| `0x5F800000..0x5F825800` | 150 КБ | `EMU_FB` | 320×240 RGB565 — общий кадр ядер |
| `0x5F825800..0x5F900000` | ≈3.3 МБ | **свободно** | |
| `0x5F900000..0x5FB58000` | ≈2.34 МБ | `FB_ADDR` | HDMI 1024×600 XRGB8888 |
| `0x5FB58000..0x5FBFD000` | ≈660 КБ | **свободно** | |
| `0x5FBFD000..0x5FC01000` | 16 КБ | стеки CPU2 | UND 0x5FBFD000, ABT 0x5FBFE000, IRQ 0x5FBFF000, FIQ 0x5FC00000, SVC 0x5FC01000 |
| `0x5FC01000..0x5FDFD000` | ≈2 МБ | **свободно** | |
| `0x5FDFD000..0x5FE01000` | 16 КБ | стеки CPU1 | UND 0x5FDFD000, ABT 0x5FDFE000, IRQ 0x5FDFF000, FIQ 0x5FE00000, SVC 0x5FE01000 |
| `0x5FE01000..0x5FF00000` | ≈1 МБ | **свободно** | |
| `0x5FF00000..0x5FF04000` | 16 КБ | стеки исключений core0 | UND 0x5FF00000, ABT 0x5FF01000, FIQ 0x5FF02000, IRQ 0x5FF03000 |
| `0x5FF04000..0x60000000` | ≈1 МБ | **SVC-стек core0** | растёт ВНИЗ от 0x60000000; ниже 0x5FF04000 уходить нельзя |
| `0x60000000` | — | конец DRAM | 512 МБ = 0x40000000+0x20000000 (2 × K4B2G16 по 256 МБ) |

Всё, что выше `0x60000000`, — не DRAM (обращения приведут к abort).

#### Порт Apple II (POM2, r1388+)

- Кадр Apple II отдаётся как RGBA `uint32_t` (`pom2_h3_pixels`) и пишется
  **напрямую в HDMI-фреймбуфер** (`emu_show_rgba_int` → `fb_draw_addr`), без
  отдельного промежуточного RGB565-буфера POM2. Ниже — только статика порта
  в `.bss`.
- Статика порта в `build/libpom2port.a` тоже уходит в `.bss`: кольцо событий
  `SpeakerDevice` (16 384 × 8 Б = 128 КБ), плюс `s_audio` (4 КБ, `0x44B6F318`
  на r1408) в хосте.
- Объекты машины (`Memory`, `M6502`, `Apple2Display`, `DiskIICard`) — `new`
  из newlib sbrk-арены (`0x4BF00000..0x4EF00000`). `emu_prepare()` в начале
  `emu_run_apple2_pom2()` сбрасывает арену: без него каждый запуск терял
  несколько МБ и на пятом `new Memory()` был data abort (r1391).
- Образ диска: копия 143 360 Б в `DiskImage::loadBuffer` + 35 дорожек по
  6 656 Б (≈233 КБ) nibble-буфера — в той же арене, освобождаются её сбросом.
- Звук — как у всех: пары в кольцо I2S в SRAM A1 (§3), `i2s_push_block`.

---

### 3. SRAM A1 (0x00000000..0x0000BFFF, 48 КБ; без MMU у CPU1/CPU2)

Единственная зона, надёжно видимая всем трём ядрам (CPU1/CPU2 работают с
MMU off). Здесь живут почта, синхронизация и звуковое кольцо.

| Адрес | Назначение |
|---|---|
| `0x18` | one-shot гейт обработчиков исключений (сбрасывается в `_start`) |
| `0x20` | SMP-magic **CPU2** (звук), `0x13579BDF` — писатель `cpu2_entry` |
| `0x24` | статус CPU1 (TFT): `1` — ядро вошло, `0x0E` — прыжок в `tft_core_main`, `2`/`9` — стадия TFT, `0xEF` — вернулись |
| `0x28..0x30` | пробы/диагностика SMP |
| `0x34..0x8C` | SRAM-почта: калибровка тача, кнопки, меню настроек TFT (см. `tft_drv.c`) |
| `0x74` | r162: «игра активна» — core0→CPU1, заморозка TFT-цикла |
| `0x90` | статус CPU2 (audio): `0xA2` — в трамплине |
| `0x94` | SRAM-дубль `g_i2s_ready` (CPU2 видит без MMU) |
| `0x98` | индекс кольца `wr` (продюсер core0) |
| `0x9C` | индекс кольца `rd` (потребитель CPU2) |
| `0xA0` | флаг синхронизации `ring_sync` |
| `0xA4` | `AUDIO_PAUSED` (core0→CPU2: 1 — пауза, FIFO не писать) |
| `0xA8` | `AUDIO_ACTIVE` (core0→CPU2: 1 — идёт игра); CPU2 не читает — диагностика |
| `0xAC` | `AUDIO_FW` (CPU2→core0: пар отдано в FIFO) |
| `0xB0` | `AUDIO_SKIP` (CPU2→core0: срабатываний «FIFO полон») |
| `0xB4` | `AUDIO_BEAT` (CPU2→core0: виток цикла) |
| `0xB8` | `AUDIO_CMD` (core0→CPU2, пауза/резюме) — читает `i2s_audio_poll_cmd` |
| `0xBC` | `AUDIO_ACK` (CPU2→core0: последняя исполненная команда) |
| `0xC0` | стадия CPU2 (`g_cpu2_stage`) |
| `0xC4` | r1727: SMP-magic **CPU1**, `0x13579BDF` — писатель `cpu1_entry` |
| `0x880..0x8A8` | счётчики/дамп исключений (DFAR/LR/DFSR/MPIDR) |
| `0x8B0` | TTBR0 загрузчика, сохранённый startup.S (r1200, диагностика) |
| `0x1000..0x4FFF` | кольцо звука L: 8192 × int16 (16 КБ), r1357 |
| `0x5000..0x8FFF` | кольцо звука R: 8192 × int16 (16 КБ), r1357 |
| `0x9000` | r1683: видео-конвейер — номер задачи `req` (core0→CPU1) |
| `0x9004` | r1683: `done` — номер завершённой задачи (CPU1→core0) |
| `0x9008/0x900C` | r1683: адрес источника (pBurnDraw) / приёмника (`cps_rgb32[n&1]`) |
| `0x9010..0x901C` | r1683: `w`, `h`, страйд источника, флаг поворота 180° |
| `0x9020/0x9024` | r1683: адрес LUT (не используется с r1688) / длительность задачи (мкс) |
| `0x9040..0x9048` | r1685: `TTBR0`/`TTBCR`/`DACR` core0 для MMU вторичных ядер |
| `0x904C` | r1685: фактический SCTLR CPU1 после включения MMU/кэшей |
| `0x9050` | r1685: маска SCTLR для `orr` на CPU1 (с r1688 — `M\|I`, без D-cache) |
| `0x9054` | r1686: SCTLR CPU1 ДО нашей записи (что оставил U-Boot) |
| `0x9058` | r1687: флаг готовности MMU CPU1 (1 = числа в `0x904C/0x9054` валидны) |
| `0x905C` | r1689: счётчик итераций воркер-цикла CPU1 («ядро живо») |
| `0x9060` | r1689: стадия CPU1 (1 = воркер-цикл, 2 = TFT-цикл) |
| `0x9064` | r1689: сколько задач видеоконвейера принял CPU1 |
| `0x9070` | r1716: фактический ACTLR CPU1 (SMP-бит после включения кэшей) |

Почта `0x9000..0x9027` — этап A (видеоконвейер CPU1); **с r1694 конвейер
выключен** (`k_vidw_enable = 0` в `cps1_host.cpp`), почта сохранена под этап B.
Параметры MMU `0x9040..0x9050` — для включения MMU/кэшей на вторичных ядрах
(CPU1 — с r1685; CPU3 — по тому же образцу).

SRAM A1 на H3 — 48 КБ (`0x0000..0xBFFF`): кольцо кончается на `0x9000`,
счётчики/почта лежат ниже `0xC8`, занято: `0x9000..0x9027` — почта
видео-конвейера r1683, `0x9040..0x9070` — параметры MMU и ACTLR r1685/r1716;
запас `0x9028..0x903F` и `0x9074..0xBFFF` свободен (кольцо `0x1000..0x8FFF`
дальше).

**Правило:** новые межъядерные флаги — только сюда (SRAM), не в DRAM:
направление core0→CPU2 через DRAM ненадёжно, а CPU2→core0 не работает вовсе
(история r928/r953 — индексы и кольцо поэтому в SRAM).

**Опыт r1687 (не догма):** строки/структуры через почту передавать пытались —
на практике это ненадёжно, поэтому в коде через почту идут только числа, а
признак готовности читающий ждёт отдельно (как `0x9058` для MMU CPU1; в видео-
и DCS-почте его роль играют номер задачи и порог циклов). Логи печатает то
ядро, которое их пишет. Это выстраданный опыт, а не запрет: при обоснованной
необходимости решение принимает владелец.

**Правило кэшей вторичных ядер (r1688, актуально r1695):** SRAM A1 в таблицах
U-Boot — Normal-память, поэтому D-cache на CPU1/CPU3 включать НЕЛЬЗЯ — почта и
флаги перестают быть видны между ядрами (стенд r1686). Разрешено `SCTLR = M|I`:
I-cache ускоряет выборку, данные идут напрямую, обмен через SRAM работает.
(r1692 пробовал `M|C|I` ради видео-конвейера — откат r1695 за ненадобностью:
конвейер выключен.)

---

### 4. MMU: LPAE (long descriptors) — как устроено сейчас

Стенд: U-Boot 2025.01 работает в **LPAE** (`TTBCR.EAE=1`,
`TTBCR=0x80000F00`), таблицы 64-битные:

- `TTBR0 = 0x4A40C000` — **L0-копия** (4 КБ, 512 записей × 8 байт);
- записи L0 ссылаются на **L1-копии**: `0x4A410000`, `0x4A411000`,
  `0x4A412000`, `0x4A413000` (по 4 КБ; 2-МБ блоки);
- копии сделаны `startup.S` (r1202) ДО установки стека; оригинальные таблицы
  U-Boot лежат в `0x5FFF1000/0x5FFF2000` и **затираются стеком** — после
  копирования это безопасно;
- `TTBR1` — мусор, не используется (`TTBCR.N=0` — TTBR0 покрывает всё
  VA-пространство; запись L0 в LPAE покрывает 512 ГБ, запись L1 — 1 ГБ).
  **TTBCR/TTBR0/TTBR1 не менять.**

MAIR (снято со стенда):

| MAIR | Значение | Индексы |
|---|---|---|
| `MAIR0` | `0xFFEEAA00` | 0 = Device-nGnRnE (периферия), 1 = `0xAA` (Normal WT), 2 = `0xEE` (Normal WB WA), 3 = `0xFF` (Normal WB WA) |
| `MAIR1` | `0x44E048E0` | 4 = `0xE0`, 5 = `0x48`, 6 = `0xE0`, **7 = `0x44` = Normal Non-cacheable** |

Фактические AttrIndx: **периферия = 0**, **DRAM = 2 (WB)**. Прочие индексы
принадлежат U-Boot — занимать их нельзя (r1203: подмена индекса 4 сломала
USB).

**Что можно/нельзя:**

- `mmu_mark_uncached()` — намеренный **no-op** (r1206): перевод `.coherent`
  в NC ломает OHCI (r1203/r1205). Когерентность держат `cache_clean/
  invalidate` (USB), SRAM-кольцо (r957) и SRAM-индексы (r929);
- любые правки карты — только 64-битными long-дескрипторами; short-формат
  в LPAE-таблицу писать нельзя (r1194-r1201 — не работало вообще);
- `AP[2:1]` в LPAE: `0b01` = RW (EL1+EL0), `0b11` = **RO** (r1202 поймал
  Permission fault на записи в HCCA);
- новые DMA-буферы: класть в `.coherent` (или отдельный регион), но
  **не менять атрибуты** без анализа последствий для OHCI.

---

### 5. Кто чем владеет (пулы и переиспользование)

| Зона | Владелец | Сброс/освобождение |
|---|---|---|
| `.gb_heap` 24 МБ | `malloc/calloc/realloc/free` в `gameboy_stubs.c` (все ядра) | `gb_heap_reset()` в `emu_prepare()`; A8 ставит `g_emu_keep_heap=1` |
| sbrk 48 МБ | newlib-куча + `puae_malloc/calloc/realloc/free/strdup` (Amiga) | `newlib_heap_reset()` в `emu_prepare()`; `puae_heap_reset()` в `emu_run_amiga` |
| `ROM_BUF` 0x50000000 (24 МБ) | `rom_browser.c:24` — загрузка ROM; `fs_layer`/`a8_fs` (образы C64/A8) | перезаписывается при каждом запуске ROM |
| `ZIP_BUF1` 0x50000000 (≤64 МБ) / `ZIP_BUF_BIG` 0x44C00000 (≤88 МБ) | `cps1_host.cpp:146-150` — zip аркад (NEOGEO ≈84 МБ → ZIP_BUF_BIG), лимит `ZIP_MAX`/`ZIP_MAX_BIG` | перезаписывается при запуске аркады |
| `ZIP_BUF2` 0x5C000000 (≤48 МБ) | `cps1_host.cpp:148` — zip BIOS/родительского сета, лимит `ZIP_MAX2` | только при запуске FBNeo/CPS |
| `.noinit_fbn` ≈127 МиБ (0x54000000..0x5BF43900) | буферы ядер + пул FBNeo `pool_mem` (`_BurnMalloc`, 0x55343900, 0x06C00000 = 108 МиБ); пул — лишь часть секции | блоки обнуляются при выдаче; между аркадами не сбрасывается |
| `.frodo_bss` 4.65 МБ | C64 (Frodo, `Retro_Screen` 4 МБ) | обнуляется `startup.S` один раз |
| `.a8_bss` 1.84 МБ | Atari 800 | обнуляется `startup.S` один раз |
| `.fs_bss` | `fs_layer.c` (слоты `g_files`, `g_rom_*`, доп. файлы `g_extra` r1354) | обнуляется `startup.S` |
| `EMU_FB` / `FB_ADDR` / back | `emu.c`: скейл, меню, все host-слои | `emu_prepare()`/`fb_clear()` |

**Пересечения по адресам — норма, если не одновременно** (владелец: единый
запуск). Точные перекрытия:

- `ZIP_BUF1` (≤64 МБ: 0x50000000..0x54000000) накрывает `.frodo_bss`
  (0x52000000..0x524A78A0) и `.fs_bss` (0x53E00000..0x53E00CE4). Аркады не
  используют `fs_layer` (CPS1/FBNeo читают ROM напрямую в ZIP_BUF1), а
  C64-ядро и аркады вместе не запускаются — потому перекрытие допустимо;
- `.noinit_fbn` начинается 0x54000000 и может расти до 0x5C000000 (ASSERT);
- `s32x_rgb32` (r1493, 32X), `gba_rgb32` (r1494, GBA), `lynx_rgb32` (r1497,
  Lynx), `snes_rgb32` (r1498, SNES), `gb_rgb32` (r1499, GB/GBC), `ngp_rgb32`
  (r1500, NGP/NGPC), `gg_rgb32` (r1503, Game Gear), `nes_rgb32` (r1504, NES),
  `md_rgb32` (r1505, Mega Drive), `col_rgb32` (r1507, ColecoVision),
  `pce_rgb32` (r1508, PC Engine), `sms_rgb32` (r1509, Sega Master System),
  `sg_rgb32` (r1510, SG-1000), `vecx_rgb32` (r1511, Vectrex), `gw_rgb32`
  (r1545, Game & Watch; 320×240, 0x542adb00) и `cps_rgb32`
  (r1512, CPS-1/CPS-2/NEOGEO/Toaplan/Cave/Sega16/FBNeo) —
  32-битные DE2-буферы
  кадров, объявлены `static` в `.noinit_fbn`. DE2 GSU читает их по DMA
  (UI-слой PITCH = INSIZE); каждый кадр буфер перезаписывается конверсией в
  XRGB8888 целиком, поэтому переиспользование между системами чистое (в
  момент времени активен только один эмулятор). **r1545:** у G&W два буфера:
  `gw_rgb32` (32bpp XRGB8888 для DE2 GSU, 0x542adb00) и `gw_frame_indices`
  (8-бит индексы кадра 320×240, 0x542f8b00); кадр-буфер предзаполняется фоном
  каждый кадр (иначе фон чёрный и остаётся картинка прошлой игры). **r1495:** `gba_rgb32` упакован
  240×160 (строки по 240 слов) — DE2 PITCH = INSIZE, страйд EMU_FB 320
  учитывается при конверсии построчно (иначе строки «разъезжаются»);
  **r1502:** геометрия GSU GBA — stretch на всю высоту FB_H=600
  (dst_w=240×600/160=900, dx=62), как NGP r1501; `s32x_rgb32` — 320×240 (весь
  EMU_FB, страйд совпадает с PITCH); `lynx_rgb32` — 160×102 (строки по 160
  слов, из собственного буфера `lynx_fb`); `snes_rgb32` — w×h (256×224/239
  или 320 после клампа hi-res 512, строки по w слов, из EMU_FB построчно);
  `gb_rgb32` — 160×144 (строки по 160 слов, источник RGBA8888 `FrameBuffer`
  binjgb — альфа отбрасывается, минуя RGB565); `ngp_rgb32` — 160×152 (строки
  по 160 слов, источник `drawBuffer` со страйдом SIZEX=320, как GBA r1494;
  геометрия GSU — stretch на всю высоту FB_H=600, r1501); `gg_rgb32` — 160×144
  (строки по 160 слов, источник EMU_FB со страйдом 320 после `gpgx_render_emu`;
  геометрия GSU — stretch на всю высоту FB_H=600, dst_w=666, r1503);
  `nes_rgb32` — 256×240 (строки по 256 слов, источник EMU_FB со страйдом 320,
  кадр строит `fceumm_run_frame` с деэмфазис-палитрой; геометрия GSU — stretch
  на всю высоту FB_H=600, dst_w=640, dx=192, r1504); `md_rgb32` — переменный
  w×h (256/320×192/224/240 — макс. 320×240, строки по w слов, источник EMU_FB
  со страйдом 320 после `gpgx_render_emu`; порядок размера как у `emu_scale`
  вызова: w=vp_w>0?vp_w:320, h=vp_h>0?vp_h:224; геометрия GSU — stretch на
  всю высоту FB_H=600, dst_w=w×600/h, кламп 1024, dx по центру, r1505;
  **r1506:** слой DE2 перекалибруется при смене w/h — статические
  `g_md_gsu_w/g_md_gsu_h` (размер, на который откалиброван слой), иначе
  игры, меняющие H32⇄H40/NTSC⇄PAL в рантайме, читаются со старым PITCH и
  «строки разъезжаются»); `col_rgb32` — 256×192 (строки по 256 слов,
  источник EMU_FB со страйдом 320 после `coleco_run_frame` (ядро рисует в
  `g_col_fb`, pitch 256); геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=256×600/192=800, dx=112, r1507); `pce_rgb32` — переменный w×h
  (макс. 256×240, строки по w слов, источник EMU_FB со страйдом 320 после
  `host_video` (кламп w до 256); фактический размер кадра `g_pce_frame_w/h`
  из `host_video`; геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=w×600/h, кламп 1024, dx по центру, r1508; **слой перекалибруется при
  смене w/h — `g_pce_gsu_w/h` (урок r1506)**, PCE в штате 256×240, бывает
  224 строки); `sms_rgb32` — 256×192 (строки по 256 слов,
  источник EMU_FB со страйдом 320 после `gpgx_render_emu(256,192)`
  в `sms_run_frame`; геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=256×600/192=800, dx=112, r1509); `sg_rgb32` — 256×192 (строки по 256
  слов, источник EMU_FB со страйдом 320 после `gpgx_render_emu(256,192)`
  в `sg_run_frame`; геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=256×600/192=800, dx=112, r1510); `vecx_rgb32` — 330×410 (строки по
  330 слов, источник vx_fb RGB1555 (серый, vx_rgb1555) — конверсия как была
  в программном `vx_render_hdmi`; геометрия GSU — stretch на всю высоту
  FB_H=600, dst_w=330×600/410=482, dx=271, r1511 — перевод Vectrex с
  прямого писателя в FB_ADDR на аппаратный GSU); `cps_rgb32` — переменный
  w×h (макс. 384×320, строки по w слов, источник pBurnDraw (RGB565, страйд
  nBurnPitch/2) напрямую, минуя FB_ADDR/EMU_FB; размер g_frame_w×g_frame_h:
  384×224 CPS, 304×224 NEO, 304×240 Toaplan-гор, до 384×320; геометрия GSU —
  stretch contain на всю высоту FB_H=600, dst_w=w×600/h, кламп 1024, dx по
  центру, r1512; слой перекалибруется при смене w/h — `g_cps_gsu_w/h`
  (урок r1506, MD «строки разъехались»)); `agat_rgb32` — переменный w×h
  (макс. 640×512, строки по w слов, источник `frame` (RGB565, страйд fw —
  размер по `agat_video_size`: Агат-9 512×512, Apple II 560×384, после
  `agat_video_expand`); геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=fw×600/fh, кламп 1024, dx по центру, r1513; слой перекалибруется
  при смене w/h — `g_agat_gsu_w/h` (урок r1506); программный путь —
  `emu_scale_rgb565_src_aspect` (4:3) — fallback); `cpc_rgb32` — фикс. 768×272
  (строки по 768 слов, источник `host_video` (RGB565, страйд pitch/2 — кадр
  ядра cap32, HI/EMULATION_SCALE=2, crop off); геометрия GSU — stretch на всю
  высоту FB_H=600 по аспекту ядра 24/17, dst_w=600×24/17≈847, dx≈88 по центру,
  r1514; размер фиксированный — перекалибровка при смене w/h не нужна
  (урок r1506 не применим); бордюр `h3_de2_set_bkcolor(CPC_BG)`; программный
  путь — `host_video` — fallback); `a8_rgb32` — фикс. 320×240 (строки по
  320 слов, источник EMU_FB (RGB565, страйд 320) после `host_video` — ядро
  A800 центрирует ANTIC 384×240; геометрия GSU — stretch на всю высоту
  FB_H=600, dst_w=320×600/240=800, dx=112, r1515; размер фиксированный —
  перекалибровка при смене w/h не нужна (урок r1506 не применим);
  программный путь — `emu_scale(320,240)` — fallback); `c64_rgb32` — фикс.
  384×288 (строки по 384 слов, источник `host_video` (XRGB8888, страйд
  pitch/4 — кадр ядра Frodo, VIC-II бордюр, фикс.); кадр уже 32-битный —
  пересэмпл не нужен (в отличие от Vectrex); геометрия GSU — stretch на всю
  высоту FB_H=600 по аспекту ядра 4:3, dst_w=600×4/3=800, dx=112 по центру,
  r1516; размер фиксированный — перекалибровка при смене w/h не нужна
  (урок r1506 не применим); бордюр `h3_de2_set_bkcolor(C64_BG)`; программный
  путь — `host_video` — fallback); `amiga_rgb32` — **переменный w×h** (макс.
  768×320, строки по w слов, источник `u4a_video` (RGB565, страйд pitch/2 —
  кадр ядра UAE4All, retrow×retroh: дефолт 640×256, gfx_resolution при >600);
  геометрия GSU — stretch на всю высоту FB_H=600 по аспекту ядра 4:3,
  dst_w=600×4/3=800, dx=112, r1517; **слой перекалибруется при смене w/h —
  `g_amiga_gsu_w/h` (урок r1506, «строки разъехались»)**; бордюр чёрный;
  программный путь — `emu_scale_rgb565_src_aspect` (4:3) — fallback);
  `ep_rgb32` — фикс. 768×288 (строки по 768 слов, источник `EpDisplay::drawLine`
  — RLE-декод строк Nick (linebuf, палитра RGB565 64 цв., кадр 768×288);
  геометрия GSU — stretch на всю высоту FB_H=600 4:3, dst_w=800, dx=112 по
  центру, r1518; размер фиксированный — перекалибровка при смене w/h не нужна
  (урок r1506 не применим); бордюр `h3_de2_set_bkcolor(0x00060812)`; старый
  прямой писатель в FB_ADDR — fallback);
- **r1519: паттерн активации GSU** — `*_render_frame` ВСЕГДА вызывается
  безусловно каждый кадр (setup GSU — внутри при первом вызове, флаг
  `g_*_hw_scaler_active` ставится там же); программный путь — только fallback,
  пока флаг не выставлен. Применено к 6 ядрам (A8, Агат/Apple II, CPC, C64,
  Amiga, Enterprise); эталон — MD/GG/SMS/SG r1503–r1510. Соблюдать в новых
  ядрах: НЕ вызывать `*_render_frame` внутри `if (активен)` — это гарантирует
  вечный fallback на программный путь (баг серии r1513–r1518, GSU не
  активировался никогда).
- `ms1504_rgb32` — фикс. 640×400 (строки по 640 слов, источник `ms1504_scr`
  (RGB565, страйд 640) после `ms1504_render_into`; геометрия GSU — stretch на
  всю высоту FB_H=600 4:3, dst_w=800, dx=112 по центру, r1520; размер
  фиксированный — перекалибровка при смене w/h не нужна (урок r1506 не
  применим); старый прямой писатель `ms1504_scale_to_hdmi` (960×600) —
  fallback); `msx_rgb32` — **переменный vw×vh** (макс. 320×240, строки по
  vw слов, источник EMU_FB (RGB565, страйд 320) после `PutImage` —
  image_buffer 272×228 обычные / 544×228 широкие V9938 сжаты до 320;
  геометрия GSU — stretch на всю высоту FB_H=600, dst_w=vw×600/vh, кламп
  1024, dx по центру, r1521; **слой перекалибруется при смене vw/vh —
  `g_msx_gsu_w/h` (урок r1506)**; программный путь — `emu_scale` — fallback);
  `zx_rgb32` — фикс. 320×240 (строки по 320 слов, источник EMU_FB (RGB565,
  страйд 320) после `host_video` — Timex 640×480 сжат nearest до 320×240 в
  самом host_video; геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=320×600/240=800, dx=112, r1522; размер фиксированный —
  перекалибровка при смене w/h не нужна (урок r1506 не применим);
  программный путь — `emu_scale(320,240)` — fallback); `a5_rgb32` — фикс.
  320×240 (строки по 320 слов, источник EMU_FB (RGB565, страйд 320) после
  `a5_DrawLinePal16`; геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=320×600/240=800, dx=112, r1524; размер фиксированный —
  перекалибровка при смене w/h не нужна (урок r1506 не применим);
  программный путь — `emu_scale(320,240)` — fallback); `a7_rgb32` — фикс.
  320×240 (строки по 320 слов, источник EMU_FB (RGB565, страйд 320) после
  `maria_LineReady` — строки MARIA ≤320, вертикаль растянута `(sy*EMU_H)/h`;
  геометрия GSU — stretch на всю высоту FB_H=600, dst_w=320×600/240=800,
  dx=112, r1523; размер фиксированный — перекалибровка при смене w/h не
  нужна (урок r1506 не применим); программный путь — `emu_scale(320,240)` —
  fallback); `a26_rgb32` — фикс. 320×240 (строки по 320 слов, источник
  EMU_FB (RGB565, страйд 320) после конверсии кадра TIA 160×N индексов →
  палитра → RGB565; геометрия GSU — stretch на всю высоту FB_H=600,
  dst_w=320×600/240=800, dx=112, r1525; размер фиксированный — перекалибровка
  при смене w/h не нужна (урок r1506 не применим); программный путь —
  `emu_scale(320,240)` — fallback; ядро Stella 2014 libretro, r1525);
- флаг аппаратного скейлера GBA — file-static `g_hw_scaler_active`, сбрасывается
  в `gba_init_game()` при каждом входе (r1496: без сброса повторный запуск GBA =
  чёрный экран — слой не перенастраивается после `h3_de2_ui_restore`);
- «свободно» в §2 для 0x51800000..0x54000000 и 0x5BE83900..0x5C000000 —
  только если текущая система не заняла зону под zip/пул.

---

### 6. Периферия (не DRAM, Device-атрибут, индекс 0)

| Диапазон | Что |
|---|---|
| `0x01C00000..0x01C40000` | CCU, TWI, UART0 (THR 0x01C28000), GPIO, I2S0 |
| `0x01C1B400`, `0x01C1C400` | OHCI (USB) — регистры |
| `0x01C0F000`, `0x01C10000` | MMC0/MMC1 |
| `0x01C20000` | CCU (PLL, гейты, сбросы) |
| `0x01C30000` | GPIO/PIO |
| `0x01C20800` | PIO (мюксы PA/PG) |
| `0x01C80000`.. | GIC-400 (не используется: IRQ-путь снят) |

Обращения к периферии — только Device-атрибутом; менять AttrIndx периферии
нельзя (USB-регистры требуют строгого порядка).

---

### 7. Чек-лист при добавлении нового эмулятора/буфера

1. **Память — из существующих пулов:** `malloc` (`.gb_heap`) или собственный
   bump на sbrk; сброс — в `emu_prepare()`/своём `_reset`.
2. **Новую секцию** — только по образцу `.frodo_bss`/`.a8_bss`: жёсткий VMA,
   `NOLOAD`, `ASSERT` на размер, обнуление в `startup.S`, запись в этот файл.
3. **Не занимать:** `0x5FF00000..0x60000000` (стеки core0), `0x5FBFD000..
   0x5FE01000` (стеки CPU1/CPU2), `0x4A40C000..0x4A420000` (таблицы LPAE),
   `0x4A400000..0x4A402FC0` (DMA-структуры OHCI).
4. **Межъядерная связь** — только SRAM A1; DRAM-флаги ненадёжны.
5. **MMU** — не трогать TTBCR/TTBR; при необходимости атрибутов — сначала
   прочитать MAIR и AttrIndx существующих записей (см. §4) и выбрать
   свободное, затем одна гипотеза = одна прошивка.
6. После изменений — `make clean && make`, обновить этот файл и
   `docs/HANDOVER.md`; при новом «грабле» — запись в `docs/PITFALLS.md`.

---

### 8. Быстрая сверка (команды)

```bash
arm-none-eabi-readelf -SW build/h3_bare.elf    # размеры/адреса секций
arm-none-eabi-nm build/h3_bare.elf | grep -E "_bstart1|_bend1|_gb_heap|_coherent|_menu_arena|_hend"
```

Эталонные значения r1893 (снято с `arm-none-eabi-nm -S -n build/h3_bare.elf`):
`_bstart1=0x41C9A000`, `_bend1=0x44BD96A8`, `_gb_heap_start=0x4A700000`,
`_gb_heap_end=0x4BF00000`, `_coherent_start=0x4A400000`,
`_coherent_end=0x4A402A40`, `_rgb_hi_end=0x532E2000`, `_menu_arena=0x4F000000`,
`_hend=0x44BD96A8`; `kSysDisk`=0x4122ac58 (0x12C00, вшитый RT-11 УКНЦ).
`s_fb640` УКНЦ (r1882, 640×288 RGB565, 0x5A000) — в `.rgb_hi`: 0x53000000.
`pool_mem` (FBNeo) = 0x55343900 (size 0x06C00000, 108 МБ), конец 0x5BF43900;
перед ним (0x54000000..0x55343900) лежат 32-битные кадровые буферы систем.
Имена вшитых BIOS сохранены от PUAE (r1243: сборка UAE4All переиспользует
`puae/kickstart_data.S`; собственной арены/статиков PUAE больше нет);
их адреса в `.data` плавают — брать из `nm` по имени.

Стенд-маркеры (r1204/r1206, норма):
`LPAE[..]: ttbr0=4A40C000 mair0=FFEEAA00 mair1=44E048E0`,
`l0=…4A410003 …4A411003 …4A412003 …4A413003`,
`attr 01C00000=0 40000000=2 4A400000=2 4BF00000=2 5F800000=2`.



## Вендоринг FBNeo

> r1805: Data East — `deco16ic`, `deco146`, `d_tumblep` (DEC8).
> r1806: `d_boogwing`, `d_funkyjet` (платы deco146).
> r1807: `d_cninja` (CNinja); DECO32 отложена — нужен ARM CPU.
> r1808: `d_rohga` (Rohga/Wizard Fire/Nitro Ball).
> r1809: `d_actfancr`, `decobac06` (Act-Fancer/Trio The Punch).
> r1810: `d_brkthru` (M6809).
> r1811: `d_darkseal` (Dark Seal / Gate of Doom).
> r1812: `d_dassault` (Desert Assault / Thunder Zone).
> r1813: `d_cbuster` (Crude Buster / Two Crude); Data East закрыт, кроме DECO32 (ARM).
> r1814: `d_taitosj` (Taito SJ — Jungle King, Elevator Action).
> r1815: `d_chaknpop`, `d_lkage` (Taito).
> r1816: `d_tnzs`, `tnzs_prot` (TNZS, Arkanoid 2, Dr. Toppel).
> r1817: `d_qix`, `6821pia` (Qix, Zoo Keeper, Slither).
> r1818/r1819: сервисные входы (service2–4), маппинг по `szInfo`.
> r1820: `d_asuka` (Cadash, Asuka, Galmedes).
> r1823: `d_taitof3`, `taitof3_snd`, `taitof3_video`, `es5506`, `mb87078` (Taito F3).
> r1826–r1830: F3 — opt-копия видео (`cores/cps1_opt/taitof3_video_opt.cpp`,
> `F3_OPT`), профиль частей кадра, специализация `draw_scanlines` по числу
> слоёв, бленд без таблицы `m_add_sat`; остановлено на r1830 (вариант 2).
> r1831: `d_m62`, `irem_sound` (Irem M62: Kung-Fu Master, Lode Runner 1–4).
> r1834: `d_atarisy1`, `atariic`, `atarimo`, `atarijsa`, `slapstic`, `pokey`,
> `tms5220`, `rectangle.h` (Atari System 1: Marble Madness, Indiana Jones,
> Road Blasters, Road Runner, Peter Pack Rat).
> r1835: Atari System 1 зарегистрирована в меню (`systems.h`, `SYS_DIR`
> → `/roms/AtariST1`), `emu_run_atarisy1`, флаг `g_atari`, тег `ASI`.
> r1836–r1838: ввод Atari System 1 — педаль `roadblst` (`Accelerator` как
> ось-кнопка, `0xffff` при нажатии A/B/C), джойстик `roadrunn` (две оси,
> ±0x3f0 по удержанию), инверсия оси Y (r1838).
> r1839: `d_atarisy2`, CPU PDP-11 `t11`/`t11_intf`, пункт «Atari System 2»
> (`/roms/AtariST2`), кадр 512×384 (`CPS_MAX_W` 512, `g_frame` 0x60000).
> r1840: `d_williams` (drv/pre90s), `hc55516`, пункт «Williams (Arcade)»
> (`/roms/williams`): Defender, Joust, Robotron, Sinistar, Bubbles.
> r1832/r1833: perf-логи (FPS, F3-профиль, Amiga/Frodo fps) за флагами
> `ARC_PERF_LOG`/`F3_PROFILE`/`AMIGA_PERF_LOG`/`AMIGA_SPLIT_LOG`/`FRODO_PERF_LOG`
> = 0; диагностика (machine/roms/keys/throttle/scaler/ошибки) остаётся.

## CPS-1 (Capcom Play System 1) — вендор для H3 bare-metal

Источник: **FinalBurn Neo** — https://github.com/finalburnneo/FBNeo
Коммит: `d025cfc7965474e60094d8d34ab5ff6b91121382` (2026-09-28)

**r1767 — чистый ре-импорт.** Решением владельца из дерева убраны все
эксперименты (cz80, Cyclone, профилировщик, быстрые fetch-пути, сокращённые
interleave). Файлы `src/**` возвращены к эталону `d025cfc`; остались только
порт-необходимые правки, перечисленные ниже в «Правки эталона». Правило:
не править вендорные файлы «по месту» под оптимизацию — только отдельным
слоем с замером (`docs/PITFALLS.md` §34).

**Оптимизации вне вендора (r1770–r1785).** Рендер Sega — отдельный файл
`cores/cps1_opt/sys16_gfx_opt.cpp` (NEON-спаны 18/16A/16B), включается
`SEGA_RENDER_OPT=1`; эталонный `sys16_gfx.cpp` не меняется. Namco System 2 —
opt-копия драйвера `cores/cps1_opt/d_namcos2_opt.cpp` (NEON-строки слоёв
по маске 0x00/0xFF, приоритет один раз на вызов), включается `NAMCO_OPT=1`;
эталонный `d_namcos2.cpp` не меняется. Звук аркад — адаптивный ресемплер
`host_audio_push()` в `cps1_host.cpp` (host-слой).


### Что здесь (подмножество FBNeo под CPS-1)

Скопировано из `src/` FBNeo (включается по мере порта):

| Путь здесь | Из FBNeo | Назначение |
|---|---|---|
| `src/burn/*.cpp,h` | `src/burn/` | framework burn (burn, burn_memory, burn_sound, burn_bitmap, burn_pal, tiles_generic, tilemap_generic, load, timer, hiscore, cheat, …) |
| `src/burn/drv/capcom/` | `src/burn/drv/capcom/` | драйверы Capcom: `d_cps1.cpp` (цель), `d_cps2.cpp` (CPS-2, подключён r0.272), `cps*.cpp` (mem/draw/pal/obj/run/scr/rw), `ps*.cpp` (защита FBNeo), `cpsr/cpsrd/cpst/ctv`, `kabuki`/`qs*`/`fcrash_snd`/`sf2mdt_snd` (не подключаются) |
| `src/burn/snd/` | `src/burn/snd/` | звук: `ay8910`, `burn_ym2151`, `ym2151`, `burn_ym2203`, `msm5205`, `msm6295`, `samples` |
| `src/burn/devices/` | `src/burn/devices/` | `eeprom`, `i2ceeprom`, `timekpr` |
| `src/cpu/m68k/` | `src/cpu/m68k/` | Motorola 68000 (Musashi) — CPU платы |
| `src/cpu/z80/` | `src/cpu/z80/` | Z80 — звуковой CPU / вторичный |

Итого ~4.4 МБ, 105 файлов (CPS-1; после добавления NEOGEO/Cave/Toaplan
подкаталоги `drv/neogeo|drv/cave|drv/toaplan` — существенно больше).

### Статус: порт подключён к прошивке (r0.318)

**В `Makefile`/`OBJ` подключено** — CPS-1/2 и NEOGEO входят в основную сборку
(бинарь r0.318 — 11 853 772 Б; 1491 драйвер: 427 CPS-1 + 377 CPS-2 + 687 NEOGEO).
Host-слой `h3_bare/cores/cps1_host.cpp`:
выбор драйвера по короткому имени игры, чтение ROM-сета из папки
`/roms/cps1/<игра>/` или zip, цикл `BurnDrvFrame`, кадр RGB565 384×224 → HDMI FB,
ввод P1 (ремап `REMAP_PLAT_CPS1`) + Sega-пад + P2 хардкод, ESC-выход, 60 Гц.
Символьные коллизии с другими ядрами (m68k против GPGX, YM2612 против gpgx sound)
сняты `cps1_rename.sh` (`m68k*`→`c1m68k*`, `YM2612*`→`c1YM2612*`) — правило
проверки (undefined нового ядра ∩ определения не-ядер = 0) выполнено.
`m68kops.c/h` генерируются на сборке нативным `m68kmake` в `build/` (в git не лежат).

#### CPS-2 (r0.272+) и стабильность (r0.275–r0.281)

- **CPS-2 подключён** (r0.272): `d_cps2.cpp` в сборке, 377 драйверов CPS-2;
  `driverlist.h` объединён — 804 драйвера (427 CPS-1 + 377 CPS-2),
  `nBurnDrvCount = CPS_DRV_COUNT`. Host параметризован корнем ROM:
  `emu_run_cps1` → `/roms/cps1`, `emu_run_cps2` → `/roms/cps2`.
  Требование драйверов CPS-2: файл `*.key` (20 Б, `CPS2_ENCRYPTION_KEY`) в сете.
- **Вшитая проверка полноты ROM-сета** (r0.275): перед запуском сверяются имя
  и размер каждого активного слота (BRF_OPT/PLD исключены) по папке и zip
  игры/родителя; при missing/bad — список в UART и `ROM set incomplete`, игра
  не стартует. При `init failed` печатается список требуемых ROM.
- **BurnMalloc bump-пул 96 МБ в BSS** (r0.277; был 24) — крупные CPS-2
  (ddsom: gfx ~28 МБ) помещаются; сбрасывается каждым `BurnDrvInit`.
- **zip-буферы** (r0.318): основной 0x50000000 (92 МБ), родителя/BIOS
  0x5C000000 (48 МБ) — крупные сеты (NEOGEO ~84 МБ, CPS-2 ddsom ~33 МБ)
  запускаются из архива.
- **Ввод**: Sega-пад через `usb_pad_update()/usb_pad_get()` (кэш 12 мс +
  антидребезг 3 скана, r0.279); клавиатура — `usb_kbd_get_raw` в host-слоях,
  удержание не рвётся (кэш не сбрасывается при тишине отчётов, r0.284).
  Coin — S, Start — Enter/1.

#### Промежуточный итог (2026-09-28): ядра CPU компилируются

Проверено отдельно от основной сборки (x86-прогон в /tmp/gigatool/cps1_build):
- **m68k (Musashi)**: `m68kcpu.c` + `m68kdasm.c` + сгенерированные `m68kops.c/h` — компилируются.
  Генерация таблицы: `m68kmake.c` (нативный) → `m68kmake <out>/ <m68k_in.c>` (1966 обработчиков).
  `m68kops.c/h` в git НЕ кладутся (генерируются на сборке).
- **z80**: `z80.cpp` компилируется (только warnings write-strings).
- Ключевые флаги сборки: `-DLSB_FIRST=1 -D__fastcall=` (иначе z80.h падает на `__fastcall`),
  includes: `burn/`, `burn/devices`, `cpu/…`, корень вендора (`src/tchar.h`).
- Адаптации вендора: `src/tchar.h` (шим FBNeo-TCHAR), `burn/devices/joyprocess.*`
  (тянет `burnint.h`).

#### Прогресс: весь драйвер CPS-1 + framework компилируются (x86-прогон)

До-вендорено: `cpu/m68000_intf.*`, `cpu/z80_intf.*`, `cpu/m68000_debug.h`,
`burn/snd/fm.{c,h}` (+ `ymdeltat.h`, `biquad.h`), `burn/drv/capcom/ctv.h`
(генерируется нативным `ctv_make.cpp` — сгенерированный файл коммитим для
простоты, как и `m68kops` при сборке можно перегенерировать). Дособрано:
`cheat.cpp`, `hiscore.cpp`, `z80ctc/z80daisy/z80pio`.

Компилируются (43+ объектов): m68k (Musashi+m68kops), z80, burn framework,
звук/устройства, весь `drv/capcom` (включая `d_cps1`), `cps_config`.
Адаптации: `burn/driverlist.h` (только наши игры + пустая `sourcefile_table`).

**Осталось (что должен дать host-слой — список undefined из линковки x86):**
1. **Звуковое ядро**: `AY8910*`, `YM2203*`, `YM_DELTAT_ADPCM_*` (fm.c/ay8910.c
   не дают эти символы в текущей конфигурации; нужен либо под-вендор ymfm-ядра,
   либо включение FM-конфига). Звук на первом этапе — off → допустимы стабы.
2. **burn_debug/OS glue** (стабы): `Debug_*` ×13, `SekDbg*`/`ZetDbg*`, `szApp*Path`,
   `MovieInfo`, `Reinitialise`, `is_netgame_or_recording`, `TCHARToANSI`.
3. **Ввод/аналог** (стабы/реальные): `ProcessAnalog`, `AnalogDeadZone`,
   `nInputIntfMouseDivider`, `nSocd`.
4. **IPS-патчи** (стабы): `IpsApplyPatches`, `bDoIpsPatch`, `nIpsMemExpLen`.
5. **ZIP**: `ZipLoadOneFile` (реальный — zlib из Fuse, чтение `/roms/cps1/*.zip`).
6. Мелочи: `pDataRomDesc`, `pRDI`, `bDrvOkay`, `BurnYM2203/2608/2610/2612UpdateRequest`,
   `nDrvOkay` и т.п.

После стабов — ядро линкуется на x86; затем интеграция в H3 (objcopy-переименования,
`cps1_host.c`, Makefile).

#### Итог этапа (x86): **LINK OK**

Полный набор слинкован (тестовый exe на хосте). Рабочие флаги сборки:
`-D__fastcall= -DLSB_FIRST=1 -DEMU_M68K -DFBNEO_DEBUG`
(`EMU_M68K` — выбор m68k-бэкенда; `FBNEO_DEBUG` — определения `SekDbgFetch*Dispatcher`,
на которые ссылается `m68kdasm`), плюс `-fno-strict-aliasing`.

Важно: **`fm.c` компилировать как C** (gcc, не g++) — тогда он даёт реальные
`YM2203*`/`YM_DELTAT_*`; как C++ получаются C++-имена и всё рассыпается. `ay8910.c`
в этой конфигурации не отдаёт `AY8910*` (guard) — пока стабы.

Glue-стабы `src/cps1_stubs.cpp` входят в основную сборку как `c1x_stubs.o`
(Debug_* флаги, OS-пути `szApp*`, `pRDI/pDataRomDesc`, `Reinitialise`, IPS,
`AnalogDeadZone`/`ProcessAnalog`, `TCHARToANSI`, `ZipLoadOneFile`,
`MovieInfo`, `AY8910*` (звук off), `BurnYM2608/2610/2612UpdateRequest`,
`DebugSnd_AY8910Initted`, `DebugTrackerExit`, `clock()`) и
`src/cps1_netg.cpp` (`c1x_netg.o`: `is_netgame_or_recording`).

Сделано (r0.260): host-слой `cps1_host.cpp` (папка/zip, кадр → HDMI FB, ввод, ESC),
objcopy-переименования `cps1_rename.sh` (m68k/YM2612), подключение в Makefile,
меню `cps1` (READY). Осталось: стенд (на железе), по необходимости звук.

### Что ещё нужно (актуально)

1. ~~Host-слой~~ — **сделан** (`cps1_host.cpp`).
2. ~~Чтение ROM~~ — **сделано**: папка или zip (`ZipExtract` + zlib из Fuse).
3. ~~Совместимость/стабы~~ — **сделано** (`cps1_stubs.cpp`, `cps1_netg.cpp`).
4. ~~objcopy-переименования~~ — **сделано** (`cps1_rename.sh`: `m68k*`→`c1m68k*`, `YM2612*`→`c1YM2612*`).
5. ~~Память~~ — **сделано**: буферы из newlib bake-кучи (`_hend`), сброс `emu_prepare()`.
6. ~~Видео~~ — **сделано**: `pBurnDraw` → прямой ресайз в HDMI FB (как bk_host).
7. ~~Меню~~ — **сделано**: `systems.h` READY, браузер папок и zip.
8. **Звук** (PSG/YM2151/QSound → I2S) — на будущее.
9. **Стенд** — первая проверка на железе с реальными ROM.

### ROM-формат для SD

```
/roms/cps1/<игра>/   ← папка с сырыми дампами чипов (имена из MAME-сета, не менять)
/roms/cps1/<игра>.zip ← альтернатива (распакуется zlib)
```
Приоритет — папке. Игры-мишени CPS: `wof`, `kod`, `unsquad`, `varth`, `willow`,
`3wonders`. Плюс CPS-2 и NEOGEO (MVS/AES), см. `driverlist.h`.

### Namco (r1610)

Добавлено семейство Namco — отдельный корень ROM `/roms/namco` (система
`namco` в меню). Скопировано из того же коммита `d025cfc`:

| Путь здесь | Содержимое |
|---|---|
| `src/burn/drv/namco/` | `d_galaxian` + `gal_gfx`/`gal_run`/`gal_sound`/`gal_stars`/`cclimber_audio`, `d_pacman`, `d_rallyx`, `d_galaga`, `d_gaplus`, `d_mappy`, `d_pacland`, `d_namcos1`, `d_namcos86`, `d_skykid`, `d_namcos2` |
| `src/cpu/m6809/`, `src/cpu/m6809_intf.*` | Motorola 6809 (Mappy, Orange Pi-совместимые платы, System 1/86/2) |
| `src/cpu/m6800/`, `src/cpu/m6800_intf.*` | M6800/HD63701 (вспомогательный CPU Namco) |
| `src/cpu/s2650/`, `src/cpu/s2650_intf.*` | Signetics 2650 (старые galaxian-платы) |
| `src/burn/snd/namco_snd.*` | WSG (8-канальный волновой синтез Namco) |
| `src/burn/snd/sn76496.*`, `flt_rc.*`, `digitalk.*`, `c140.*`, `timeplt_snd.*` | PSG/DAC/фильтры, C140 (System 2), Rally X-звук |
| `src/burn/devices/namcoio.*`, `earom.*`, `c169.*`, `namco_c45.*` | ввод-контроллеры, EAROM, ROZ-контроллеры System 2 |

`ay8910.c` теперь реальный в сборке (`CPS1_SNDC`), заглушки AY8910 в
`src/cps1_stubs.cpp` удалены — иначе Pac-Man/Galaga читали бы вход через
пустой PSG-порт. Единственный владелец `Debug*`-флагов — `burn/debug_track.cpp`.

ROM для Namco: `/roms/namco/<игра>.zip` (или папка), имя = short name
(`pacman`, `galaga`, `mappy`, `rthunder`, `dsaber`, …), см. `driverlist.h`.

### Taito (r1623)

Семейство Taito — отдельный корень ROM `/roms/taito` (система `taito` в меню).
Копия из того же коммита `d025cfc`:

| Путь здесь | Содержимое |
|---|---|
| `src/burn/drv/taito/` | `d_taitomisc` (Rastan, Rainbow Islands, Volfied), `d_bublbobl` (Bubble Bobble), `d_arkanoid` (Arkanoid) |
| там же | общие обвязки: `taito.cpp/.h`, `taito_ic.*`, `cchip.*` (C-Chip), `tc0100scn`, `tc0110pcr`, `tc0140syt`, `tc0150rod`, `tc0180vcu`, `tc0220ioc`, `tc0280grd`, `tc0360pri`, `tc0480scp`, `tc0510nio`, `tc0640fio`, `pc080sn`, `pc090oj` |
| `src/cpu/upd7810/`, `src/cpu/upd7810_intf.*` | NEC uPD7810 — MCU «C-Chip» (Rainbow Islands); интерфейс внутри `upd7810.cpp`, 7810ops/7810tbl включаются в него |
| `src/burn/snd/burn_ym3526.*` | YM3526 (OPL) — звук Bubble Bobble |

CPU M68K/Z80/M6805 для этих плат уже были в дереве. `taito_ic.cpp` — общий
контейнер IC: он ссылается на все `tc*`/`pc*`/`cchip`, поэтому набор файлов
копируется целиком (пригодится для F2/F3 и других плат Taito).

ROM: `/roms/taito/<игра>.zip`, имя = short name (`rastan`, `rbisland`,
`volfied`, `bublbobl`, `arkanoid`).

### Data East (r1626)

Семейство Data East — отдельный корень ROM `/roms/dataeast` (система `dataeast`
в меню). Взято из того же коммита `d025cfc`:

| Путь здесь | Содержимое |
|---|---|
| `src/burn/drv/dataeast/d_dec0.cpp` | DEC0: `robocop`, `baddudes`, `hbarrel` (видео/таймеры внутри драйвера) |
| `src/burn/drv/dataeast/d_karnov.cpp` | `karnov` (68K+6502, MCU 8751 через mcs51) |
| `src/cpu/m6502/` + `src/cpu/m6502_intf.*` | Motorola 6502 (DEC0, Karnov); t*.c/ops*.h включаются внутрь `m6502.cpp` |
| `src/cpu/h6280/` + `src/cpu/h6280_intf.*` | Hudson HuC6280 (DEC0); `tblh6280.c` внутри `h6280.cpp` |
| `src/cpu/i8051/mcs51.*` | MCS-51 (8751 в Karnov) — был в дереве, объект `c1cpu_mcs51.o` |

Звук — уже собранные `msm6295`, `burn_ym2203`, `burn_ym3812`, `burn_ym3526`.
Общий `deco16ic` (для darkseal/robocop2 и др.) НЕ копировался — эти игры в
следующей порции вместе с `deco146`/`timer`.

ROM: `/roms/dataeast/<игра>.zip`, имя = short name (`robocop`, `baddudes`,
`hbarrel`, `karnov`).

### Psikyo (r1627)

Семейство Psikyo PS3 — отдельный корень ROM `/roms/psikyo` (система `psikyo`
в меню). Взято из того же коммита `d025cfc`:

| Путь здесь | Содержимое |
|---|---|
| `src/burn/drv/psikyo/d_psikyo.cpp` | PS3: `s1945` (Strikers 1945 World), `tengai` (+ gunbird/gunbirdj и клоны, если положить сеты) |
| `src/burn/drv/psikyo/psikyo_sprite.cpp`, `psikyo_tile.cpp`, `psikyo_palette.cpp` | общий рендер PS3 |
| `src/burn/drv/psikyo/psikyo_tile_func.h`, `psikyo_tile_func_table.h` | **сгенерированы** скриптом `src/dep/scripts/psikyo_tile_func.pl` (в апстриме их нет) |
| `src/burn/snd/burn_ym2610.cpp` | YM2610 (OPNB через fm.c) — теперь настоящий, не стаб |
| `src/burn/snd/burn_ymf278b.cpp` + `ymf278b.c/.h` | YMF278B (часть игр PS3/PS4) |

CPU: M68K и Z80 уже в дереве. Звук NEOGEO с r1627 идёт через тот же реальный
YM2610 (стабы из `neostubs.cpp` удалены).

ROM: `/roms/psikyo/<игра>.zip`, имя = short name (`s1945`, `tengai`, `gunbird`,
`gunbirdj`, …).

### Midway T-unit (r1660, ядро заменено в r1666)

Взято по модулям из `d025cfc`: `src/cpu/tms34010/*` (TMS34010),
`src/cpu/adsp2100/*` (ADSP2100 для DCS-звука MK2), интерфейсы
`tms34010_intf.*`/`adsp2100_intf.*`, драйверы `src/burn/drv/midway/{midtunit,
d_tunit,dcs2k}`. Wolf Unit (MK3), X/Y-Unit и Kinst не вендорились.
`tms34010_optable.cpp` и `2100ops.c` (внутрь `adsp2100.cpp`) — отдельные
единицы трансляции; `dasm`/`new_dasm` TMS34010 порту не нужны и не собираются.

r1666: старое ядро `src/cpu/tms34` + `tms34_intf.*` + `tms34_fast.h` удалены;
драйвер держит новое ядро через `tms34010_compat.*`.

### Irem M72 (r1670)

Взято из `d025cfc`: `src/burn/drv/irem/{d_m72.cpp, irem_cpu.cpp, irem_cpu.h}`.
M72 — 49 записей BurnDriver, в прошивку включены 14 родительских сетов.
Звук — Z80 + YM2151 + DAC (без отдельного модуля); защитный i8751 — на уже
вендоренном `mcs51` (i8051).

#### Правки эталона

| Файл | Правка | Зачем |
|---|---|---|
| `src/cpu/i8051/mcs51.cpp`, `mcs51.h` | r1799: файлы возвращены к эталону `d025cfc` целиком (раньше стоял урезанный порт с ручной `mcs51Idle`) | эталон содержит `mcs51Idle` (нужна `d_m72.cpp`) и multi-CPU API `mcs51Init/mcs51Open/mcs51Close` (нужна `d_sys1.cpp`); одиночные `mcs51_init/reset/Run/...` сохранены |
| `src/burn/drv/irem/d_m72.cpp` | профиль `DrvFrame` (r1672): `g_m72_us_cpu/snd/draw` + `h3_hs_timer.h` | замер фаз кадра: без него непонятно, что съедает темп (46 вместо 55 fps) |

r1799 (Sega System 1): `src/cpu/i8051/mcs51.*` — теперь побайтно эталон
`d025cfc`; порт-патч `mcs51Idle` снят за ненадобностью, добавленный эталонный
multi-CPU API закрывает `d_sys1.cpp` (Congo Bongo, Choplift — i8751).

### Sega System 1 / Zaxxon (r1799)

Взято из `d025cfc`: `src/burn/drv/sega/{d_sys1.cpp, d_zaxxon.cpp}` — 91 и 12
записей `BurnDriver`. CPU Z80 (в дереве) + i8751 (`mcs51`, с r1799 — эталон);
звук SN76496/сэмплы; MC-8123, 8255PPI, dtimer — уже в `CPS1_DEV`. ROM-каталог
`/roms/segasys1`.

### Arcade-классика (r1800)

Взято из `d025cfc`: `src/burn/drv/pre90s/{d_dkong.cpp, d_invaders.cpp}` — 65 и
10 записей `BurnDriver`. Дополнительно вендорены `cpu/i8x41/mcs48.*` (i8035),
`devices/8257dma.*`, `snd/tms5110.*` + `tms5110_tables.h`, `snd/nes_apu.*` +
`nes_defs.h`. ROM-каталог `/roms/arcade`; `HARDWARE_MISC_PRE90S` +
`DRV_SYSTEM "Miscellaneous"` — этот же код у Namco, поэтому хост различает
системы по имени.

### Cyclone и cz80 удалены (r1767)

- `src/cpu/cyclone/`, `src/cpu/c68000_intf.cpp`, `src/cpu/m68k_core.h` —
  удалены. Причина: Cyclone не вызывает CMPI.L/RTE-колбэки, на которых
  держится FD1094 (ASTORM и др. System 18 — чёрный экран).
- `src/cpu/cz80/` и `src/burn/drv/sega/cz80_intf.*` — удалены. Z80 снова
  эталонный MAME.
- Решение владельца (2026-11-28): вендорное ядро — только эталон `d025cfc`;
  эксперименты и оптимизации не живут внутри него (см. `docs/PITFALLS.md` §34).

### Правки эталона, сделанные портом

Правило: любая переделка кода FBNeo фиксируется
здесь — иначе следующий перенос вернёт поведение эталона.

#### Звук: мягкий лимитер до клипа (r1655)

| Файл | Правка | Зачем |
|---|---|---|
| `src/burn/burn_sound.h` | `BURN_SND_SOFT` — мягкий лимитер (порог 0.7 FS, колено 22937) | штатный `BURN_SND_CLIP` срезает ±32767 с обрывом; Psikyo давал до 91747 после микса ×2.80 |
| `src/burn/snd/burn_ym2610.cpp` | `INT32 bYM2610SoftLimit` (0); в двух местах `BURN_SND_CLIP` → `bYM2610SoftLimit ? BURN_SND_SOFT : BURN_SND_CLIP` | включается только для Psikyo из `cps1_host.cpp` |
| `src/burn/snd/burn_ymf278b.cpp` | `INT32 bYMF278BSoftLimit` (0); так же вокруг микса ×2.80 | то же |

Уровни микса (`d_psikyo.cpp`: YM2610 1.00, YMF278B 2.80, PCM 1.20) не
менялись — они штатные, сверены с апстримом `d025cfc`.

#### Точный темп звукового кадра (r1656)

| Файл | Правка | Зачем |
|---|---|---|
| `src/burn/burn.cpp` | `nBurnSoundLen` пересчитывается в `BurnDrvFrame` из накопителя остатка (`s_snd_acc`, шаг `rate*100/fps`) | постоянная длина 810 при 59.29 Гц давала +25 пар/с: кольцо i2s медленно заполнялось, продюсер ждал |

`BurnSetRefreshRate` сбрасывает накопитель. Средний темп — ровно
`nBurnSoundRate`, длина кадра чередуется 809/810.

#### TMS34010: новое ядро и его интерфейс (r1666)

| Файл | Правка | Зачем |
|---|---|---|
| `src/cpu/tms34010_intf.cpp` | карта памяти: `static TMS34010MemoryMap` → указатель + `BurnMalloc` в `TMS34010Init()` | 8 МБ карты не влезают в `.bss` H3 (граница `0x44C00000`, CPS `ZIP_BUF_BIG`) |
| `src/cpu/tms34010_intf.cpp` | shift-колбэки — через `shift_read_tramp`/`shift_write_tramp` | `tms::dword` = `uint32_t`, в arm-none-eabi это `unsigned long`; `UINT32` FBNeo — `unsigned int`, типы указателей на функции несовместимы |
| `src/cpu/tms34010_intf.cpp` | `TMS34010ScanConfig()` + `TMS34010Exit` в `cpu_core_config` | в структуре порта после `reset` идут `scan` и `exit`; у эталона сразу `nMemorySize` |
| `src/cpu/tms34010/tms34010.cpp` | `display_info` += `enabled`; заполняются `enabled/vsblnk/veblnk` | `midtunit.cpp` читает эти поля в `ScanlineRender` |
| `src/cpu/tms34010/tms34010.cpp` + `tms34010_intf.cpp` | `heblnk/hsblnk` умножаются на `g_tms_pixperclock` (r1668) | в IOREG они в пиксель-клоках; у T-unit `pixperclock = 2`, драйвер ждёт пиксели |
| `src/cpu/tms34010_fast.h` (новый, r1669) | структура карты в заголовке + inline `tms_read_word/byte`, `tms_write_word/byte`; `tms34010_memacc.h` переведён на них | эталон зовёт `TMS34010ReadWord/WriteWord` на каждый доступ — вызов функции в горячем пути интерпретатора |
| `src/cpu/tms34010_compat.{h,cpp}` (новые) | мост к старому API драйвера: `Init(nCpu)`, `Exit`, `SetCpuCyclesPerFrame` — пустышки; `SetToShift/FromShift` — `UINT16*` → `void*` | драйвер писался под `tms34_intf`; тайминги новое ядро берёт из IOREG |
| `cores/cps1_host.cpp` | слоты ввода 10→13, имена кнопок T-unit («High Punch» и т.д.), `g_mid` в `arc_dip_defaults()` | у MK/MK2 6 кнопок удара, «Button N» в драйвере нет; MK1 уходил в Test из-за нулевых DIP |
| `Makefile` | `c1t34n_tms34010.o`/`c1t34n_tms34010_optable.o` (`-O3`), правила старого `tms34` удалены | один владелец ядра, без ветки отката |

### Актуальность эталона (проверка 2026-11-25)

Сверено по репозиторию `finalburnneo/FBNeo`: наш коммит `d025cfc` (2026-09-28)
существует; master ушёл вперёд на 494 коммита (`b454793`, 2026-11-25).
Правки после `d025cfc` в путях, которые держит порт:

| Путь | Коммиты | Нужно порту |
|---|---|---|
| `drv/psikyo/d_psikyo.cpp` | `2eddde4` big-endian (PS1/PS4) | нет: ARM little-endian, PS3 |
| `drv/psikyo/d_psikyosh.cpp` | `01bdf40`, `2c6dac3` (PS4/SH2) | нет: PS4 не подключён |
| `snd/burn_ym2610`, `fm.c`, `msm6295`, `ymdeltat`, `burn_ym2151` | `eeddae3`, `e1c4caa` — save-state/rollback | нет: save-state/rollback не используются |
| `snd/samples` | `af5e474` mp3/flac | нет |
| `burn/burn.cpp` | строки, артворк, румбл, headless | нет |
| `drv/capcom/*` | `419854d` fix raster, `0f02e70` старт с vblank, наборы CPS2 | **единственное по делу**: растеризация CPS1 и −1 кадр задержки ввода; брать по жалобе |
| `cpu/z80` | `699f4f0` и др. — рефакторинг API | нет |

Побайтовая сверка наших копий с `d025cfc` (2026-11-25): `d_psikyo.cpp`,
`fm.c`, `ymf278b.c`, `cps_run.cpp` — совпадают; `burn_ym2610.cpp` (+5/−4),
`burn_ymf278b.cpp` (+9/−2), `burn.cpp` (+14) — только описанные выше правки
порта. Вывод: «рычание» и клип не связаны с версией эталона — уровни микса
штатные, правок обычного (не save-state) звукового пути после `d025cfc` нет.

#### Сравнение с релизом FBNeo (проверка владельца, 2026-11-25)

Один и тот же ROM (наш SD-сет) запускался в последнем релизе FBNeo на ПК и в
порту. Итог владельца: в порту работает лучше — звук есть, картинка без
«расплывания». Драйвер при этом побайтово эталонный, разница — в хост-слое:

- звук: свой I2S-путь, мягкий лимитер ДО клипа ядра, точный темп кадра (A-05)
  вместо обрезания на ±32767;
- видео: DE2 GSU 32bpp с целочисленной геометрией и бордюрами вместо
  билинейного фильтра фронтенда FBNeo;
- тайминг: период кадра по драйверу (`nBurnFPS`), а не фиксированные 60 Гц.

**Правило: обновляя эталон, нельзя «возвращать как в FBNeo» хост-слой.**
Драйверы (`drv/*`, `snd/*`, `cpu/*`) обновлять можно; `cps1_host.cpp`,
`i2s.c`, DE2-скейл и период кадра — только отдельным решением с прогоном
на стенде: в эталоне этого слоя нет, замена не эквивалентна и отнимает
рабочий звук и картинку.

