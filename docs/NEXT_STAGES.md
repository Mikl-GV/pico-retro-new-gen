# План развития: аркадные системы и техдолг (от r1850)

Документ-очередь работ после закрытия этапа 15 ARCADE_PLAN (Atari System 2,
стенд OK) и чистки предупреждений r1850. Живой: обновлять при закрытии этапа.

## 1. Идея проекта

Bare-metal ретроконсоль на Orange Pi Lite (Allwinner H3): без ОС, меню на HDMI,
ROM с SD (FAT32), звук I2S0 через CPU2, TFT — дополнение. Эмуляторы лежат в
`h3_bare/cores/`; аркадные системы — подмножество **FinalBurn Neo** (эталон
`d025cfc`), хост-слой — `h3_bare/cores/cps1_host.cpp`, реестр систем —
`h3_bare/cores/systems.h`, ROM-каталоги — `/roms/<dir>`.

## 2. Принципы (из AGENTS.md и PITFALLS.md)

- Вендор `cores/cps1/src/**` — только эталон; оптимизации отдельным слоем с
  флагом отката (`docs/PITFALLS.md` §34).
- Версия на каждое изменение + запись в `docs/HANDOVER.md`; реестры
  (`ARCHITECTURE.md`, `ARCADE_PLAN.md`, `ROM_PLAN.md`) синхронизировать.
- Малые дельты, контрольная сборка (`make clean && make -j20`), `linkcheck: OK`.
- ROM-каталог системы наполняем только теми сетами, что реально есть.
- Стенд: экран, ввод, звук. Без стенда этап не закрыт.

## 3. Наблюдения при осмотре (r1850)

1. `docs/MEMORY.md` **отсутствует**, хотя `AGENTS.md` ссылается на него как на
   карту памяти — фактическая карта живёт в `docs/ARCHITECTURE.md`. Нужно либо
   создать файл-указатель, либо поправить ссылку в AGENTS.
2. r1850 **не закоммичен**: `Makefile`, `cps1_opt/sys16_gfx_opt.cpp`,
   `src/main.c`, `docs/HANDOVER.md`, `docs/ARCADE_PLAN.md`.
3. Пустые ROM-каталоги: `atari8`, `gw`, `macplus`, `pcw`, `portfolio` — меню
   показывает пункты, игр нет.
4. В `roms/fbneo` лежат **333 сета, 210 из них без драйверов** — основной
   ресурс для расширения аркад.
5. `docs/ROADMAP.md` отстаёт от `ARCADE_PLAN.md`: нет Atari ST1/ST2, Williams,
   Irem M62/M107, Sega C2/24/System 1.
6. Sega System 32: файлы (`v60`, `multipcm`, `d_segas32`) уже копировались и
   откачены из-за `ReinitialiseVideo()` (смена 416↔320 px) — нужен отдельный
   механизм смены геометрии кадра.
7. Taito F3 остановлен на r1830 (этап 13) — возвращаться после линии M62/M72.

## 4. Этапы

Порядок — по отдаче на единицу работы: сначала системы на уже собранных CPU
(Z80/68000/M6809), потом дорогие.

