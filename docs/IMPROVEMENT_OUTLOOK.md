# IMPROVEMENT_OUTLOOK — перспективы развития (2026-12-09)

Документ-перспектива, а не план работ: что ещё имеет смысл добавить в
pico-retro-new-gen, исходя из железа H3, уже собранных CPU-ядер, вендора
FBNeo и фактических ROM-наборов. Оценки трудоёмкости — экспертные; критерий
приёмки любой системы один: **стенд, 60 fps (или паспортный fps), ввод, звук**.
Версию прошивки документ не меняет.

## 1. Что уже есть (точка отсчёта)

- 60 систем в `h3_bare/cores/systems.h`, один bare-metal бинарник, HDMI-меню,
  TFT, SD/FAT32, USB-клавиатура и пады, I2S0/CPU2, WiFi/FTP.
- Аркады — подмножество FBNeo на общем хосте `cps1_host.cpp`; вендор закреплён
  на `d025cfc`, 68000 — Musashi, Z80 — MAME; оптимизированные слои Sega и
  Namco System 2 вынесены в `cores/cps1_opt/`.
- Домашние системы — libretro/вендорные ядра: gpgx, fceumm, snes9x2005,
  picodrive, mGBA, handy, RACE, gearcoleco, vecx, fuse, fMSX, cap32, frodo,
  uae4all, atari800, ep128emu, pico-286, Agat/Apple II.
- Свежий релиз-аудит r1868–r1875 закрыт: таймауты, мёртвый `i2s_flush`,
  ложные комментарии, поиск `/roms` в FAT, GPT, USB-дескрипторы, fallthrough.
- Открытые долги: System 32 не держит 60 fps (P8), Taito F3 приостановлена,
  читы выключены с r500.

## 2. Бюджет железа и правила отбора

- Кадр — 16,6 мс на CPU0; GPU в проекте не используется.
- DDR3 512 МБ; образ ~29,7 МБ; ZIP ≤ 64 МБ; крупные пулы уже расписаны в
  `docs/ARCHITECTURE.md`. Новое ядро должно укладываться в десятки МБ RAM.
- Ориентир производительности — Cortex-A7 1,2 ГГц, то есть примерно
  Raspberry Pi 2. Всё, что на Pi 2 идёт в 60 fps без GPU, реалистично и здесь;
  всё, что требует 3D-ускорения или CD-стриминга, — вне бюджета.
- BIOS: правило владельца — BIOS/ROM вшиты в прошивку, с SD не грузятся.
  Поэтому первыми берём ядра **без обязательного BIOS**; системы с
  обязательным copyrighted BIOS — только после отдельного решения.
- Лицензии: GPL/PD/Artistic — ок; non-commercial (например, AmiArcadia) —
  отдельный юридический вопрос, в основную сборку не тащить без решения.

## 3. Ближайшее: игры, которые уже собраны, но не в меню

Это не новые системы, а недоделки текущего вендора — самый дешёвый прирост.

| Что | Факт | Что сделать |
|---|---|---|
| Taito F2: `growl`, `liquidk`, `thundfox`, `deadconx`, `ninjak` | `d_taitof2` уже компилируется, ROM-сеты лежат в `roms/fbneo` | `extern`/`pDriver` в `driverlist.h`, перенос zip в `/roms/taito`, проверка DIP (4-игровые сеты пойдут на 2 игрока) |
| Namco System 2: `valkyrie` | `d_namcos2` (opt) компилируется, ROM есть; System 2 уже поддержана пунктом «Namco» | регистрация + прохождение кадра 288×224 |
| Pang / Buster Bros (`bbros`) | `d_mitchell` лежит в вендоре, но не в `Makefile`; Z80 + YM2413 + MSM6295; ROM есть | собрать объект, зарегистрировать, отнести к `classics2` (флаг `MISC_PRE90S`) |
| Snow Bros. 1 (`snowbros`) | ROM есть, драйвера `d_snowbros.cpp` в дереве нет | вендоринг одного файла из эталона, 68K/Z80/OKI уже есть |

