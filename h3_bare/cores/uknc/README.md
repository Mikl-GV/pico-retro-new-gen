# UKNC (Электроника МС-0511) — вендоринг

Источник: `https://github.com/nzeemin/ukncbtl-wasm`, коммит
`e83e24270812cc96a33938cbf79f4a3eece43f5a`, папка `emubase/`.
Оригинал: `https://github.com/nzeemin/ukncbtl` (UKNCBTL, LGPLv3).

## Что взято

- `emubase/Board.cpp`, `Board.h` — материнская плата, таймеры, звук,
  клавиатурная матрица, тег-парсер кадра.
- `emubase/Memory.cpp`, `Memory.h` — контроллеры памяти CPU/PPU.
- `emubase/Processor.cpp`, `Processor.h` — К1801ВМ2.
- `emubase/Floppy.cpp` — контроллер НГМД (MZ, 800 КБ).
- `emubase/Defines.h`, `Emubase.h` — общие определения/интерфейс.
- `stdafx.h`, `uknc_rom.h` — freestanding-заглушки и вшитый ROM монитора
  (32256 Б; в `LoadROM` дополняется нулями до 32768).
- `uknc_sysdisk.h` — вшитый минимальный системный образ RT-11 (76 800 Б =
  15 дорожек: SWAP/RT11SJ/MZ/SL/TT/DIR + STARTS.COM с `AS MZ1 DK`), для
  несистемных `.dsk`; `kSysDisk` в `.rodata`.

## Отличия от эталона (H3)

- `Floppy.cpp`/`Emubase.h`: вместо `FILE*` — `uint8_t* image` + `imageSize`;
  `AttachImageBuffer()` монтирует образ из RAM (браузер читает `.dsk` в
  `ROM_BUF`). Запись идёт в тот же буфер, размер не растёт.
- `uknc_hard_stub.cpp` — IDE-винчестер не эмулируется: `CHardDrive` заглушен,
  чтобы `CMotherboard` линковался без файлового API.
- `Disasm.cpp`, Win32/Qt/WASM-хост не входят в сборку.
- `stdafx.h`: `<stdint.h>/<stdlib.h>` и явные `extern "C"` объявления
  `malloc/calloc/free` (в `-ffreestanding` libstdc++ их не даёт).

## Лицензия

LGPLv3, см. `LICENSE`. Исходные заголовки файлов сохранены.
