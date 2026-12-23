// SPDX-License-Identifier: GPL-2.0-or-later
/* The FRITZ!Smart ULE devices' records: see ule_fritz.h. */
#include "ule_fritz.h"

#include <stdio.h>
#include <string.h>

/* Minutes since 2000-01-01 00:00, or -1 if that is no date. */
static int32_t minutes(unsigned year, unsigned month, unsigned day,
		       unsigned hour, unsigned minute)
{
	static const uint8_t len[12] = { 31, 28, 31, 30, 31, 30,
					 31, 31, 30, 31, 30, 31 };
	const unsigned leap = year % 4u == 0;	/* right for 2000..2099 */
	int32_t days;
	unsigned m;

	if (year > 99u || month < 1u || month > 12u || day < 1u ||
	    day > len[month - 1u] + (month == 2u ? leap : 0u) ||
	    hour > 23u || minute > 59u)
		return -1;
	days = (int32_t)(year * 365u + (year + 3u) / 4u + day - 1u);
	for (m = 1; m < month; m++)
		days += len[m - 1u] + (m == 2u ? (int32_t)leap : 0);
	return days * 1440 + (int32_t)(hour * 60u + minute);
}

enum ule_fritz_time ule_fritz_time_check(const struct ule_rec *r,
					 const struct dect_time *now)
{
	const uint8_t *d = r->data;
	int32_t theirs, off;

	if (r->type != ULE_FRITZ_TIME || r->len < ULE_FRITZ_TIME_LEN || !d[0])
		return ULE_FRITZ_TIME_NONE;
	theirs = minutes(d[5], d[4], d[3], d[2], d[1]);
	if (theirs < 0)
		return ULE_FRITZ_TIME_DUE;
	/* below 2^31: 100 years are 52.6 million minutes; so not in seconds */
	off = minutes(now->year, now->month, now->day, now->hour,
		      now->minute) - theirs;
	if (off > 3 || off < -3)
		return ULE_FRITZ_TIME_DUE;
	off = off * 60 + now->second;
	return off > ULE_FRITZ_TIME_OFF_S || off < -ULE_FRITZ_TIME_OFF_S ?
	       ULE_FRITZ_TIME_DUE : ULE_FRITZ_TIME_GOOD;
}

void ule_fritz_time_set(uint8_t d[ULE_FRITZ_TIME_LEN],
			const struct dect_time *now)
{
	d[0] = ULE_FRITZ_SET;
	d[1] = now->minute;
	d[2] = now->hour;
	d[3] = now->day;
	d[4] = now->month;
	d[5] = now->year;
}

int ule_fritz_switch_state(const struct ule_rec *r)
{
	/* D0 is not looked at, as at the stock base [CR 7590AX/A-0026 §5] */
	if (r->type != ULE_FRITZ_SWITCH || r->len < ULE_FRITZ_SWITCH_LEN ||
	    r->data[1] > 1u)
		return -1;
	return r->data[1];
}

void ule_fritz_switch_set(uint8_t d[ULE_FRITZ_SWITCH_LEN], int on)
{
	d[0] = on < 0 ? ULE_FRITZ_GET : ULE_FRITZ_SET;
	d[1] = on < 0 ? 0x02u : on ? 1u : 0u;
}

static uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
	       (uint32_t)p[2] << 8 | p[3];
}

unsigned ule_fritz_read(struct ule_fritz_values *v, const struct ule_rec *r)
{
	const uint8_t *d = r->data;
	unsigned has = 0, i;

	switch (r->type) {
	case ULE_FRITZ_CONTACT:
		if (r->len < ULE_FRITZ_CONTACT_LEN || d[6] > 1u)
			break;
		v->open = d[6];
		has = ULE_FRITZ_HAS_CONTACT;
		break;
	case ULE_FRITZ_STATE:
		if (r->len < 1u || d[0] > 100u)
			break;
		v->battery = d[0];
		has = ULE_FRITZ_HAS_BATTERY;
		break;
	case ULE_FRITZ_TEMP:
		if (r->len < 4u)
			break;
		v->temp = (int32_t)be32(d);
		has = ULE_FRITZ_HAS_TEMP;
		break;
	case ULE_FRITZ_METER:
		if (r->len < 4u * ULE_FRITZ_METERS)
			break;
		for (i = 0; i < ULE_FRITZ_METERS; i++)
			v->meter[i] = be32(d + 4u * i);
		has = ULE_FRITZ_HAS_METER;
		break;
	}
	v->known |= has;
	return has;
}