Ожидаемый результат: 7–8 игр без нового CPU и без риска для работающих
систем. Это лучший первый шаг после релиза r1875.

## 4. Новые аркадные семейства

Вендор-эталон `emulator-refs/FBNeo-d025cfc` уже содержит нужные драйверы;
вопрос — в CPU, защите и видео. ROM-сеты проверены по `roms/fbneo`.

| Семейство | Примеры | Железо | ROM на SD | Цена | Комментарий |
|---|---|---|---|---|---|
| Atari vector | Tempest, Star Wars, Asteroids Deluxe, Battlezone | 6502 + DVG | `tempest`, `starwars`, `astdelux`, `bzone`, `asteroid` | средняя | Векторный рендер новый, но опыт `vecx` переносим; 5 культовых игр |
| Atari Games + Slapstic | Gauntlet, Xybots, Klax, Smash TV, Rampart, Blasteroids, Pit-Fighter | M68010 (Musashi умеет) + Slapstic + растр | `gauntlet2p`, `gaunt22p`, `xybots`, `klax`, `smashtv`, `rampart2p`, `blstroid`, `pitfight`, `shollow` | средняя-высокая | Gauntlet — сильная co-op фича; нужна эмуляция Slapstic и растрового видео |
| Bally Midway MCR | Spy Hunter, Tapper, Rampage | Z80 + собственный видеоконтроллер | `spyhunt`, `spyhunt2`, `tapper`, `rampage` | средняя | Отдельный видеослой; звук AY/OKI |
| Gottlieb / Stern | Q*bert; Berzerk | 6502 + VDP; Z80 | `qbert`; `berzerk` | низкая-средняя | По одному сету, хорошие «витринные» классики |
| Nichibutsu / Jaleco / Video System | Moon Cresta, Terra Cresta; Toki, 64th Street; Aero Fighters | Z80/68K | частично | средняя | ROM-наборы неполные, проверять CRC |
| Seibu SPI | Raiden II | V33 + custom | `raiden2` | высокая | Тяжёлое видео и защита; не в первую волну |

Порядок: Atari vector → Atari Games → MCR → остальное. Перед тяжёлыми
семействами закрыть P8 (System 32), иначе они упрутся в тот же бюджет кадра.

## 5. Новые консоли и портативные

Кандидаты проверены по документации libretro (ссылки в §10). Все ядра —
libretro-порты, то есть вписываются в текущую схему `*_host` + `libretro.c`.

| Система | Ядро | CPU | BIOS | Лицензия | Оценка |
|---|---|---|---|---|---|
| Emerson Arcadia 2001 / Interton VC 4000 | AmiArcadia | Signetics 2650 (в вендоре FBNeo уже есть `s2650`) | не требует | Non-commercial | средняя; сначала решить вопрос лицензии |
| Magnavox Odyssey² / Videopac+ | O2EM | Intel 8048 (в вендоре есть `i8039`) | `o2rom.bin` обязателен | Artistic | низкая по CPU, но BIOS вшивать только по решению владельца |
| Mattel Intellivision | FreeIntv | CP1610 | `exec.bin` + `grom.bin` обязательны | GPLv2+ | низкая по CPU; упирается в BIOS |
| Watara Supervision | Potator | 65C02 | не требует | Public Domain | низкая; лучший кандидат «без BIOS» |
| Bandai WonderSwan / Color | Beetle Cygne | NEC V30MZ | не требует | GPLv2 | низкая-средняя; 75,47 Гц, экран 224×144 |
| Nintendo Virtual Boy | Beetle VB | V810 | не требует | GPLv2 | средняя; 50,27 Гц, 384×224, замер обязателен |
| Nintendo Pokémon Mini | PokeMini | S1C88 | `bios.min` опционален | GPLv3 | очень низкая; экран 96×64, читы не поддерживаются |
| Sega Pico | уже есть gpgx (`SYSTEM_PICO`) | 68000 + Z80 | нет | GPLv2 | низкая по коду, но контент и перо — ниша |

