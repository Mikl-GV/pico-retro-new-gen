// sega_prof.cpp — r1768: диагностический слой фаз кадра аркад.
//
// Сборка только с `make SEGA_PROF=1` (в релизе не линкуется). Время снимается
// link-time `--wrap`: перехватываются вызовы SekRun/ZetRun/mcs51Run/
// BurnTimerUpdate/BurnDrvRedraw/BurnDrvFrame, поэтому вендорные файлы FBNeo
// остаются эталонными (правило docs/PITFALLS.md §34).
//
// Строка `SEGAP:` печатается раз в 120 кадров: средние мс на кадр по фазам.
// Абсолютные значения включают накладные расходы самих обёрток (две пары
// чтений HSTMR на вызов) — для сравнения «до/после» это постоянно.

#include <stdint.h>
#include "h3_hs_timer.h"

extern "C" void emu_log_printf(const char* fmt, ...);

// Оригиналы (link-time --wrap: __wrap_X -> X, __real_X -> оригинал).
extern "C" {
int32_t __real__Z6SekRuni(int32_t n);
int32_t __wrap__Z6SekRuni(int32_t n);
int32_t __real__Z6ZetRuni(int32_t n);
int32_t __wrap__Z6ZetRuni(int32_t n);
int32_t __real__Z8mcs51Runi(int32_t n);
int32_t __wrap__Z8mcs51Runi(int32_t n);
void    __real__Z15BurnTimerUpdatei(int32_t n);
void    __wrap__Z15BurnTimerUpdatei(int32_t n);
int32_t __real_BurnDrvRedraw(void);
int32_t __wrap_BurnDrvRedraw(void);
int32_t __real__Z14System18Renderv(void);
int32_t __wrap__Z14System18Renderv(void);
int32_t __real__Z15System16ARenderv(void);
int32_t __wrap__Z15System16ARenderv(void);
int32_t __real_BurnDrvFrame(void);
int32_t __wrap_BurnDrvFrame(void);
}

static uint32_t acc_sek, acc_zet, acc_mcu, acc_tmr, acc_draw, acc_frame;
static uint32_t frames;

int32_t __wrap__Z6SekRuni(int32_t n)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real__Z6SekRuni(n);
	acc_sek += h3_hs_timer_lo_us() - t;
	return r;
}

int32_t __wrap__Z6ZetRuni(int32_t n)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real__Z6ZetRuni(n);
	acc_zet += h3_hs_timer_lo_us() - t;
	return r;
}

int32_t __wrap__Z8mcs51Runi(int32_t n)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real__Z8mcs51Runi(n);
	acc_mcu += h3_hs_timer_lo_us() - t;
	return r;
}

void __wrap__Z15BurnTimerUpdatei(int32_t n)
{
	uint32_t t = h3_hs_timer_lo_us();
	__real__Z15BurnTimerUpdatei(n);
	acc_tmr += h3_hs_timer_lo_us() - t;
}

int32_t __wrap_BurnDrvRedraw(void)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real_BurnDrvRedraw();
	acc_draw += h3_hs_timer_lo_us() - t;
	return r;
}

int32_t __wrap__Z14System18Renderv(void)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real__Z14System18Renderv();
	acc_draw += h3_hs_timer_lo_us() - t;
	return r;
}

int32_t __wrap__Z15System16ARenderv(void)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real__Z15System16ARenderv();
	acc_draw += h3_hs_timer_lo_us() - t;
	return r;
}

int32_t __wrap_BurnDrvFrame(void)
{
	uint32_t t = h3_hs_timer_lo_us();
	int32_t r = __real_BurnDrvFrame();
	acc_frame += h3_hs_timer_lo_us() - t;

	if (++frames >= 120) {
		emu_log_printf("SEGAP: 68k %.2f snd %.2f mcu %.2f draw %.2f frame %.2f ms\n",
			acc_sek / 120000.0f, (acc_zet + acc_tmr) / 120000.0f,
			acc_mcu / 120000.0f, acc_draw / 120000.0f, acc_frame / 120000.0f);
		acc_sek = acc_zet = acc_mcu = acc_tmr = acc_draw = acc_frame = 0;
		frames = 0;
	}
	return r;
}