int ule_fritz_standby(const struct ule_rec *r, uint32_t *power, uint32_t *s)
{
	if (r->type != ULE_FRITZ_STANDBY || r->len < 15u || r->data[0] ||
	    be32(r->data + 1) != 0x14u)
		return -1;
	*power = be32(r->data + 7);
	*s = be32(r->data + 11);
	/* [CR 7590AX/A-0031] */
	return *power && *power != 0xFFFFu && *s && *s != 0xFFFFu;
}

void ule_fritz_standby_clear(uint8_t d[ULE_FRITZ_STANDBY_LEN])
{
	memset(d, 0, ULE_FRITZ_STANDBY_LEN);
	d[0] = ULE_FRITZ_SET;
	d[4] = 0x14;		/* the kind of rule */
	d[6] = 0x05;		/* this and the next are fixed */
	d[18] = 0x0F;
}

int ule_fritz_led(const struct ule_rec *r)
{
	const uint8_t *d = r->data;

	/* D1-D2: which LED, always 0 */
	if (r->type != ULE_FRITZ_LED || r->len < ULE_FRITZ_LED_LEN || d[0] ||
	    d[1] || d[2])
		return -1;
	return !d[3] && (d[4] == ULE_FRITZ_LED_ON ||
			 d[4] == ULE_FRITZ_LED_OFF) ? d[4] : 0;
}

void ule_fritz_led_set(uint8_t d[ULE_FRITZ_LED_LEN], uint8_t led)
{
	memset(d, 0, ULE_FRITZ_LED_LEN);
	d[0] = ULE_FRITZ_SET;
	d[4] = led;
}

int ule_fritz_thermo(struct ule_fritz_thermo *t, const struct ule_rec *r)
{
	const uint8_t *d = r->data;

	if (r->type == ULE_FRITZ_RTEMP && r->len >= 3u) {
		t->known &= ULE_FRITZ_HAS_LOCK | ULE_FRITZ_HAS_CHARGE |
			    ULE_FRITZ_HAS_VALVE;
		if (d[1] < ULE_FRITZ_T_OFF) {
			t->temp = (int16_t)(5 * d[1]);
			/* the offset, its sign inverted */
			if (r->len >= 6u && d[5] != ULE_FRITZ_NONE)
				t->temp = (int16_t)(t->temp -
						    5 * (int8_t)d[5]);
			t->known |= ULE_FRITZ_HAS_ROOM;
		}
		if (d[2] != ULE_FRITZ_T_KEEP) {
			t->target = d[2];
			t->known |= ULE_FRITZ_HAS_TARGET;
		}
		if (r->len >= 5u && d[3] < ULE_FRITZ_T_OFF) {
			t->economy = d[3];
			t->known |= ULE_FRITZ_HAS_ECONOMY;
		}
		if (r->len >= 5u && d[4] < ULE_FRITZ_T_OFF) {
			t->comfort = d[4];
			t->known |= ULE_FRITZ_HAS_COMFORT;
		}
		if (r->len >= 8u && d[6] != ULE_FRITZ_NONE) {
			t->window = d[6];
			t->known |= ULE_FRITZ_HAS_WINDOW;
		}
		if (r->len >= 8u && d[7] != ULE_FRITZ_NONE) {
			t->window_min = d[7];
			t->known |= ULE_FRITZ_HAS_WMIN;
		}
		t->changed = r->len >= 12u ? be32(d + 8) : 0;
		return 1;
	}
	if (r->type == ULE_FRITZ_RSTATE && r->len >= 5u) {
		t->confirm = d[1] & 1u;
		t->lock = d[1] >> 1 & 1u;
		t->low = d[1] >> 7;
		t->known |= ULE_FRITZ_HAS_LOCK;
		t->fault = d[3];
		t->known &= ~(ULE_FRITZ_HAS_CHARGE | ULE_FRITZ_HAS_VALVE);
		if (d[4] <= 100u) {
			t->battery = d[4];
			t->known |= ULE_FRITZ_HAS_CHARGE;
		}
		/* 0xFD until the valve has moved [CR 7590AX/A-0039 §3] */
		if (r->len >= ULE_FRITZ_RSTATE_LEN &&
		    d[9] <= ULE_FRITZ_VALVE_MAX) {
			t->valve = d[9];
			t->known |= ULE_FRITZ_HAS_VALVE;
		}
		return 1;
	}
	return 0;
}