Первые три без BIOS (Supervision, WonderSwan, Virtual Boy) дают максимум
новых систем за минимум юридических вопросов. Arcadia 2001 интересна тем, что
CPU `s2650` уже в дереве, но её non-commercial лицензия требует отдельного
решения.

## 6. Новые компьютеры

| Система | Ядро-источник | Железо | BIOS | Оценка |
|---|---|---|---|---|
| Macintosh Plus | Mini vMac (есть bare-metal порт под Raspberry Pi — см. §10) | 68000 8 МГц, 512×342, SCSI | ROM Mac обязателен | высокая; но прецедент bare-metal на ARM доказан |
| NEC PC-8801 | Quasi88 (libretro) | Z80 4 МГц, YM2203/2608 | ROM'ы нужны | средняя; много дискетных игр |
| Commodore VIC-20 / Plus4 / C128 | VICE (libretro) | 6502 + VIC/TED/VDC | ROM'ы нужны | средняя; C64 уже есть через Frodo, VICE даст остальные |
| Sinclair ZX81 | EightyOne (libretro) | Z80 3,25 МГц | ROM 4 КБ | низкая; логичное дополнение к ZX Spectrum |
| BBC Micro / Electron | BeebEm/MAME | 6502 2 МГц + 6845 | ROM'ы нужны | средняя |
| Amstrad PCW | Joyce/MAME | Z80 + 6845 | ROM'ы нужны | средняя; папка `/roms/pcw` уже создана |
| Sharp X68000 | px68k (libretro) | 68000 10 МГц + custom | IPLROM нужен | высокая; вероятно borderline по кадру |
| Электроника UKNC | UKNCBTL (LGPLv3), порт | K1801VM2 (PDP-11) | ROM монитора вшит | **начато r1876**; статус IN_PROGRESS до стенда |

Приоритет: ZX81 → PC-88 → VIC-20/Plus4 → Mac Plus. UKNC уже начат (r1876,
ядро UKNCBTL); Mac Plus — по-прежнему «проект на месяц».

## 7. Что не потянем (подтверждено бюджетом)

- 3DO, Atari Jaguar, Sega Saturn, Nintendo 64, PlayStation — 32-битные RISC
  и 3D-видео без GPU.
- Sega Model 1/2, Namco System 11/12, Konami System 573 — полигональный 3D.
- CPS3 — 2×SH2 + 68K и большой ROM.
- CD-системы (PCE CD, Mega-CD, Neo Geo CD, CD-i) — нет CD-стриминга,
  буфер смены диска 2 МБ, образы сотни МБ.
- Amiga AGA, Atari Falcon, Mac II-серия — 68030+ и свои видеочипы.

Эти пункты не «позже», а сознательно вне плана — как и записано в
`docs/ROADMAP.md`.

## 8. Активация читов

### 8.1 Что уже лежит в коде

- `h3_bare/cores/cheatdb.c` — менеджер и парсер libretro `.cht`:
  `/cheats/<system_folder>/<rom>.cht`, поля `cheats = N`,
  `cheat<N>_desc`, `cheat<N>_code`, `cheat<N>_enable`; до 128 читов,
  файл до 32 КБ; есть нечёткое сопоставление имён (регион/скобки).
- `cheats_reset()` вызывается в `emu.c:479` и в `rom_browser.c` — на входе
  в любой эмулятор список гарантированно пуст (наследие r500).
