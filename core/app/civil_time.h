// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Civil time for the radio's clock (hal_time.h): a UTC date and time out of Unix seconds, and back. The firmware keeps
// no time zone table and no DST rules, so a page that lets the operator set the clock edits UTC; the spec of the page
// says so (docs/spec/settings.md 4.13, docs/spec/ui.md 3.5).
#ifndef APP_CIVIL_TIME_H
#define APP_CIVIL_TIME_H

#include <stdint.h>
#include <stdbool.h>

// Unix seconds of a UTC date and time (proleptic Gregorian, 2000 to 2099 are the years the clocks accept). False for a
// date that does not exist (February 30th, a month past 12) or an hour, minute or second out of range
bool civil_to_unix(uint16_t year, uint8_t month, uint8_t day, uint8_t hour, uint8_t minute, uint8_t second,
	uint32_t *unix_utc);

// The UTC date and time of Unix seconds
void unix_to_civil(uint32_t unix_utc, uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *hour, uint8_t *minute,
	uint8_t *second);

// Days in a month of a year, February 29th on a leap year
uint8_t civil_days_in_month(uint16_t year, uint8_t month);

// The local seconds of a UTC one, with an offset in minutes (the time zone the operator set; the clock itself keeps
// UTC, docs/spec/ui.md 3.5). The offset is a whole number of quarter hours, as a radio's time zone page offers
uint32_t civil_local_seconds(uint32_t unix_utc, int16_t offset_min);

#endif