| Этап | Система | Драйверы (эталон FBNeo) | ROM в `roms/fbneo` | Стоимость | Критерий |
|---|---|---|---|---|---|
| P1 | **Capcom pre90s** | `d_1942`, `d_1943`, `d_gng`, `d_commando`, `d_gunsmoke`, `d_bionicc`, `d_sidearms`, `d_sonson`, `d_blktiger` | 10+ (`1942`, `1943`, `1943kai`, `gng`, `commando`, `gunsmoke`, `bionicc`, `sidearms`, `sonson`, `blktiger`) | низкая | 60 fps, ввод, звук |
| P2 | **Konami 68000** | `d_contra`, `d_gradius3`, `d_xexex` | 9 (`contra`, `gradius3`, `nemesis`, `salamand`, `scontra`, `ajax`, `aliens`, `xexex`, `yiear`) | низкая-средняя | 60 fps, звук |
| P3 | **Technos (Double Dragon)** | `d_ddragon`, `d_chinagat`, `d_bogeyman`, `d_wwfsstar`, `d_ddragon3`, `d_wwfwfest` | 7 (`ddragonj`, `ddragon2`, `ddragon3`, `chinagat`, `bogeyman`, `wwfwfest`, `wwfsstar`) | низкая | 60 fps (r1854) |
| P4 | **Tecmo / NMK / Nintendo / Universal** | `d_tecmo`, `d_ninjakd2`, `d_punchout`, `d_popeye`, `d_mrdo` | 3+ (`rygar`, `solomon`, `ninjak`, `ninjakd2`, `punchout`, `popeye`, `mrdo`) | низкая | 60 fps |
| P5 | **Sega System E** | `d_segae` (10 драйверов) | 2 (`fantzn2`, `ccastles`) | низкая | 60 fps |
| P6 | **Sega Hang-On / OutRun** | `d_hangon`, `d_outrun` | 4 (`hangon`, `shangon`, `enduror`, `outrun`) | средняя (дорожный рендер) | 60 fps |
| P7 | **Taito F2** | `d_taitof2` | 3 (`chasehq`, `dondokod`, `aquajack`) | средняя | 60 fps |
| P8 | **Sega System 32** | `d_segas32` | 6 (`ga2`, `radm`, `spidman`, `sonic`, `dbz`, `dbz2`) | высокая (`ReinitialiseVideo` + V60) | 60 fps, смена 416/320 px |
| P9 | Дорогие | Psikyo SH2 (`d_psikyosh`), Raiden II (`d_raiden2`), Kaneko NV (`d_cyvern`), Sega Model 1 | — | очень высокая | отложено |
| P10 | Техдолг | `docs/MEMORY.md`, пустые ROM-каталоги, `ROADMAP.md`, стенд Williams/ST1, коммит r1850 | — | низкая | реестры синхронны |

## 5. Шаблон порта системы (чек-лист)

1. **Вендоринг**: драйвер + CPU/устройства/звук → `cores/cps1/src/burn/...`
   строго из эталона (`emulator-refs/FBNeo-d025cfc`).
2. **Makefile**: группа (`CPS1_XX := d_...`), объекты в `OBJ`/`CPS1_OBJ`,
   правило `c1xx_%.o` с `cps1_rename.sh`.
3. **driverlist.h**: `extern` + родительские сеты (клоны — отдельно).
4. **Меню**: `systems.h` (`SYS_DIR`), `emu.h`, `cps1_host.cpp` — флаги, ветка
   кадра, ввод (`nam_write_input` или свой writer), тег логов.
5. **rom_browser.c**: диспетчер `sys_id` + `is_arcade_sys`.
6. **ROM**: `/roms/<dir>` + запись в `docs/ROM_PLAN.md`.
7. **Сборка**: `make clean && make -j20`, `linkcheck: OK`, версия в образе.
8. **Стенд**: экран, ввод, звук; затем `HANDOVER.md` + `ARCHITECTURE.md`
   (вендоринг) + `ARCADE_PLAN.md` (этап).

## 6. Журнал

- 2026-12-04: план создан.
- 2026-12-04: **P1 закрыт по коду** (r1851) — `/roms/capcom`, 10 сетов,
  сборка 28 722 196 Б, предупреждений 0. Ждёт стенда: `1942`, `1943`,
  `1943kai`, `gng`, `commando`, `gunsmoke`, `bionicc`, `sidearms`, `sonson`,
  `blktiger`.
- 2026-12-04: **P1 закрыт на стенде** — 9 сето́в OK; `gng` требует полный
  сет (`mm_c_03/04/05`). Начинаем **P2 — Konami 68000**.
- 2026-12-04: **P2 собран** (r1852) — `d_contra` (6809/HD6309 + K007121/K007452),
  `d_gradius3`, `d_xexex` (68000); `/roms/konami` — 9 сетов, ROM сверены
  (contra 11/11, gradius3 25/25, xexex 15/15). Сборка 28 857 092 Б,
  `linkcheck: OK`, `r1852` в образе.