- `cheats_load()` больше никто не вызывает: загрузка отключена вместе с меню.
- Применение в хостах уже написано:
  - NES — `nes_host_fceumm.cpp:242` (Game Genie/PAR через FCEUmm);
  - GB — `gameboy_host.cpp:83` (GameShark);
  - SNES — `snes_host.cpp:249` (GG/PAR);
  - MD/SMS/GG — `system_gpgx_h3.c:570` + `gp_cheats.c` (GG/AR, ROM-патч и RAM);
  - raw `AAAA:VV[:CC]` — `ngp_host.cpp:258`, `lynx_host.cpp:180`,
    `system_atari_h3.cpp:217`, `system_a5200_h3.cpp:232`,
    `system_a7800_h3.cpp:238`.
- GBA: `mgba_gba_cheats*`, `mgba_gba_cheats_gameshark`,
  `mgba_gba_cheats_codebreaker`, `mgba_gba_cheats_parv3` уже собраны, но к
  меню не подключены.
- Аркады: `cores/cps1/src/burn/cheat.cpp` собран (в `CPS1_BURN`),
  `CheatInit()` вызывается в `burn.cpp:881`, `CheatApply()` — в `burn.cpp:1021`,
  но `bCheatsAllowed` нигде не выставляется, а `CheatLoad()`/парсера `.ini`
  в этом файле нет. То есть движок есть, загрузчика нет.
- Меню читов нет: в `menu.c` нет ни одной строки про читы, в `rom_browser.c`
  остались только `cheats_reset()`.

### 8.2 Форматы

- **libretro `.cht`** — то, что уже парсит `cheatdb.c`; подходит для NES, GB,
  SNES, MD/SMS/GG, GBA (после подключения).
- **RAW `addr:value[:cmp]`** — свой формат проекта для систем без нативного
  движка (Atari, Lynx, NGP); применяется в хосте каждый кадр.
- **FBNeo `.ini`** (см. §10) — нативные читы аркад: `cheat "name" { type n;
  0 "off"; 1 "on", cpu, addr, value; }`. Требует своего парсера и
  `bCheatsAllowed = true`; адреса — в пространстве конкретного CPU, поэтому
  «просто raw» для аркад не годится.

### 8.3 Поэтапный план

**P0. Решение владельца и рамки.** Читы остаются выключенными по умолчанию;
включение — только вручную в меню игры, на текущую сессию. Никаких
автозагрузок «по имени игры» и никаких записей на SD.

**P1. Вернуть загрузку и меню (1–2 версии).**
- В `rom_browser.c` перед `run_emulator()` вызывать
  `cheats_load(system_folder, rom_name)`; папка — по `systems.h`, имя — по
  выбранному файлу (у аркад — имя сета).
- В игровое меню (`menu.c`) добавить пункт «Cheats»: список, вкл/выкл,
  «применить». Список показывать только для систем из белого списка
  (NES, GB, SNES, MD/SMS/GG, A2600/5200/7800, Lynx, NGP).
- `cheats_reset()` на входе и выходе сохранить; при пустом списке хосты
  должны оставаться no-op (они уже так устроены).

**P2. Стендовая проверка (1 версия на группу).**
По 1–2 кода на систему, с логом `cheats: loaded N` и проверкой, что:
- игра не падает и не портит RAM;
- выключенный чит ничего не пишет;
- выход из игры не оставляет патчей (для GG/AR — перезагрузка ROM-буфера
  при повторном входе).

**P3. Дополнить покрытие.**
- GBA — подключить mGBA-читы к тому же меню (API уже собран).
- PCE — raw-адреса в RAM HuC6280 (по аналогии с NGP).
- Аркады — отдельный парсер FBNeo `.ini` + `bCheatsAllowed` + `CheatAdd`:
  это единственный корректный путь, потому что адреса привязаны к CPU.
  Читы из libretro `.cht` для FBNeo обычно тоже `addr:value`, но без
  индекса CPU; конвертировать их в raw рискованно.

**P4. Опционально.** Ручной ввод кода и поиск по памяти — не в первой волне:
это отдельный UI и риск зависаний.

### 8.4 Риски и меры

- Неверный адрес → запись в код/стек → зависание. Мера: белый список
  систем, проверка границ в хостах, отключение по умолчанию, лог только
  ошибок.
