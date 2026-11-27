// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The radio's own clock: the STM32 RTC on the LSE crystal, in the backup domain (hal_time.h, platform.h). It runs from
// that crystal, so reading it costs nothing and setting it writes no flash. A backup register says this firmware set the
// calendar: without it (the domain lost its supply, or another firmware's clock was running) the clock is invalid until
// a fix or the CPS sets it again, so nothing shows a time that was never true.
// Whether the domain survives the power switch off is the board's business (hardware-<radio>.md: VBAT); where it does
// not, the clock is the last time it was set until the radio has a fix again.
#include "config.h"
#include "platform.h"
#include "hal_time.h"

#define RTC_SET_MARKER	0x52464431u	// "RFD1" in RTC->BKP0R: the calendar was set, so its time is one to trust

static bool rtc_up;			// the RTC runs on the LSE

static uint32_t bcd(unsigned v)
{
	return (uint32_t)(((v / 10u) << 4) | (v % 10u));
}

static unsigned unbcd(uint32_t v)
{
	return (unsigned)((v >> 4) * 10u + (v & 0xFu));
}

// Days since 1970-01-01 of a civil date and back (Hinnant's algorithms): no table, and every year works
static int32_t days_from_civil(int y, unsigned m, unsigned d)
{
	y -= m <= 2u;
	int era = (y >= 0 ? y : y - 399) / 400;
	unsigned yoe = (unsigned)(y - era * 400);
	unsigned doy = (153u * (m + (m > 2u ? -3u : 9u)) + 2u) / 5u + d - 1u;
	unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
	return (int32_t)era * 146097 + (int32_t)doe - 719468;
}

static void civil_from_days(int32_t z, int *y, unsigned *m, unsigned *d)
{
	z += 719468;
	int era = (z >= 0 ? z : z - 146096) / 146097;
	unsigned doe = (unsigned)(z - era * 146097);
	unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
	unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
	unsigned mp = (5u * doy + 2u) / 153u;
	unsigned yy = (unsigned)((int)yoe + era * 400);
	*d = doy - (153u * mp + 2u) / 5u + 1u;
	*m = mp < 10u ? mp + 3u : mp - 9u;
	*y = (int)(yy + (*m <= 2u ? 1u : 0u));
}

// The calendar as Unix seconds; 0 for a date the counters can't hold (2000-01-01 .. 2099-12-31)
static uint32_t calendar_utc(void)
{
	uint32_t tr = RTC->TR, dr = RTC->DR;
	unsigned s = unbcd(tr & 0x7Fu), mi = unbcd((tr >> 8) & 0x7Fu), h = unbcd((tr >> 16) & 0x3Fu);
	unsigned d = unbcd((dr >> 13) & 0x3Fu), m = unbcd((dr >> 8) & 0x1Fu), y = 2000u + unbcd(dr & 0xFFu);
	if (m < 1u || m > 12u || d < 1u || d > 31u || h > 23u || mi > 59u || s > 59u) {
		return 0;
	}
	return (uint32_t)((int64_t)days_from_civil((int)y, m, d) * 86400 + h * 3600u + mi * 60u + s);
}

// Write the calendar (1 Hz from 32.768 kHz, 24 hour) and leave the marker alone: init() programs a calendar nothing has
// set, hal_time_set() programs one and marks it
static void rtc_program(uint32_t unix_utc)
{
	uint32_t days = unix_utc / 86400u, sod = unix_utc % 86400u;
	int y;
	unsigned m, d;
	civil_from_days((int32_t)days, &y, &m, &d);
	unsigned h = sod / 3600u, mi = sod / 60u % 60u, s = sod % 60u;
	unsigned wd = (unsigned)((days + 3u) % 7u) + 1u;	// 1 = Monday, as the register wants it
	RTC->WPR = 0xCA;
	RTC->WPR = 0x53;
	RTC->ISR |= RTC_ISR_INIT;
	for (uint32_t t = 0; t < 100000u && (RTC->ISR & RTC_ISR_INITF) == 0; t++) {
	}
	RTC->PRER = 127u | (255u << 16);
	RTC->DR = bcd((unsigned)(y % 100)) | (bcd(m) << 8) | (bcd(d) << 13) | (wd << 17);
	RTC->TR = bcd(s) | (bcd(mi) << 8) | (bcd(h) << 16);
	RTC->CR |= RTC_CR_BYPSHAD;		// read the counters directly: no wait for the shadow registers
	RTC->ISR &= ~RTC_ISR_INIT;
	for (uint32_t t = 0; t < 100000u && (RTC->ISR & RTC_ISR_INITS) == 0; t++) {
	}
	RTC->WPR = 0xFF;
}

// First thing after the clock is up (main.c): start the RTC on the LSE the first time this domain is powered, and leave
// it alone from then on, so a reset does not lose the time
void stm32_rtc_init(void)
{
	HAL_PWR_EnableBkUpAccess();
	if ((RCC->BDCR & RCC_BDCR_LSERDY) == 0) {
		return;		// no crystal, or it never started: this radio has no clock
	}
	if ((RCC->BDCR & (RCC_BDCR_RTCSEL | RCC_BDCR_RTCEN)) != (RCC_BDCR_RTCSEL_0 | RCC_BDCR_RTCEN)) {
		uint32_t bdcr = RCC->BDCR & ~(RCC_BDCR_RTCSEL | RCC_BDCR_RTCEN);
		RCC->BDCR = bdcr | RCC_BDCR_RTCSEL_0;
		RCC->BDCR = bdcr | RCC_BDCR_RTCSEL_0 | RCC_BDCR_RTCEN;
		RTC->BKP0R = 0;		// another firmware's time, or none: nothing to trust
		rtc_program(0);		// a calendar to run from until something sets the time
	}
	rtc_up = true;
}

bool hal_time_valid(void)
{
	return rtc_up && RTC->BKP0R == RTC_SET_MARKER;
}

uint32_t hal_time_utc(void)
{
	return hal_time_valid() ? calendar_utc() : 0;
}

bool hal_time_set(uint32_t unix_utc)
{
	if (!rtc_up || unix_utc == 0) {
		return false;
	}
	HAL_PWR_EnableBkUpAccess();
	rtc_program(unix_utc);
	RTC->BKP0R = RTC_SET_MARKER;
	return true;
}