- 2026-12-04: **P2 закрыт на стенде** — Contra, Gradius III, Xexex: экран, ввод,
  звук OK. Следующий по плану — **P3 Technos**.
- 2026-12-04: **P3 собран** (r1854) — Double Dragon 1/2 (`ddragonj` — ревизия ROM),
  DD3, China Gate, Bogeyman, WWF Superstars/WrestleFest; `/roms/technos` — 7 сетов,
  CRC по дескрипторам сходятся полностью, правило `c1p9_` (drv/pst90s). Сборка
  28 966 244 Б, `linkcheck: OK`, `r1854` в образе.
- 2026-12-04: **P3 закрыт на стенде** — 7 сето́в: экран, ввод, звук ОК.
  Следующий по плану — **P4 Tecmo/NMK/Nintendo/Universal**.
- 2026-12-04: **P4 собран** (r1855) — Rygar, Solomon's Key, Ninja Kid II, Punch-Out!!,
  Popeye, Mr. Do!; `/roms/classics2` — 6 сетов, CRC по дескрипторам сходятся
  (mrdo: `u001_pal16r6cn.j2` — `BRF_OPT`), VLM5030 добавлен в `CPS1_SND`.
  Сборка 29 105 228 Б, `linkcheck: OK`, `r1855` в образе.
- 2026-12-04: **стенд r1855**: Popeye (512×448) и Punch-Out!! (256×448) не стартовали
  (`FAILED: frame too big`). **r1856**: `CPS_MAX_H` 384→448, буфер `g_frame` 0x70000,
  `cps_rgb32` 2×512×448, лимиты ветки `CL2`; `linkcheck: OK`.
- 2026-12-04: **r1857** — Punch-Out!!: поворот кадра на 270° (`rot270_copy`,
  `g_rot_buf`), оба пути рендера; 29 107 084 Б, `linkcheck: OK`.
- 2026-12-04: **P4 закрыт на стенде** — 6 сето́в, поворот Punch-Out!! верный.
  Следующий — **P5 Sega System E**.
- 2026-12-04: **P5 собран** (r1859/r1860) — `fantzn2` (Sega System E, `/roms/segae`),
  `ccastles` (Arcade Classic 1), `x2212`; фикс: Z больше не открывает тест
  (slot 13 `diag` = Service T).
- 2026-12-04: **P5 закрыт на стенде** — fantzn2, ccastles, Z/T работают.
  Следующий — **P6 Sega Hang-On / OutRun**.
- 2026-12-04: **P6 собран** (r1862) — `hangon`, `outrun`, `shangon` (Super Scaler),
  руль/газ/тормоз; `enduror` без 3 файлов — не включён; дубли `sega_stubs` почищены.
  29 226 908 Б, `linkcheck: OK`.
- 2026-12-04: **r1863** — Super Scaler: «Diagnostics» на T, Z только газ
  (slot 13 `diag` не жмётся кнопкой A).
- 2026-12-04: **P6 закрыт на стенде** — hangon, outrun, shangon; Z/T работают.
  Следующий — **P7 Taito F2**.
- 2026-12-04: **P7 собран** (r1864) — `dondokod` (F2), `chasehq`, `aquajack` (Z)
  в пункте «Taito»; слой `tc*`/`taito_ic` уже был от F3; ROM 22/22, 14/14, 9/9.
  29 473 220 Б, `linkcheck: OK`.
- 2026-12-04: **r1865** — Taito: C не жмёт «Tilt» (slot 15), только игра;
  сброс на Taito убран. 29 473 156 Б, `linkcheck: OK`.
- 2026-12-04: **P7 закрыт на стенде** — dondokod, chasehq, aquajack; C только игра.
  Следующий — **P8 Sega System 32** (сложный: `ReinitialiseVideo` + V60).
- 2026-12-05: **P8 собран** (r1866) — `ga2`, `radm`, `spidman`, `sonic`; V60 + multipcm;
  `ReinitialiseVideo` снят, смена 416↔320 перечитывается в call site; `dbz/dbz2` нет
  в ROM-наборе. 29 722 508 Б, `linkcheck: OK`.
