# pico-retro-new-gen

Bare-metal мультисистемный эмулятор для Orange Pi Lite (Allwinner H3, Cortex-A7,
512 МБ, без ОС). Один бинарник `h3_bare.bin` грузится U-Boot/FEL по адресу
0x40000000. HDMI 1024×600 (меню/игры, core0) + SPI TFT 480×320 (справка, тач —
дополнение, core1). ROM — с SD (FAT32), ввод — USB-клавиатура (OHCI) +
Sega-геймпад 6-button / кнопочный пад (PCF8574, I2C). Звук — вывод I2S0/CPU2
(48 кГц стерео, MAX98357A); синтез в ядрах сохранён.

Версия прошивки: **r1893** (`g_fw_version` и строка `build:` в `h3_bare/src/main.c`).

## Системы (статус из `h3_bare/cores/systems.h`)

| Группа | Системы (READY) |
|--------|-----------------|
| Портативные | Game Boy / GBC, Game Gear, GBA (mGBA), Atari Lynx, Neo Geo Pocket / Color |
| Консоли | Atari 2600, Atari 5200, Atari 7800, Master System, NES / Famicom (Dendy), ColecoVision, PC Engine / TurboGrafx (HuCard), SNES, Mega Drive / Genesis, Sega 32X, GCE Vectrex |
| Аркады (FinalBurn Neo) | CPS-1, CPS-2, NEOGEO / MVS, Sega System 16, Sega System 32, Toaplan 1 (68K), Cave (68K), Namco, Taito, Data East, Psikyo PS3, Midway T-unit, Irem M72, Konami 68000, Irem M92/M107, Sega System C2/24, Sega System 1/Zaxxon, Arcade (классика), Atari Vector (r1890), FB Neo (сводный) |
| Компьютеры | ZX Spectrum (Fuse), MSX / MSX2 (fMSX, BIOS вшиты), Atari 8-bit (400/800/XL/XE), Amstrad CPC (Caprice32), Commodore 64 (Frodo, BIOS вшиты), Commodore Amiga (UAE4All/Cyclone, Kickstart 1.3 вшит), Apple II+ (POM2, Applesoft ROM вшиты, .dsk/.do/.po/.nib/.woz, r1388), БК-0010/0011М (ROM вшиты), Радио-86РК (монитор вшит), Электроника УКНЦ (МС-0511, порт UKNCBTL: ROM монитора вшит, кадр 640×288, .dsk 800 КБ, несистемные образы через вшитый RT-11, r1888), Atari Portfolio (BIOS вшит, builtin), МС 1504 (BIOS PK300 вшит), Enterprise 64/128 (ep128emu, BIOS вшиты, автозагрузка START, r1356), PC/XT-286 (pico-286, BIOS/VBIOS вшиты, диск — образ флоппи/HDD потоком, MS-DOS 5 + Volkov Commander на стенде, r1459) |

Не поддерживается (технические ограничения): CPS3, Model 1/2, Namco System 11/12,
CD-системы, Saturn, Jaguar/3DO, N64 — причины и бюджет в `docs/ROADMAP.md`.
Sega System 32 проверена на стенде (2026-12-18); Taito F3 приостановлена,
60 fps на ней не гарантируется (см. `docs/NEXT_STAGES.md`, `docs/ARCADE_PLAN.md`).

## Сборка и запись

Зависимости (Linux): `gcc-arm-none-eabi`, `u-boot-tools` (mkimage), `mtools` (для `make sd`).

```bash
make -j$(nproc)          # -> h3_bare.bin в корне и build/
make sd                  # -> build/h3_bare.img (SD-образ)
./build.sh / build.ps1   # тонкие обёртки над make (Linux/Windows)
```

Правка любого `.h` → `make clean && make` (правило владельца; зависимости
отслеживаются `-MMD -MP`/`build/deps.mk` с r1155, но чистая сборка страхует от
рассинхрона макросов/ABI структур). Версия — `rNNN` в `h3_bare/src/main.c`,
инкремент на каждую компиляцию.

Аркадное ядро 68000: только **Musashi** (эталон FBNeo); Z80 — только **MAME**
(`-mthumb -Os`). Cyclone/cz80 удалены в r1767, вендорные файлы возвращены к
коммиту `d025cfc` (см. `docs/ARCHITECTURE.md`). Рендер Sega — отдельный NEON-слой
`cores/cps1_opt/sys16_gfx_opt.cpp`; звук аркад — адаптивный ресемплер под
реальное время кадра (`host_audio_push`).

Запись на флешку (прошивка U-Boot читает `h3_bare.bin` с FAT-раздела):

```bash
sudo mount /dev/sdX1 /mnt && sudo cp h3_bare.bin /mnt/ && sudo umount /mnt
```

