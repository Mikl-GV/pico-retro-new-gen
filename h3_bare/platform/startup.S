/* startup.S — минимальный entry для Allwinner H3 (Orange Pi Lite).
 * Загрузчик (sunxi-fel или u-boot) прыгает сюда в 0x40000000, ARM state.
 * Делаем: SVC mode, стек в конце DRAM, BSS=0, main().
 * MMU и D-cache остаются как U-Boot (включены). OHCI-структуры (ED/TD/HCCA,
 * буферы) вынесены в libh3_coherent_region и помечены uncached через MMU
 * (см. mmu_mark_uncached в usb_ohci.c) — поэтому DMA/HC не конфликтуют
 * с write-back кэшем, а остальная память работает на полной скорости.
 */
.syntax unified
.arch armv7-a
.arm

.section .vectors, "ax"
.global _vectors
_vectors:
    ldr pc, =_start           /* 0x00 Reset */
    ldr pc, =_undef           /* 0x04 Undefined */
    ldr pc, =_hang            /* 0x08 SWI */
    ldr pc, =_prefetch        /* 0x0C Prefetch Abort */
    ldr pc, =_dataabort       /* 0x10 Data Abort */
    nop
    ldr pc, =_irq_entry       /* 0x18 IRQ (r764: DMA-аудио) */
    ldr pc, =_hang            /* 0x1C FIQ */

/* ===== Вспомогательная функция: вывод буквы в UART0 THR =====
 * r0 = char. Портим r1, r2, r3.
 * r0.184: ждём готовности TX FIFO (USR.bit1), но НЕ дольше ~100K итераций:
 * если передатчик почему-то встал, не вешаем обработчик исключения —
 * строка D: должна дойти до конца (DFSR/LR/SCTLR).
 */
.section .text
.global uart_dbg
uart_dbg:
    ldr r1, =0x01C2807C      /* UART0_USR */
    movw r2, #0xFFFF         /* таймаут ~65K итераций */
0:  ldr r3, [r1]
    tst r3, #2               /* TX FIFO not full */
    bne 2f
    subs r2, r2, #1
    bne 0b
2:  ldr r1, =0x01C28000
    strb r0, [r1]
    bx lr

/* one-shot-гейт диагностики исключений (r0.185):
 * печатаем D:/P:/U-строку ТОЛЬКО для ПЕРВОГО входа в каждый обработчик.
 * Флаг — SRAM A1 0x18 (вне кэшей, переживает сбой DRAM). Если исключение
 * рекурсивное (повторные аборты на одном сломанном состоянии), повторные
 * входы молча висят — иначе UART заливается мегабайтами «нулей». */
.macro exc_once bail
    ldr r1, =0x18
    ldr r2, [r1]
    cmp r2, #0
    bne \bail
    mov r2, #1
    str r2, [r1]
    dsb
.endm

/* Обработчик Undefined: 'U' + hang */
 .global _undef
 _undef:
     /* r736-ДИАГ: счётчик Undefined в SRAM 0x884 + MPIDR(0x898)/LR_und(0x89C).
      * Адреса 0x880..0x8A8 — вне почты CPU0<->CPU1 (0x18..0x8C) и вне
      * трамплина (0x00..0x14); обнуляются в _start (счётчик = «с бут-а»).
      * r735 писал в 0x28 рядом с почтой — перенесено сюда же блоком. */
