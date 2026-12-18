# План разработки (Roadmap)

Ретроконсоль pico-retro-new-gen (Orange Pi Lite, H3, bare-metal, без ОС).
Актуальный статус систем (источник истины) — `h3_bare/cores/systems.h`;
меню читает его напрямую. Таблица ниже — документирование.

## Статус систем

| Группа | Системы (READY) |
|--------|-----------------|
| Портативные | Game Boy / GBC (binjgb), Game Gear (GPGX), GBA (mGBA-core, r1133), Atari Lynx (Handy), Neo Geo Pocket / Color (RACE) |
| Консоли | Atari 2600 (Stella 2014), Atari 5200, Atari 7800 (ProSystem), Master System (GPGX), NES / Famicom (FCEUmm), ColecoVision (Gearcoleco), PC Engine / TurboGrafx (Beetle PCE Fast), SNES (Snes9x 2005), Mega Drive / Genesis (GPGX), Sega 32X (PicoDrive, r1147), GCE Vectrex (vecx) |
| Аркады (FinalBurn Neo) | CPS-1, CPS-2, NEOGEO / MVS, Sega System 16, Toaplan 1 (68K), Cave (68K), Namco, Taito, Data East, Psikyo PS3, Midway T-unit, **Irem M72 (R-Type, r1670)**, **Irem M92/M107 (r1793)**, **Konami 68000 (r1787)**, **Sega System C2/24 (r1788)**, **Sega System 1/Zaxxon (r1799)**, **Arcade-классика (DK, Space Invaders, r1800)**, **Atari System 1/2 (r1834/r1839)**, **Atari Vector (Tempest, Star Wars, Battlezone, Asteroids, r1890)**, **Williams 6809 (r1840)**, **Capcom pre90s (r1851)**, **Technos (r1854)**, **Classics Vol. 2 (r1855; + Pang/Snow Bros r1893)**, **Sega System E (r1859)**, **Sega Super Scaler (r1862)**, **Taito F2/Z (r1864; +5 игр r1889)**, **Sega System 32 (r1866)**, **Valkyrie Namco System 2 (r1889)**, FB Neo (сводный) |
| Компьютеры | ZX Spectrum (Fuse), MSX / MSX2 (fMSX), Atari 8-bit (400/800/XL/XE, звук r975), Amstrad CPC (Caprice32), Commodore 64 (Frodo, r1284), БК-0010/0011М (libretro-bk), **Радио-86РК (порт RK8266, r1185)**, Atari Portfolio (Fake86), МС 1504 (Fake86), **Электроника УКНЦ (UKNCBTL, r1888)**, **Enterprise 64/128 (ep128emu, r1354: автозагрузка, мультифайловые игры)**, **Apple II+ (ядра POM2, r1388; образы .dsk/.do/.po/.nib/.woz, hot-swap по F12 r1396)** |

Планируются (PLANNED в systems.h): —

Легенда: ✅ READY · 🔲 PLANNED

## Очередь работ

1. _(Enterprise 64/128 реализован: ep128emu, BIOS вшиты, автозагрузка и игры из
   нескольких файлов — r1354.)_
   Радио-86РК (порт RK8266, r1185), Amstrad CPC (cap32, r970) и Commodore 64
   (frodo-libretro, r1284) — готовы.
2. **Vectrex** — реализован (host `vecx_host.c`, systems.h READY, звук на I2S
   r735); стендовое подтверждение картинки — у владельца.
3. **PC Engine** — HuCard готов; CD (заглушен), PSG-качество — по потребности.
4. **WiFi (RTL8189FTV)** — SDIO + firmware + TCP/IP + FTP реализованы (r795..r846);
   дальше — только стабильность (TLS/шифрование FTP не планируется).
5. **Звук**: вывод возвращён (r895..r902 — I2S0 + CPU2-долив, кольцо в SRAM A1
   r957); синтез в ядрах сохранён. Дальше — только гейн/ремендеры по стенду и CAPS.

Актуальные приоритеты r1893 — `docs/IMPROVEMENT_OUTLOOK.md`: Taito F2
(`growl`, `liquidk`, `thundfox`, `deadconx`, `ninjak`) и Valkyrie проверены на
стенде (r1889); Atari vector (`tempest`, `starwars`, `bzone`, `asteroid`,
`astdelux`) добавлен в r1890, стенд ОК (2026-12-18); Pang/Buster Bros (`bbros`) и
Snow Bros (`snowbros`) добавлены в r1893, стенд ОК (2026-12-18); дальше Watara
Supervision / WonderSwan / Virtual Boy.