ROM — в `/roms/<id>/` на SD: `.a26`, `.a52`, `.a78`, `.nes`, `.sms`, `.gg`,
`.gen`/`.md`, `.32x` (Sega 32X, папка `sega32x`), `.smc`/`.sfc`, `.gb`/`.gbc`, `.lnx`, `.ngp`/`.ngc`, `.gba`,
`.rom`/`.mx1`/`.mx2` (MSX), `.vec`, `.col`/`.bin` (Coleco), `.pce`,
`.z80`/`.sna`/`.tap`/`.tzx` (ZX), `.bin`/`.img` (БК-0010/МС 1504),
`.xex`/`.car`/`.atr` (Atari 8-bit), `.d64`/`.d71`/`.d81`/`.t64`/`.prg`/`.crt`/`.reu` (C64/C128),
`.rk`/`.rkr`/`.gam`/`.pki`/`.bin`/`.rom` (Радио-86РК: готовые программы с заголовком start/end или сырой образ ОЗУ; образ ПЗУ ≤2К заменяет монитор).
PC/XT-286 (`/roms/pxt/`): `.img`/`.ima`/`.dsk`/`.rom` — образ загрузочного флоппи/HDD (RAM-образ, INT13).
Аркады — папка с сырыми дампами чипов или `.zip` сета в
`/roms/<cps1|cps2|neogeo|toaplan|cave|segasys|fbneo>/` (список игр — `docs/ROM_PLAN.md`).

## Управление

Меню: ↑/↓ — выбор, Enter — открыть, ESC — назад. В эмуляторе: ESC (удержание ~1 с)
или Start+Select (геймпад) — выход. **F12** — смена дискеты на ходу (Apple II,
Агат, ZX, CPC, C64, Amiga, Atari 800, MSX, Enterprise). Полная карта кнопок —
`docs/HARDWARE.md`.

### Смена дискет по F12 (мультидисковые игры)

Горячая замена работает в дисковых компьютерах: **Apple II+** (2 привода),
**Агат-9** (1), **ZX Spectrum/Fuse** (1, на машинах с дисковым интерфейсом — +3,
Beta128, Disciple, PlusD, Opus), **Amstrad CPC** (2 привода A/B), **C64/Frodo**
(2 привода 8/9), **Amiga/UAE4All** (DF0), **Atari 800** (D1), **MSX** (1, .dsk),
**Enterprise** (1, .img). У БК, Радио-86РК и МС 1504 дисковой подсистемы нет —
F12 там не действует.

Как пользоваться:

1. Положи все диски игры в тот же каталог, откуда запускается игра
   (`/roms/<система>/…`), и запусти первый диск как обычно.
2. Когда игра просит «вставьте диск N» — нажми **F12** (нужна USB-клавиатура).
3. У машин с двумя приводами сначала выбери привод стрелками (Enter),
   затем выбери образ в списке. Enter — вставить, ESC — отмена.
4. Диск вставляется без сброса машины. Формат образов зависит от системы:
   Apple II — dsk/do/po/nib/woz, ZX — dsk/trd/scl/ipf/dck,
   CPC — dsk, C64 — d64/t64/x64/p00/zip, Amiga — adf/adz/dms/ipf,
   Atari 800 — atr/xfd/dcm/atx, MSX — dsk/fdi/trd/scl/img,
   Enterprise — img/dsk.

Ограничения: список показывается из каталога запущенной игры; буфер смены —
2 МБ, при двух приводах по 1 МБ на привод (крупные adz/zip должны влезать);
автосмены «по запросу игры» нет — только ручная вставка через F12.

## Ввод

- USB-клавиатура (HID boot) — меню и все эмуляторы.
- Sega-геймпад 6-button через PCF8574@0x20 (бит-бэнг I2C на PG9/PG8) — меню и игры.
- Кнопочный пад PCF8574@0x20/0x27 — B0..B7 (Up/Left/Right/Down/A/B/Start/Select).
- Ремап клавиатуры — Settings → Keyboard remap (`/retro.cfg` на SD).

## Читы

**Отключены** по решению владельца (r500): `cheats_reset()` в `emu_prepare()`
гарантирует пустой список; меню читов и загрузчик базы `.cht` не реализованы.
Код-основа (декодеры GG/AR, `cheatdb.c`, `gp_cheats.c`) остаётся для будущей
реализации. Включать частично нельзя.

## Документация

- `docs/ARCHITECTURE.md` — устройство: слои, карта памяти, вендоринг
- `docs/HARDWARE.md` — железо, пинаут, управление и маппинг кнопок
- `docs/PITFALLS.md` — что ломает систему (проверено на стенде)
- `docs/BUILD.md` — сборка (Linux/Windows) и флаги
- `docs/ARCADE_PLAN.md` — аркадные системы: анализ и план по системам
- `docs/ROM_PLAN.md` — поддержка ROM: покрытие, этапы, каталог сето́в
- `docs/IMPROVEMENT_OUTLOOK.md` — перспективные системы и активация читов
- `docs/AUDIO.md` — звук I2S0/CPU2: пособие, стратегия, план
- `docs/AVATTO_I8_PRO.md` — USB-донгл Avatto i8 Pro
- `docs/HANDHELD_QUAKE.md` — порт и формат Handheld Quake
- `docs/DISK_WRITE_PLAN.md` — PC/XT-286: запись и чтение дисков
- `docs/ROADMAP.md` — статус систем, очередь, аркады
- `docs/HANDOVER.md` — текущее состояние и последние дельты
- `docs/HANDOVER_ARCHIVE.md` — архив HANDOVER r500–r1268