- 2026-12-05: **r1867** — System 32: «Service Mode» (`diag`) на T, Z только игра.
  Ждёт стенда.
- 2026-12-05: **P8: производительность** — на стенде System 32 заметно тормозит;
  собрана диагностическая r1868 (`make ARC_PERF=1`, строка `FPS ... run/draw/snd`).
  Ждём замеры, чтобы выбрать путь (оптимизация V60/рендера или фреймскип).
- 2026-12-09: **UKNC (Электроника МС-0511)** — первый порт UKNCBTL (r1876):
  `cores/uknc/emubase` (LGPLv3), ROM монитора вшит, `.dsk` 800 КБ в RAM,
  кадр 640×288 → 320×240, USB-клавиатура (LAT), 50 Гц. `linkcheck: OK`,
  29 813 356 Б; звук пока молчит, ждёт стенда (IN_PROGRESS).
- 2026-12-17: **r1877** — УКНЦ, исправлен чёрный экран: `uknc_render()` писал
  за `s_line[640]` при `scale>1` и затирал `.bss`; добавлены логи первого
  кадра (`PC/PPU/fb_nz`). `linkcheck: OK`, 29 813 612 Б; ждёт стенда.
- 2026-12-17: **r1878** — УКНЦ: период 40 мс (25 Гц, как `SystemFrame`),
  лог `frame100 fb_nz=...`; на первом кадре палитра/теги видео ещё не
  инициализированы (x86: frame0 pixnz=0, frame200 pixnz=70400). `linkcheck: OK`,
  29 813 804 Б; ждёт стенда.
- 2026-12-17: **r1879** — УКНЦ: стенд r1878 — CPU стоит на `006C0` с кадра 0
  до 100 (`PPU F6C0→E1F8`, `fb_nz=0`). Ядро собрано с `-fno-strict-aliasing
  -fwrapv`; лог печатает `PSW/stop/halt/pstop`. `linkcheck: OK`, 29 814 060 Б;
  ждёт стенда.
- 2026-12-17: **r1880** — УКНЦ: найдена причина остановки CPU — ARM GCC делает
  `char` unsigned, а порт UKNCBTL (MSVC) рассчитывал на signed. На x86
  `-funsigned-char` воспроизводит `pixnz=0`, `-fsigned-char` даёт
  `pixnz=70400`. Добавлен `-fsigned-char`; чистая сборка `linkcheck: OK`,
  29 814 124 Б; ждёт стенда.
- 2026-12-17: **r1882** — УКНЦ: стенд r1880 — картинка есть, клавиатура мертва,
  столбцы/шрифты прорежены. Ввод переведён на HID→VK (`hid_to_vk`) с
  отдельными модификаторами из `usb_kbd_get_mods()`; рендер — полный кадр
  640×288 RGB565 в `s_fb640` (`.rgb_hi`, 0x53000000) и
  `emu_scale_rgb565_src_aspect(...,4,3)` → 800×600, без `x*2` и пропуска
  строк. `linkcheck: OK`, 29 814 252 Б; ждёт стенда.
- 2026-12-17: **r1883** — УКНЦ: стенд r1882 — картинка/клава ОК, но грузится
  «базовое ПО» вместо диска. Встроенное меню ПЗУ ждёт выбор пункта; добавлена
  авто-подача как в UKNCBTL `/boot`: '1' (диск) на кадрах 106/110, Enter на
  116/120 (только при смонтированном образе). `linkcheck: OK`, 29 814 956 Б;
  ждёт стенда.
- 2026-12-17: **r1884** — УКНЦ: несистемные образы (без RT-11) теперь
  загружаются через вшитый минимальный RT-11 (`uknc_sysdisk.h`, 76 800 Б):
  при заглушке «No boot» в нулевом блоке RT-11 ставится на MZ0, выбранный
  образ — на MZ1 (`B:`), STARTS печатает каталог B:, промпт `MZ0>`.
  Проверено в x86-харнессе с ASPcorpGAMES_UKNC.dsk. `linkcheck: OK`,
  29 891 948 Б; зазор .bss до ZIP_BUF_BIG ≈31 КБ. Ждёт стенда.