int ule_fritz_firmware(const struct ule_rec *r, uint8_t *major, uint8_t *minor)
{
	if (r->type != ULE_FRITZ_FIRMWARE || r->len < 2u || r->data[0] > 99u)
		return 0;
	*minor = r->data[0];
	*major = r->data[1];
	return 1;
}

int ule_fritz_plan_sum(const struct ule_rec *r, uint16_t *sum)
{
	const uint8_t *d = r->data;

	if (r->type != ULE_FRITZ_CHECK || r->len < 2u ||
	    (d[0] << 8 | d[1]) != (int)ULE_FRITZ_PLAN)
		return 0;
	if (r->len < ULE_FRITZ_CHECK_LEN)
		return -1;
	*sum = (uint16_t)(d[3] << 8 | d[4]);
	return 1;
}

int ule_fritz_plan(const struct ule_rec *r, unsigned *first, unsigned *n,
		   const uint8_t **days)
{
	if (r->type != ULE_FRITZ_PLAN || !r->len)
		return 0;
	if (r->extra == 1u && r->len == 1u + 4u * ULE_FRITZ_PLAN_DAY) {
		*first = 0;
		*n = 4;
		*days = r->data + 1;	/* D0: not looked at */
		return 1;
	}
	if (!r->extra && r->len == 3u * ULE_FRITZ_PLAN_DAY) {
		*first = 4;
		*n = 3;
		*days = r->data;
		return 2;
	}
	return -1;
}

unsigned ule_fritz_plan_day(const uint8_t d[ULE_FRITZ_PLAN_DAY], char *buf,
			    size_t cap)
{
	unsigned i, n = 0;
	size_t at = 0;
	int w;

	snprintf(buf, cap, "no switching times");
	for (i = 0; i < ULE_FRITZ_PLAN_DAY; i++) {
		if (d[i] == 0xFFu)
			continue;
		if (d[i] < 96u)
			w = snprintf(buf + at, cap - at, "%s%s %02u:%02u",
				     n ? ", " : "", i % 2u ? "economy" :
				     "comfort", d[i] / 4u, d[i] % 4u * 15u);
		else
			w = snprintf(buf + at, cap - at, "%s%s 0x%02x?",
				     n ? ", " : "", i % 2u ? "economy" :
				     "comfort", d[i]);
		n++;
		if (w < 0 || (size_t)w >= cap - at)
			break;
		at += (size_t)w;
	}
	return n;
}

int ule_fritz_is_radiator(const struct ule_rec *r)
{
	return r->type == ULE_FRITZ_VERSION && r->len >= 7u &&
	       (be32(r->data + 3) & ULE_FRITZ_FN_RADIATOR);
}

uint32_t ule_fritz_local_s(const struct dect_time *now)
{
	const int32_t min = minutes(now->year, now->month, now->day,
				    now->hour, now->minute);

	/* from 1970 to 2000: 946684800 s */
	return min < 0 ? 0 : 946684800u + 60u * (uint32_t)min + now->second;
}

void ule_fritz_target_set(uint8_t d[ULE_FRITZ_RTEMP_LEN], uint8_t target,
			  uint32_t at)
{
	memset(d, 0, ULE_FRITZ_RTEMP_LEN);
	d[0] = ULE_FRITZ_SET;
	d[2] = target;
	d[3] = d[4] = ULE_FRITZ_T_KEEP;
	d[5] = d[6] = d[7] = 0x80u;	/* leave as they are */
	d[8] = (uint8_t)(at >> 24);
	d[9] = (uint8_t)(at >> 16);
	d[10] = (uint8_t)(at >> 8);
	d[11] = (uint8_t)at;
}

void ule_fritz_version_set(uint8_t d[ULE_FRITZ_VERSION_LEN])
{
	static const uint8_t v[7] = { 0x01, 0x01, 0x0C, 0x00,
				      0xFF, 0xFF, 0xFF };

	/* D7, the language, stays 0: which number is which is not known */
	memset(d, 0, ULE_FRITZ_VERSION_LEN);
	memcpy(d, v, sizeof(v));
}
