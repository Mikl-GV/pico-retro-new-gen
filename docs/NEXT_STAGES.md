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