## Отложено / перспективы

- **Читы** — отключены по решению владельца (r500); код-основа остаётся
  (`cheatdb.c`, `gp_cheats.c`). Включение — послойно, после стабилизации.
- **GBA** — mGBA-core (r1133, вместо удалённого gpSP r1167); звук 32768 Гц →
  ресемплер 48 кГц. Открытый вопрос — производительность на стенде (RnRR и др.),
  сравнивается с эталоном; при нехватке — dynarec ARMv7.
- **Sega 32X** — PicoDrive с DRC SH2 (r1144+), картриджный путь; CD/Mega-CD не
  развивается. На стенде проверяется темп/картинка/звук (r1173..r1178).
- **WiFi/ESP** через UART — альтернатива RTL8189FTV.
- **Тематические рамки (бордюры)** для систем — низкий приоритет.
- **БК-0010: оверлеи `.OVL`/`.GMS`** — эмуляция ленты отключена; нужна подгрузка
  образов ленты/диска.
- **Terak 8510/a (модель БК)** — консольный рендер (текст в порт 0177564/0177764),
  до доработки — чёрный экран.
- **Сейвы/EEPROM** — переживают ли перезагрузку: конфиг на SD (/retro.cfg уже есть
  для ремапа) — перспектива.

## Каркас (готово)

- Меню с группами (Portable/Consoles/Arcade/Computers/Other), прокрутка, статусы.
- Браузер ROM (FAT32), автозапуск по sys_id, удаление ROM с подтверждением.
- USB-клавиатура (boot), автоповтор; Sega-геймпад 6-button; кнопочный пад.
- HDMI 1024×600 @ 60 Гц; SPI TFT (справка/тач) на CPU1; UART 115200.
- Звук: вывод I2S0/CPU2 (48 кГц стерео, r895+); синтез в ядрах сохранён (см. раздел «Звук» выше).

## Аркады (FBNeo): принципы и очередь

Вендор — `h3_bare/cores/cps1/` (подмножество FBNeo). Подключено: CPS-1, CPS-2,
NEOGEO / MVS, Sega System 16, Toaplan 1 (68K), Cave (68K), **Namco** (r1610,
`/roms/namco`), **Taito** (r1623, `/roms/taito`: Rastan, Rainbow Islands,
Volfied, Bubble Bobble, Arkanoid), **Data East** (r1626, `/roms/dataeast`:
Robocop, Bad Dudes, Heavy Barrel, Karnov), **Psikyo PS3** (r1627,
`/roms/psikyo`: Strikers 1945, Tengai), сводный FB Neo (`/roms/fbneo`).
Каталог ROM — `docs/ROM_PLAN.md`.

Паттерн порта семейства:

1. Файлы — `cores/cps1/src/burn/drv/<family>/` (выборочно).
2. Секция объектов в Makefile (`c1*_`) + `cps1_rename.sh` (коллизии m68k*/YM*).
3. Регистрация в `driverlist.h` + `pDriver[]`.
4. Host-ветка в `cps1_host.cpp`: `g_*` по `HARDWARE_PREFIX`, кадр «как железо»
   (rot=0), ввод — name-based писатель ((`nam_write_input`, годится и для
   Namco, и для Taito), при необходимости — свой кэш/разбор `BurnDrvGetInputInfo`.
5. `systems.h`/меню/справка/About/Arcade-guide.
6. Стенд: экран, ввод, звук (звук выводится — I2S0/CPU2, r895+).

Очередь (принято 2026-11-29):

| # | Семейство | CPU | Игры | Сложность |
|---|-----------|-----|------|:---------:|
| ~~1~~ | ~~Taito 68K/Z80 классика~~ (сделано r1623) | 68K+Z80+uPD7810 | Bubble Bobble, Rainbow Islands, Arkanoid, Rastan, Volfied | средняя |
| ~~2~~ | ~~Data East 68K~~ (сделано r1626) | 68K+6502/h6280+mcs51 | Robocop, Bad Dudes, Heavy Barrel, Karnov | средняя |
| ~~3~~ | ~~Psikyo 68K (PS3)~~ (сделано r1627) | 68K+Z80 | Strikers 1945, Tengai (Gunbird — нужен сет) | средняя |
| 4 | Midway 68K (T-unit сделано r1660) | 68K+TMS34010 | MK 1-2 (готово); MK3 (Wolf) и NBA Jam — отдельными unit | высокая (T-unit) |
| 5 | Irem M72 (сделано r1670) | V30+Z80 | R-Type, R-Type II, Image Fight, X Multiply, Gallop | средняя |
| ~~6~~ | ~~Konami 68000~~ (сделано r1787, ждёт стенда) | 68K+Z80 (есть) | TMNT, X-Men, Simpsons, Vendetta, G.I. Joe, Sunset Riders | средняя |
| ~~7~~ | ~~Sega System C2 / System 24~~ (сделано r1788, ждёт стенда) | 68K 10 МГц+Z80 (есть) | Columns, Puyo Puyo; Gain Ground, Bonanza Bros, Hot Rod | низкая |
| ~~8~~ | ~~Irem M92 / M107~~ (сделано r1793, ждёт стенда) | V33+V30 (есть) | Hook, In the Hunt, R-Type Leo, Gunforce 1/2, Undercover Cops, Batman, Lethal Thunder, Dream Soccer '94 | средняя (iremga20, pic8259) |
| 9 | **Atari System 1** — **нет ROM** (отложено r1798) | 68010 (Musashi) | Marble Madness, Road Blasters, Indiana Jones, Road Runner | средняя (pokey, tms5220) |
| ~~10~~ | ~~Sega System 1 / Zaxxon~~ (сделано r1799, ждёт стенда) | Z80 + i8751 (mcs51) | Flicky, My Hero, Wboy, Choplift, Congo Bongo, Zaxxon, Super Zaxxon, Futspy, Ixion | низкая |

Пункты 6–8 и 10 закрыты (r1799); п.9 (Atari System 1) отложен — нет ROM.
Драйверы берутся из эталона
`d025cfc`: `drv/konami`, `drv/sega/d_segac2|d_sys24|d_sys1|d_zaxxon`,
`drv/irem/d_m92|d_m107`, устройства — `k052109`, `k053251`, `k053260`,
`iremga20`, `pic8259`.
ROM-каталоги — `/roms/konami`, `/roms/segac2`, `/roms/irem` (M72),
`/roms/m92` (M92/M107, r1793), `/roms/segasys1` (r1799), `/roms/arcade`
(DK/Space Invaders, r1800).

## Аркады: оптимизация (r1735–r1749)

- DCS-SMP Midway (DCS на CPU1) удалён в r1735 — DSP снова локально на core0.
- Профилировщик r1736: `PROF` + `tools/arc_profile.ps1` (`docs/ARCADE_PLAN.md`).
- Cyclone 68000 r1739: CPS-1 проверен на стенде — `dino`/`sf2`/`punisher`
  59.6 fps, `emu` 4.4–10.0 мс. Default пока Musashi; сборка — `ARC_CYCLONE=1`.
- **Следующая — Sega System 16B:** `goldnaxe` на r1740 даёт 45 fps,
  `emu` 19–22 мс. Сначала stage-таймеры кадра (CPU/видео/звук), затем
  draw/FD1094; после неё — Data East, Toaplan, Cave, CPS-2.

Риски: защитные MCU (частично покрыто M6805), видео Midway T-unit, объём
вендора (только выборка файлов семейства).

## Не поддерживается (технические ограничения)

Бюджет кадра — 16.6 мс на CPU0 (GPU нет), ZIP ≤64 МБ, DDR3 512 МБ,
образ ≈26 МБ. Перечисленное сознательно вне плана; «позже» не планируется.

| Система | Ограничение |
|---------|-------------|
| Capcom CPS3 | 2×SH2 + 68K, ROM 64+ МБ, нет SH2-ядра и бюджета |
| Sega Model 1/2 | V60/68K + 3D-полигоны, GPU нет |
| Namco System 11/12, Konami System 573 | MIPS R3000 + PSX-видео (3D) |
| Taito F3 | 68EC020 32 МГц + ES5505/ES5510 |
| CD-системы: PCE CD, Sega/Mega CD, Neo Geo CD, CD-i | нет CD-стриминга; буфер смены диска 2 МБ, образы сотни МБ |
| Sega Saturn | 2×SH2 + 68K + VDP1/2 |
| Atari Jaguar, 3DO | 32-бит RISC/ARM + своя графика, нет ядра и бюджета |
| Nintendo 64 | MIPS R4300i + RSP/RDP |
| Amiga AGA / Atari Falcon | 68030+ и своя графика |