- GG/AR патчит ROM-буфер; проверить, что при повторном входе ROM читается
  заново (иначе патч «протечёт» в следующий запуск).
- Сравнение (`cmp`) и многобайтные коды — уже есть в `gp_cheats`/`cheatdb`,
  но требуют тестов на реальных играх.
- Читы и save states несовместимы по смыслу; состояний в проекте нет, так что
  конфликта пока нет.
- Производительность: несколько записей в кадр — доли микросекунды, на
  16,6 мс не влияет.
- Юридически читы — это данные сообщества, не ROM; ограничений нет, но
  распространять вместе с ROM нельзя.

**Критерий готовности:** читы выключены по умолчанию, включаются вручную,
работают на 6–8 системax из белого списка, не влияют на fps и не оставляют
следов между запусками.

## 9. Приоритеты

| Приоритет | Что | Почему |
|---|---|---|
| 1 | Taito F2 (5 игр) + Valkyrie | Драйверы собраны, ROM есть, стенд — одна сессия |
| 2 | Читы P1–P2 | Код и форматы уже есть; возвращает давно обещанную функцию |
| 3 | Pang + Snow Bros. 1 | Малый вендоринг, две культовые игры |
| 4 | Atari vector | Новая визуальная ниша, 5 хитов, опыт vecx |
| 5 | Supervision / WonderSwan / Virtual Boy | Ядра без BIOS, дешёвый вход в новые платформы |
| 6 | Atari Games / MCR | Кооператив и классика, но средняя-высокая цена |
| 7 | ZX81 / PC-88 / VIC-20 | Компьютерная линия, средняя цена |
| 8 | Mac Plus | Большой отдельный проект; UKNC уже в работе (r1876) |
| — | System 32 (P8) | Сначала закрыть текущий перф-долг, потом тяжёлые семьи |
| — | Taito F3 | Не трогать до завершения линии M62/M72 (решение r1830) |

## 10. Источники (проверено 2026-12-09)

- Libretro Docs, AmiArcadia (Arcadia 2001 / Interton VC 4000):
  https://docs.libretro.com/library/amiarcadia/
- Libretro Docs, O2EM (Odyssey² / Videopac+), обязательный `o2rom.bin`:
  https://docs.libretro.com/library/o2em/
- Libretro Docs, FreeIntv (Intellivision), обязательные `exec.bin`/`grom.bin`:
  https://docs.libretro.com/library/freeintv/
- Libretro Docs, Potator (Watara Supervision), Public Domain:
  https://docs.libretro.com/library/potator/
- Libretro Docs, Beetle Cygne (WonderSwan/Color):
  https://docs.libretro.com/library/beetle_cygne
- Libretro Docs, Beetle VB (Virtual Boy):
  https://docs.libretro.com/library/beetle_vb/
- Libretro Docs, PokeMini (Pokémon Mini):
  https://docs.libretro.com/library/pokemini/
- Libretro Docs, Quasi88 (PC-8801):
  https://barotto.github.io/libretro-docs/library/quasi88
- Mednafen, WonderSwan:
  https://mednafen.github.io/documentation/wswan.html
- Mednafen, Virtual Boy:
  https://mednafen.github.io/documentation/vb.html
- Bare-metal Mini vMac для Raspberry Pi (прецедент для Mac Plus на ARM):
  https://github.com/noshbar/Ultibo-Mini_vMac
- FBNeo, формат чит-файлов `.ini`:
  https://github.com/finalburnneo/FBNeo/wiki/Cheat-Format
- Libretro Docs, читы и rumble-коды:
  https://docs.libretro.com/guides/cheat-codes/
- RetroPie, производительность на Raspberry Pi 2 (ориентир по классу железа):
  https://retropie.org.uk/docs/Speed-Issues

Замечание: конкретные fps новых систем по этим источникам не подтверждаются —
это только оценки по классу CPU и разрешению. Решение о включении в меню —
после замера на стенде.