- 2026-12-18: **r1885** — УКНЦ: «СТОП 000004/000000 @» на несистемном
  образе → детекция усилена (каталог RT-11: RT11*/FMON*/ADOS*.SYS;
  `uknc_rt11_has_monitor`). Williams: «FACTORY SETTINGS RESTORED» — авто
  Advance через 5 с (8 кадров), R остаётся Advance. `linkcheck: OK`,
  29 892 908 Б; ждёт стенда.
- 2026-12-18: **r1886** — УКНЦ: «СТОП 000004/000000 @» после автовыбора «1»
  из-за нулевого `kSysDisk` в прошивке (битый PowerShell-генератор
  `uknc_sysdisk.h`); заголовок перегенерирован через BitConverter, сверка
  `.rodata` ELF ↔ `mini_trim.dsk` — 0 отличий. Williams OK. `linkcheck: OK`,
  29 892 908 Б; ждёт стенда.
- 2026-12-18: **r1887** — УКНЦ: «файл не найден» при запуске — в STARTS.COM
  вшитого RT-11 добавлен `AS MZ1 DK` (DK/приглашение = MZ1) и NOSWAP
  (`SE USR NOSWAP`, `SE EXIT NOSWAP`); запуск — `RUN ИМЯ.SAV` (например
  `RUN SHERIF.SAV`), `R` смотрит на SY и не подходит. Проверено в харнессе
  (SHERIF стартует). `linkcheck: OK`, 29 892 908 Б; ждёт стенда.
- 2026-12-18: **r1888** — УКНЦ переведён в READY: стенд r1887 подтвердил
  загрузку несистемных образов и запуск программ («Запуск ОК»).
  `systems.h`: `uknc` → READY; README обновлён. `linkcheck: OK`,
  29 892 908 Б; коммит и пуш.
- 2026-12-18: **P8 Sega System 32 закрыт на стенде** — проверено, ОК.
- 2026-12-18: **r1890** — IMPROVEMENT_OUTLOOK №4, Atari vector: Tempest,
  Star Wars, Battlezone, Asteroids, Asteroids Deluxe (`/roms/atarivec`,
  AVG/DVG + mathbox + vector). `linkcheck: OK`, 29 962 476 Б; стенд: ОК (2026-12-18).
- 2026-12-18: **r1891** — фикс геометрии Atari vector: `res_check()` в Star
  Wars/Battlezone/Asteroids больше не зовёт `vector_rescale(640,480)` (он менял
  `nScreenWidth/Height` и ломал кадр). `linkcheck: OK`, 29 962 476 Б; стенд: ОК (2026-12-18).
- 2026-12-18: **r1892** — Atari vector: ветка `g_vec` в `nam_write_input` пишет
  аналоговые оси Star Wars (`DrvAnalogPort0/1`, шаг 0x400) и Tempest spinner
  (`Analog[0]`); `linkcheck: OK`, 29 962 540 Б; стенд: ОК (2026-12-18).
- 2026-12-18: **r1893** — IMPROVEMENT_OUTLOOK №3: Pang/Buster Bros (`bbros`,
  `d_mitchell`) и Snow Bros (`snowbros`, `d_hyperpac` из эталона) в `/roms/classics2`;
  `g_arc2` расширен на `MISC_POST90S`; CRC ROM сходятся; `linkcheck: OK`,
  29 988 228 Б; **стенд: проверено, ОК** (2026-12-18).
- 2026-12-18: **r1889** — добор IMPROVEMENT_OUTLOOK №1: Taito F2 (`growl`,
  `liquidk`, `thundfox`, `deadconx`, `ninjak`) и Namco System 2 `valkyrie`
  зарегистрированы в `driverlist.h`, ROM разложены (`/roms/taito`,
  `/roms/namco`); `.nv` в хосте стал необязательным (иначе Valkyrie не
  стартовала). `linkcheck: OK`, 29 893 132 Б; **стенд: проверено, ОК** (2026-12-18).