1:   ldr  r3, =0x880
     ldr  r2, [r3, #4]
     add  r2, r2, #1
     str  r2, [r3, #4]
     mrc  p15, 0, r2, c0, c0, 5    /* MPIDR — какое ядро упало */
     str  r2, [r3, #24]
     mov  r2, lr                   /* LR_und (фолтящая инструкция ≈ lr-4..8) */
     str  r2, [r3, #28]
     dsb
     exc_once 9f
     mov r0, #'U'
     bl uart_dbg
     /* r1171: адрес фолтящей инструкции — без него «U» бесполезен.
      * LR_und уже сохранён в SRAM 0x880+28 (выше); ARM-состояние: LR = адрес
      * недопустимой инструкции + 4, поэтому печатаем LR-4. По разнице с базой
      * tcache_default видно, в каких сгенерированных байтах сидит ошибка. */
     mov r0, #' '
     bl uart_dbg
     ldr r0, =0x880
     ldr r0, [r0, #28]
     sub r0, r0, #4
     bl hex32_uart
     mov r0, #'\n'
     bl uart_dbg
 9:  b 9b

/* Обработчик Prefetch Abort: 'P:' + IFAR + ':' + IFSR + hang */
.global _prefetch
_prefetch:
    exc_once 9f
    push {r0-r3, lr}
    mov r0, #'P'
    bl uart_dbg
    mov r0, #':'
    bl uart_dbg
    mrc p15, 0, r0, c6, c0, 2    /* IFAR */
    bl hex32_uart
    mov r0, #':'
    bl uart_dbg
    mrc p15, 0, r0, c5, c0, 1    /* IFSR */
    bl hex8_uart
    mov r0, #'\n'
    bl uart_dbg
    /* LR_abt: адрес вызывающего кода — откуда перешли на битый PC.
     * Как F5 в _dataabort: если IFAR=00000000 (переход на NULL), LR укажет
     * место вызова (реальный фолтящий сайт ≈ LR-8). */
    mov r0, #'L'
    bl uart_dbg
    mov r0, #'R'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    ldr r0, [sp, #16]
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* SPSR_abt: CPSR на момент аборта — видно режим и бит Thumb (0x20) */
    mov r0, #'S'
    bl uart_dbg
    mov r0, #'P'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrs r0, spsr
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* Адрес возврата из SVC-режима (кто вызвал битый указатель): временно
     * переключаемся в SVC и читаем banked LR_svc. r0-r7 общие для режимов. */
    cps #0x13
    mov r0, lr
    cps #0x17
    push {r0}
    mov r0, #'B'
    bl uart_dbg
    mov r0, #'L'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    pop {r0}
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    pop {r0-r3, lr}
9:  b 9b

/* Обработчик Data Abort (r0.189): каждое поле ОТДЕЛЬНОЙ строкой — в потоке
 * «нулей» строки F1..F6 находятся и не теряются:
 *   F1 <DFAR>   08 hex  адрес сбойного доступа
 *   F2 <DFSR>   02 hex  статус (01=выравнивание, 04/0E=таблица, 08/0B=доступ)
 *   F3 <IFAR>   08 hex
 *   F4 <IFSR>   02 hex
 *   F5 <LR>     08 hex  ← адрес возврата; фолтящая инструкция ≈ LR-8
 *   F6 <SCTLR>  08 hex
 * Затем hang (exc_once печатает только первый вход). */
.global _dataabort
 _dataabort:
     /* r736-ДИАГ: счётчик Data Abort в SRAM 0x880 + MPIDR(0x888)/DFAR(0x88C)/
      * LR_abt(0x890)/DFSR(0x894) — см. блок в _undef. Данные сохраняем ДО
      * exc_once (иначе повторные аборты на том же состоянии их затирают).
      * r735 писал в 0x24 (конфликт со статусом CPU1) — перенесено. */
1:   ldr  r3, =0x880
     ldr  r2, [r3]
     add  r2, r2, #1
     str  r2, [r3]
     mrc  p15, 0, r2, c0, c0, 5    /* MPIDR */
     str  r2, [r3, #8]
     mrc  p15, 0, r2, c6, c0, 0    /* DFAR */
     str  r2, [r3, #12]
     mov  r2, lr                   /* LR_abt */
     str  r2, [r3, #16]
     mrc  p15, 0, r2, c5, c0, 0    /* DFSR */
     str  r2, [r3, #20]
     dsb
     exc_once 9f
    push {r0-r3, lr}
    /* F1 = DFAR */
    mov r0, #'F'
    bl uart_dbg
    mov r0, #'1'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c6, c0, 0
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* F2 = DFSR */
    mov r0, #'F'
    bl uart_dbg
    mov r0, #'2'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c5, c0, 0
    bl hex8_uart
    mov r0, #'\n'
    bl uart_dbg
    /* F3 = IFAR */
    mov r0, #'F'
    bl uart_dbg
    mov r0, #'3'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c6, c0, 2
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* F4 = IFSR */
    mov r0, #'F'
    bl uart_dbg
    mov r0, #'4'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c5, c0, 1
    bl hex8_uart
    mov r0, #'\n'
    bl uart_dbg
    /* F5 = LR_abt */
    mov r0, #'F'
    bl uart_dbg
    mov r0, #'5'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    ldr r0, [sp, #16]
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* F6 = SCTLR */
    mov r0, #'F'
    bl uart_dbg
    mov r0, #'6'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c1, c0, 0
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* r1245-ДИАГ (LPAE!): M1 <idx0> <idx1> L0=<hi>:<lo> L1=<hi>:<lo>
     * TTBR0 -> L0 (4 КБ); L0[idx0] -> L1; L1[idx1] -> 2-МБ блок.
     *   idx0 = (DFAR>>30)&3, idx1 = (DFAR>>21)&0x1FF.
     * r1194 считал idx = DFAR>>20 (short-descriptor): в LPAE это выходит за
     * 4-КБ таблицу, поэтому в логе печатался мусор (0xFFFFFFFF), а не
     * настоящий дескриптор. Здесь разбираем оба уровня и печатаем их как
     * 64-битные: <hi>:<lo>. Регистры r5 (L0 base), r6 (DFAR), r7 (idx0)
     * hex-функции не трогают (они портят только r0,r1,r4). */
    push {r0-r7, lr}
    mrc p15, 0, r6, c6, c0, 0          /* r6 = DFAR */
    mrc p15, 0, r5, c2, c0, 0          /* TTBR0 */
    ldr r0, =0xFFFFC000
    and r5, r5, r0                     /* r5 = L0 base */
    mov r0, #'M'
    bl uart_dbg
    mov r0, #'1'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mov r0, r6, lsr #30
    and r0, r0, #3
    mov r7, r0                         /* r7 = idx0 */
    bl hex8_uart
    mov r0, #' '
    bl uart_dbg
    mov r0, r6, lsr #21
    movw r1, #0x1FF
    and r0, r0, r1
    bl hex16_uart                      /* idx1 */
    mov r0, #' '
    bl uart_dbg
    add r0, r5, r7, lsl #3             /* &L0[idx0] */
    ldr r0, [r0, #4]                   /* L0 descr hi */
    bl hex32_uart
    mov r0, #':'
    bl uart_dbg
    add r0, r5, r7, lsl #3
    ldr r0, [r0]                       /* L0 descr lo */
    bl hex32_uart
    mov r0, #' '
    bl uart_dbg
    add r0, r5, r7, lsl #3
    ldr r0, [r0]                       /* L0 lo */
    and r2, r0, #3
    cmp r2, #3                         /* bits[1:0]=0b11 -> table */
    bne 7f
    ldr r1, =0xFFFFF000
    and r3, r0, r1                     /* r3 = L1 base */
    mov r1, r6, lsr #21
    movw r2, #0x1FF
    and r1, r1, r2
    add r0, r3, r1, lsl #3
    ldr r0, [r0, #4]                   /* L1 descr hi */
    bl hex32_uart
    mov r0, #':'
    bl uart_dbg
    mov r1, r6, lsr #21
    movw r2, #0x1FF
    and r1, r1, r2
    add r0, r3, r1, lsl #3
    ldr r0, [r0]                       /* L1 descr lo */
    bl hex32_uart
    b 8f
7:  mov r0, #'-'                       /* L0 не table — L1 отсутствует */
    bl uart_dbg
    mov r0, #'-'
    bl uart_dbg
8:  mov r0, #' '
    bl uart_dbg
    /* M2 <ref>.text L1[0x400] + <DACR> — сравнить domain/AP рабочей секции */
    mov r0, #'M'
    bl uart_dbg
    mov r0, #'2'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    /* M2 <descr .text>: в LPAE путь VA 0x40000000 -> L0[1] -> L1[0];
     * печатаем дескриптор .text (эталон: рабочая запись WB) + DACR.
     * r4.1: r5 теперь L0 base (см. M1), поэтому L1 ищем через L0[1]. */
    mov r0, #'M'
    bl uart_dbg
    mov r0, #'2'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    add r0, r5, #8                     /* &L0[1] (VA 0x40000000) */
    ldr r0, [r0]                       /* L0[1].lo */
    ldr r1, =0xFFFFF000
    and r0, r0, r1                     /* L1 base */
    ldr r0, [r0]                       /* L1[0].lo = дескриптор .text */
    bl hex32_uart
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c3, c0, 0          /* DACR */
    bl hex32_uart
    mov r0, #' '
    bl uart_dbg
    /* M3 <TTBR0> — какая L0-таблица активна в момент abort */
    mov r0, #'M'
    bl uart_dbg
    mov r0, #'3'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c2, c0, 0          /* TTBR0 */
    bl hex32_uart
    mov r0, #' '
    bl uart_dbg
    /* M4 <TTBCR> — НЕ-ноль = младшие адреса (0x4C..) могут идти в TTBR1 */
    mov r0, #'M'
    bl uart_dbg
    mov r0, #'4'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c2, c0, 2          /* TTBCR */
    bl hex32_uart
    mov r0, #' '
    bl uart_dbg
    /* M5 <TTBR1> */
    mov r0, #'M'
    bl uart_dbg
    mov r0, #'5'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    mrc p15, 0, r0, c2, c0, 1          /* TTBR1 */
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    /* r1244-ДИАГ: SP_svc и LR_svc — какой стек и кто вызвал в момент Data
     * Abort (аналог BL-блока в _prefetch). Внутри _dataabort мы в ABT-режиме
     * (r13_abt), поэтому банк SVC читаем переключением CPSR.M. */
    mov r0, #'S'
    bl uart_dbg
    mov r0, #'P'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    cps #0x13
    mov r0, sp
    cps #0x17
    push {r0}
    mov r0, #'R'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    pop {r0}
    bl hex32_uart
    mov r0, #' '
    bl uart_dbg
    cps #0x13
    mov r0, lr
    cps #0x17
    push {r0}
    mov r0, #'L'
    bl uart_dbg
    mov r0, #'R'
    bl uart_dbg
    mov r0, #' '
    bl uart_dbg
    pop {r0}
    bl hex32_uart
    mov r0, #'\n'
    bl uart_dbg
    pop {r0-r7, lr}
9:  b 9b

/* Вывести число r0 (мл. 8 бит) как 2 hex-цифры (0-9A-F).
 * r0.249: значение держим в r4, не в r1 — uart_dbg затирает r1, из-за чего
 * младшая цифра (IFSR/DFSR) всегда печаталась как '0'. */
.global hex8_uart
hex8_uart:
    push {r1, r4, lr}
    mov r4, r0
    lsr r0, r4, #4
    and r0, r0, #0xF
    cmp r0, #10
    addlo r0, r0, #'0'
    addhs r0, r0, #('A' - 10)
    bl uart_dbg
    and r0, r4, #0xF
    cmp r0, #10
    addlo r0, r0, #'0'
    addhs r0, r0, #('A' - 10)
    bl uart_dbg
    pop {r1, r4, pc}

/* Вывести число r0 (мл. 16 бит) как 4 hex-цифры. */
.global hex16_uart
hex16_uart:
    push {r0, lr}
    lsr r0, r0, #8
    bl hex8_uart
    ldr r0, [sp]
    uxth r0, r0
    bl hex8_uart
    pop {r0, pc}

/* Вывести число r0 как 8 hex-цифр (32 бита).
 * r0.249: счётчик храним НА СТЕКЕ, не в r1 — uart_dbg затирает r1
 * (ldr r1,=UART_USR / UART_THR), поэтому прежний цикл (mov r1,#8 …
 * subs r1,#1; bne) НИКОГДА не заканчивался и заливал UART мегабайтами '0'
 * после первого же F1/P: — из-за этого не видели ни IFSR, ни LR. */
.global hex32_uart
hex32_uart:
    push {r1, r4, lr}
    mov r4, r0
    mov r1, #8
    str r1, [sp, #-4]!
1:  mov r0, r4, lsr #28
    and r0, r0, #0xF
    cmp r0, #10
    addlo r0, r0, #'0'
    addhs r0, r0, #('A' - 10)
    bl uart_dbg
    lsl r4, r4, #4
    ldr r1, [sp]
    subs r1, r1, #1
    str r1, [sp]
    bne 1b
    add sp, sp, #4
    pop {r1, r4, pc}

.section .text
.global _start
_start:
    /* SVC mode, IRQ/FIQ off */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD3
    msr cpsr, r0

    /* r713: сброс one-shot гейта исключений (SRAM A1 0x18, exc_once).
     * Раньше флаг НЕ обнулялся: U-Boot оставлял в нём мусор (наненулевое),
     * из-за чего ПЕРВЫЙ же Data Abort (напр. у CPU2 при чтении I2S_FIFO_STA)
     * считался «повторным» и уходил в ТИХИЙ hang без печати F1..F6 — адрес
     * падения терялся. SRAM вне кэшей, сразу после загрузчика в 0x40000000. */
    mov r1, #0x18
    mov r2, #0
    str r2, [r1]
    dsb
    /* r736-ДИАГ: обнуляем блок счётчиков исключений 0x880..0x8A8 (8 слов).
     * SRAM не zero-инициализируется — без этого значения «с прошлого бут-а»
     * (мусор) искажали бы диагностику. exc_once (0x18) тоже входит в очистку. */
    ldr r1, =0x880
    ldr r4, =0x8A8
    mov r2, #0
3:  str r2, [r1], #4
    cmp r1, r4
    blo 3b
    dsb

    /* VBAR = наша таблица векторов (0x40000000) */
    ldr r0, =_vectors
    mcr p15, 0, r0, c12, c0, 0
    dsb
    isb

    /* Включаем VFP/NEON (CP10/CP11) — иначе NEON-инструкции в C дают undefined */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)      /* CP10, CP11 full access */
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #0x40000000
    vmsr fpexc, r0                /* FPEXC.EN = 1 */
    isb

    /* Стеки исключений: каждый режим имеет СВОЙ банковский SP (r13_<mode>).
     * Устанавливаем SP в его режиме через CPSR.M; IRQ/FIQ остаются
     * запрещёнными (биты I/F = 1). Стеки растут вниз:
     *   SVC: 0x60000000 (основной, верх)
     *   IRQ: 0x5FF03000
     *   FIQ: 0x5FF02000
     *   ABT: 0x5FF01000
     *   UND: 0x5FF00000
     * Зона 0x5FF00000..0x5FF04000 свободна (EMU_FB 0x5F800000, FB
     * 0x5F900000, стек SVC сверху) — SVC-стек при глубоком кадре не
     * наедет на банки исключений (запас >16 МБ). */
    /* FIQ (CPSR.M=0x11, I|F=1 -> 0xD1) */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD1
    msr cpsr, r0
    ldr sp, =0x5FF02000
    /* IRQ (0x12 -> 0xD2) */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD2
    msr cpsr, r0
    ldr sp, =0x5FF03000
    /* ABT (0x17 -> 0xD7) */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD7
    msr cpsr, r0
    ldr sp, =0x5FF01000
    /* UND (0x1B -> 0xDB) */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xDB
    msr cpsr, r0
    ldr sp, =0x5FF00000
    /* Возврат в SVC (0x13 -> 0xD3) */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD3
    msr cpsr, r0

    /* r1202 (КОРЕНЬ падений Amiga): U-Boot 2025.01 работает в LPAE.
     * TTBCR.EAE=1 (стенд: 0x80000F00), DFSR F2=0x06 = Translation fault,
     * level 2. Таблицы 64-битные: TTBR0 -> L0 (4 КБ), записи L0 -> L1
     * (2-МБ блоки). Всё это лежит в 0x5FFF1000..0x5FFF4FFF — ровно под
     * нашим SVC-стеком (0x60000000, растёт ВНИЗ). Глубокие вызовы (PUAE,
     * FAT) затирали L1 → случайные Data Abort по разным адресам
     * (0x4A800000, 0x4C000000, 0x467AB5F0) при живой памяти.
     * Копируем L0 в 0x4A40C000 и все L1, на которые он ссылается, в
     * 0x4A410000+ (вне стека), правим указатели в L0; TTBR0 = копия.
     * Выполняется ДО установки стека и до любых глубоких C-вызовов. */
    mrc p15, 0, r0, c2, c0, 0        /* TTBR0 загрузчика (= L0, LPAE) */
    /* r1200-ДИАГ: запоминаем TTBR0 загрузчика в SRAM A1 0x8B0 (вне кэшей,
     * вне диапазона 0x880..0x8A8) — main напечатает для сверки. */
    ldr r3, =0x8B0
    str r0, [r3]
    ldr r1, =0x4A40C000              /* копия L0 (вне стека) */
    mov r2, #1024                    /* 4 КБ = 512 записей по 8 байт */
1:  ldr r4, [r0], #4
    str r4, [r1], #4
    subs r2, r2, #1
    bne 1b
    dsb
    /* Копируем L1-таблицы, на которые ссылается L0. В LPAE запись L0
     * покрывает 512 ГБ, а запись L1 — 1 ГБ; для 32-битного VA достаточно
     * L0[0], но просматриваем первые 4 записи — так карту разложил U-Boot.
     * DRAM стенда — 512 МБ (0x40000000..0x60000000), т.е. половина L1. */
    ldr r5, =0x4A40C000              /* L0-копия (её и правим) */
    ldr r6, =0x4A410000              /* куда кладём L1 */
    mov r7, #4
    ldr r11, =0xFFFFF000
2:  ldr r4, [r5]                     /* младшее слово записи L0 */
    and r8, r4, #3
    cmp r8, #3                       /* bits[1:0]=0b11 -> table */
    bne 3f
    and r8, r4, r11                  /* OA L1-таблицы */
    mov r9, #1024                    /* 4 КБ = 512 записей */
4:  ldr r10, [r8], #4
    str r10, [r6], #4
    subs r9, r9, #1
    bne 4b
    sub r10, r6, #4096               /* OA копии L1 */
    bic r4, r4, r11                  /* оставить флаги записи */
    orr r4, r4, r10
    str r4, [r5]
3:  add r5, r5, #8
    subs r7, r7, #1
    bne 2b
    dsb
    /* clean+invalidate копий (иначе аппаратный walker, идущий в DRAM
     * напрямую, не увидит dirty-строки D-cache core0): L0 + до 4 L1 = 32 КБ */
    ldr r0, =0x4A40C000
    ldr r1, =0x4A414000              /* L0 16 КБ + 4 L1 по 4 КБ = ровно 32 КБ (r1271) */
5:  mcr p15, 0, r0, c7, c14, 1       /* DCCIMVAC */
    add r0, r0, #32
    cmp r0, r1
    blo 5b
    dsb
    ldr r1, =0x4A40C000
    mcr p15, 0, r1, c2, c0, 0        /* TTBR0 = копия L0 */
    dsb
    isb
    mov r4, #0
    mcr p15, 0, r4, c8, c7, 0        /* invalidate TLB (все) */
    dsb
    isb

    /* Stack SVC: в конце 512MB DRAM (0x60000000) */
    ldr sp, =0x60000000

    /* Инвалидируем I-cache + DSB+ISB */
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0
    isb

    /* BSS = 0 (ARM mode). r0.417 (O3): NEON-обнуление — до 16-байтной
     * границы словами, дальше 16 байт за раз (VST1), хвост — словами.
     * VFP/NEON включён выше, q0 = 0. */
    ldr r0, =_bstart1
    ldr r1, =_bend1
    mov r2, #0
    vmov.i32 q0, #0
1:  cmp r0, r1
    bhs 5f
    tst r0, #15
    bne 2f
    sub r3, r1, r0
    cmp r3, #16
    bhs 3f
2:  str r2, [r0], #4
    b 1b
3:  vst1.8 {q0}, [r0]!
    b 1b
5:

    /* r778: Zero-init .a8_bss (NOLOAD, ядро Atari 800; linker.ld — 0x5F000000) —
     * BSS-цикл её не покрывает (отдельная секция, как .coherent). */
    ldr r0, =_a8_bss_start
    ldr r1, =_a8_bss_end
    cmp r0, r1
    beq 8f
7:  cmp r0, r1
    bhs 8f
    str r2, [r0], #4
    b 7b
8:

    /* r974..r1284: Zero-init .frodo_bss (NOLOAD, ядро C64 Frodo; linker.ld —
     * 0x52000000; r1284: бывшая зона .vice_bss, ядро заменено). BSS-цикл её
     * не покрывает (отдельная секция). */
    ldr r0, =_frodo_bss_start
    ldr r1, =_frodo_bss_end
    cmp r0, r1
    beq 9f
8:  cmp r0, r1
    bhs 9f
    str r2, [r0], #4
    b 8b
9:

    /* r1010: Zero-init .fs_bss (NOLOAD, файловый слой a8_fs; linker.ld —
     * 0x53E00000). BSS-цикл её не покрывает (отдельная секция). */
    ldr r0, =_fs_bss_start
    ldr r1, =_fs_bss_end
    cmp r0, r1
    beq 10f
9:  cmp r0, r1
    bhs 10f
    str r2, [r0], #4
    b 9b
10:

    /* r1734: .ep_bss пуста и удалена (EP-кадр живёт в .noinit_fbn). */

    /* Zero-init когерентной области (.coherent, NOLOAD — BSS-цикл её
     * не покрывает). Идёт ПОСЛЕ кучи, но до main. */
    ldr r0, =_coherent_start
    ldr r1, =_coherent_end
    cmp r0, r1
    beq 7f
6:  cmp r0, r1
    bhs 7f
    str r2, [r0], #4
    b 6b
7:

    /* r1009: блок обнуления .ring_buf удалён — секция пустая, кольцо звука
     * целиком в SRAM A1 (r1357: L=0x1000..0x4FFF, R=0x5000..0x8FFF);
     * меток _ring_buf_* больше нет. */

    /* C++ static constructors (__init_array) — иначе глобалы вроде
     *   unsigned char *scanlineY = get_address(0x8009)
     * остаются NULL, и NGP-рендер пишет в SRAM вместо VRAM.
     * init_array лежит в .text (не в BSS), поэтому не затрётся.
     * Формат: массив ARM-функций (4 байта каждая), blx работает из ARM. */
    ldr r0, =__init_array_start
    ldr r1, =__init_array_end
3:  cmp r0, r1
    beq 4f
    ldr r3, [r0]
    add r0, r0, #4
    push {r0, r1}
    blx r3
    pop {r0, r1}
    b 3b
4:

    bl main

_hang:
    b _hang

/* ---- r764: IRQ-диспетчер (GIC-400, DMA-аудио на CPU2) ----
 * Эталонная реализация (внешний аудит): srsdb/rfeia + выравнивание стека 8
 * (AAPCS) + spurious 1023 + EOI сразу в asm (мин. лаг, не зависит от C).
 * gic_dispatch(intid) — C-обработчик в gic.c (r0 = INTID).
 */
.section .text
.align 5
.global _irq_entry
_irq_entry:
    sub     lr, lr, #4              /* IRQ: LR = PC+8 → минус 4 = адрес возврата */
    srsdb   sp!, #0x12              /* сохранить SPSR_irq и LR_irq на сп. IRQ */
    push    {r0-r3, r12}            /* scratch-регистры */
    mov     r0, sp
    and     r1, r0, #4
    sub     sp, sp, r1              /* выравнивание стека по 8 (AAPCS) */
    push    {r1, lr}

    ldr     r0, =0x01C82000         /* GIC CPUIF */
    ldr     r1, [r0, #0x0C]         /* GICC_IAR = INTID */
    ldr     r2, =1023
    cmp     r1, r2
    beq     _irq_spurious           /* ложное прерывание — не обрабатывать */

    mov     r0, r1                  /* r0 = INTID → C-диспетчеру */
    push    {r1, r2}                /* r1 — caller-saved: сохранить INTID
                                       (пара регистров держит SP выровненным) */
    bl      gic_dispatch
    pop     {r1, r2}

    ldr     r0, =0x01C82000
    str     r1, [r0, #0x10]         /* GICC_EOIR = INTID (тот же ID!) */

_irq_spurious:
    pop     {r1, lr}
    add     sp, sp, r1              /* вернуть выравнивание */
    pop     {r0-r3, r12}
    rfeia   sp!                     /* восстановить SPSR+PC, вернуться */

/* ---- Точка входа CPU1 (TFT core) ----
 * Запускается h3_cpu_start(1, cpu1_entry):
 *  1) ядро выходит из сброса с выключенными MMU/кэшами
 *  2) ставим SVC-mode стек (отдельная область ниже исключений CPU0)
 *  3) прыгаем в tft_core_main — инициализация ILI9486 + цикл даунскейла
 */
.section .text
.global cpu1_entry
cpu1_entry:
    /* «Почта» в SRAM A1: ядро пишет magic первой инструкцией —
     * core0 ждёт его в h3_secondary_start (SRAM вне кэшей, видно сразу).
     * r1727: у CPU1 СВОЯ ячейка 0xC4 (CPU1_MAIL_ADDR в h3_smp.c). Общая
     * 0x20 давала ложное «ядро живо»: h3_secondary_start обнуляет 0x20 перед
     * попыткой, но живой CPU2 писал туда же свой magic.
     * Статус процессора — в 0x24 (1=вошёл). */
    mov r2, #0xC4
    ldr r3, =0x13579BDF
    str r3, [r2]
    mov r2, #0x24
    mov r3, #1
    str r3, [r2]
    /* VBAR = таблица векторов core0 (0x40000000). Иначе исключение на CPU1
     * уходит в SRAM-трамплин (0x0) тихо, без следов — P:/D: в UART не увидим. */
    ldr r0, =_vectors
    mcr p15, 0, r0, c12, c0, 0
    dsb
    isb
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD3       /* SVC, IRQ/FIQ off */
    msr cpsr, r0
    ldr sp, =0x5FE01000     /* стек CPU1: 4 МБ ниже верхнего банка */
    /* Стеки исключений CPU1. Обязательно: обработчики _undef/_prefetch/
     * _dataabort (UART-лог P:/D:) используют банковские SP режимов, иначе
     * сам обработчик упадёт. Адреса — ниже SVC-стека CPU1 (0x5FE01000),
     * не пересекаются с банками core0 (0x5FF0x000) и с EMU_FB. */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xDF       /* FIQ (0x11), I|F=1 */
    msr cpsr, r0
    ldr sp, =0x5FE00000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD2       /* IRQ (0x12) */
    msr cpsr, r0
    ldr sp, =0x5FDFF000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD7       /* ABT (0x17) */
    msr cpsr, r0
    ldr sp, =0x5FDFE000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xDB       /* UND (0x1B) */
    msr cpsr, r0
    ldr sp, =0x5FDFD000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD3       /* обратно в SVC */
    msr cpsr, r0
    /* VFP/NEON для CPU1: ядро выходит из сброса с CPACR=0 и FPEXC.EN=0.
     * С -O2 -mfpu=neon tft_core_main начинается с vpush {d8-d9} — без
     * этого разрешения первая же инструкция даёт UNDEF, а VBAR CPU1 ещё
     * указывает на SRAM-трамплин (0x00000000) — бесконечный ревход.
     * Включаем так же, как core0 в _start. */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)      /* CP10, CP11 full access */
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #0x40000000
    vmsr fpexc, r0                /* FPEXC.EN = 1 */
    isb
    /* r1685: MMU + кэши на CPU1 (решение владельца). Таблицы — копия L0 core0
     * (LPAE, TTBCR.EAE=1) из 0x4A40C000; значения TTBR0/TTBCR/DACR и МАСКА
     * SCTLR (M|C|I|Z) лежат в SRAM A1 0x9040.. (core0 положил до старта).
     * SCTLR меняем только маской — прочие биты (EE/TE/U/XP) не трогаем. */
    ldr r0, =0x9040
    ldr r1, [r0]                  /* TTBR0 */
    ldr r2, [r0, #4]              /* TTBCR (EAE=1) */
    ldr r3, [r0, #8]              /* DACR (домены) */
    ldr r4, [r0, #0x10]           /* маска SCTLR */
    /* r1714: на Cortex-A7 при ACTLR.SMP=0 L1-кэши отключены аппаратно,
     * независимо от SCTLR.C. Ставим SMP до включения MMU/кэшей. */
    mrc p15, 0, r6, c1, c0, 1     /* ACTLR */
    orr r6, r6, #0x40             /* SMP (bit 6) */
    mcr p15, 0, r6, c1, c0, 1
    isb
    /* r1716: фактический ACTLR — core0 прочтёт при старте игры (0x9070) */
    mrc p15, 0, r6, c1, c0, 1
    ldr r0, =0x9070
    str r6, [r0]
    mrc p15, 0, r5, c1, c0, 0     /* SCTLR ДО — что досталось от U-Boot */
    ldr r0, =0x9054
    str r5, [r0]
    mcr p15, 0, r2, c2, c0, 2     /* TTBCR */
    isb
    mcr p15, 0, r3, c3, c0, 0     /* DACR */
    mcr p15, 0, r1, c2, c0, 0     /* TTBR0 */
    dsb
    isb
    mov r0, #0
    mcr p15, 0, r0, c8, c7, 0     /* TLBIALL — таблицы новые для этого ядра */
    mcr p15, 0, r0, c7, c5, 0     /* ICIALLU */
    dsb
    isb
    mrc p15, 0, r2, c1, c0, 0     /* SCTLR: было (MMU/кэши выкл) */
    orr r2, r2, r4                /* + M|C|I|Z */
    mcr p15, 0, r2, c1, c0, 0
    isb
    /* r1685: после включения — сбросить I-cache (D-cache пуст: он был выключен,
     * а «зомби» U-Boot живут в DRAM/L2 — L2 чистит core0). */
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0     /* ICIALLU */
    dsb
    isb
    mrc p15, 0, r3, c1, c0, 0     /* факт — core0 прочтёт ПОСЛЕ флага */
    ldr r0, =0x904C
    str r3, [r0]
    /* r1687: флаг готовности: строки/структуры через почту не гоняем —
     * core0 видит только числа, и лишь после этого флага (правило владельца). */
    mov r3, #1
    ldr r0, =0x9058
    str r3, [r0]
    mov r2, #0x24
    mov r3, #0x0E          /* st=0x0E — «сейчас прыгнем в tft_core_main» */
    str r3, [r2]
    ldr r0, =tft_core_main /* прямой прыжок через литерал (вместо bl) */
    bx  r0
    mov r2, #0x24
    mov r3, #0xEF           /* st=0xEF — вернулись (не должно) */
    str r3, [r2]
2:  b 2b

/* ---- Точка входа CPU2 (audio core) ----
 * Ф1 (r585): аудио-ядро. Запускается h3_cpu_start(2, cpu2_entry):
 *  1) выходит из сброса с выключенными MMU/кэшами
 *  2) SVC-стек (отдельная область ниже стека CPU1)
 *  3) VFP/NEON (как cpu1_entry) — иначе Undefined на первой C-инструкции
 /* 4) прыжок в cpu2_audio_entry (audio_core.c) — вечный цикл долива I2S.
  * MMU выключен: кольцо звука и вся почта (флаги, индексы) — в SRAM A1
  * (r957/r1357), доступны по физическим адресам сразу.
  * VBAR ставим на таблицу векторов core0 (исключения дадут P:/D: в UART).
  */
.section .text
.global cpu2_entry
cpu2_entry:
    /* «Почта» в SRAM A1: h3_secondary_start(cpu=2) (h3_smp.c) ждёт magic
     * в 0x20 ПОСЛЕ release — записываем 0x13579BDF. У CPU1 своя ячейка 0xC4. */
    mov r2, #0x20
    ldr r3, =0x13579BDF
    str r3, [r2]
    /* Статус аудио-ядра — СВОЯ ячейка 0x90 (SRAM A1, uncached), чтобы не
     * пересекаться со статусом CPU1 (0x24, TFT_STAT). Значение 0xA2 —
     * «CPU2 в трамплине, иду в cpu2_audio_entry». Диагностика: core0 может
     * читать 0x90 как признак успешного подъёма аудио-ядра. */
    mov r2, #0x90
    mov r3, #0xA2
    str r3, [r2]
    ldr r0, =_vectors
    mcr p15, 0, r0, c12, c0, 0
    dsb
    isb
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD3       /* SVC, IRQ/FIQ off */
    msr cpsr, r0
    ldr sp, =0x5FC01000     /* стек CPU2 audio: 4 МБ ниже стека/банков CPU1 */
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xDF       /* FIQ */
    msr cpsr, r0
    ldr sp, =0x5FC00000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD2       /* IRQ */
    msr cpsr, r0
    ldr sp, =0x5FBFF000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD7       /* ABT */
    msr cpsr, r0
    ldr sp, =0x5FBFE000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xDB       /* UND */
    msr cpsr, r0
    ldr sp, =0x5FBFD000
    mrs r0, cpsr
    bic r0, r0, #0x1F
    orr r0, r0, #0xD3       /* обратно в SVC */
    msr cpsr, r0
    /* VFP/NEON для CPU2 — как cpu1_entry (CPACR + FPEXC.EN) */
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #(0xF << 20)
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #0x40000000
    vmsr fpexc, r0
    isb
    ldr r0, =cpu2_audio_entry
    bx  r0
2:  b 2b
.end