/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Device profile of the FRITZ!Smart ULE devices, manufacturer code 0x0B74:
 * what their records mean (docs/ule-stub-mails.md §7, §19; the design is
 * docs/ule-layer.md, "Sending to the devices"). No I/O, no daemon state;
 * tested by tests/test_ule.c.
 */
#ifndef OPENDECTCELL_ULE_FRITZ_H
#define OPENDECTCELL_ULE_FRITZ_H

#include <stddef.h>
#include <stdint.h>

#include "dect_time.h"
#include "ule_mail.h"

#define ULE_FRITZ_TIME		0x0003u	/* record type: date and time */
#define ULE_FRITZ_TIME_LEN	6u
#define ULE_FRITZ_GET		0x01u	/* D0: a query */
#define ULE_FRITZ_SET		0x02u	/* D0: the value follows */
#define ULE_FRITZ_SWITCH	0x0040u	/* record type: the 230 V switch */
#define ULE_FRITZ_SWITCH_LEN	2u
#define ULE_FRITZ_STATE		0x0002u	/* D0: battery, percent (assumed) */
#define ULE_FRITZ_CONTACT	0x0011u	/* D6: the contact, 1 = open */
#define ULE_FRITZ_CONTACT_LEN	7u
#define ULE_FRITZ_TEMP		0x0020u	/* D0-D3, 0.1 degrees C (assumed) */
#define ULE_FRITZ_METER		0x0023u	/* five 32-bit values */
#define ULE_FRITZ_METERS	5u
/* What a plug has stored; only asked for (docs/ule-stub-mails.md §19). */
#define ULE_FRITZ_DEFAULT	0x0050u	/* the switch after a power cut */
#define ULE_FRITZ_LED		0x0051u	/* the LEDs at its keys */
#define ULE_FRITZ_LED_LEN	5u
#define ULE_FRITZ_LED_ON	2u
#define ULE_FRITZ_LED_OFF	3u
#define ULE_FRITZ_LOCK		0x0052u
#define ULE_FRITZ_STANDBY	0x0060u
#define ULE_FRITZ_COUNTDOWN	0x0061u
#define ULE_FRITZ_SCHEDULES	0x0081u
#define ULE_FRITZ_ASK_MAX	24u
/* A radiator controller (docs/ule-stub-mails.md §22). */
#define ULE_FRITZ_SLEEP		0x0004u	/* D0-D1: its sleep time, minutes */
#define ULE_FRITZ_FIRMWARE	0x0006u	/* D0 minor, D1 major (assumed) */
#define ULE_FRITZ_VERSION	0x0007u
#define ULE_FRITZ_VERSION_LEN	15u
#define ULE_FRITZ_FN_RADIATOR	0x40u	/* D3-D6, function bits */
#define ULE_FRITZ_RSTATE	0x0090u
#define ULE_FRITZ_RSTATE_LEN	10u
#define ULE_FRITZ_PLAN		0x0091u	/* week plan (docs/ule-stub-mails.md §22) */
#define ULE_FRITZ_CHECK		0x0008u	/* D0-D1 a type, D3-D4 its checksum */
#define ULE_FRITZ_CHECK_LEN	5u
#define ULE_FRITZ_PLAN_EMPTY	0xC836u	/* of a plan without switching times */
#define ULE_FRITZ_PLAN_DAY	8u	/* bytes of a day */
#define ULE_FRITZ_PLAN_DAY_TEXT	128u	/* enough for ule_fritz_plan_day() */
#define ULE_FRITZ_RTEMP		0x0092u	/* temperatures, unit 0.5 degrees C */
#define ULE_FRITZ_RTEMP_LEN	12u
#define ULE_FRITZ_T_OFF		0xFDu	/* from here on no temperature */
#define ULE_FRITZ_T_ON		0xFEu
#define ULE_FRITZ_T_KEEP	0xFFu	/* to the device; from it: no value */
#define ULE_FRITZ_T_MIN		16u	/* 8 degrees C */
#define ULE_FRITZ_T_MAX		56u
#define ULE_FRITZ_TIME_OFF_S	120	/* a clock this much off gets set */

/* What a device's date-time record asks for. */
enum ule_fritz_time {
	ULE_FRITZ_TIME_NONE = 0,	/* no question */
	ULE_FRITZ_TIME_GOOD,		/* a question, and its clock is right */
	ULE_FRITZ_TIME_DUE,		/* a question, and its clock is off */
};

/*
 * Record r against our local time now [CR 7590AX/A-0022 §1]. A clock that
 * holds no date counts as off.
 */
enum ule_fritz_time ule_fritz_time_check(const struct ule_rec *r,
					 const struct dect_time *now);

/* The answer, local time; the numbers binary, not BCD [CR 7590AX/A-0024 §1]. */
void ule_fritz_time_set(uint8_t d[ULE_FRITZ_TIME_LEN],
			const struct dect_time *now);

/*
 * The switch state a device's record reports: 1 on, 0 off, -1 if it is no
 * such report. on: 1 or 0 to switch, -1 to ask [CR 7590AX/A-0022 §2].
 */
int ule_fritz_switch_state(const struct ule_rec *r);
void ule_fritz_switch_set(uint8_t d[ULE_FRITZ_SWITCH_LEN], int on);

/* The last readings of a device, raw (docs/ule-stub-mails.md §7, §21). */
#define ULE_FRITZ_HAS_CONTACT	0x01u
#define ULE_FRITZ_HAS_BATTERY	0x02u
#define ULE_FRITZ_HAS_TEMP	0x04u
#define ULE_FRITZ_HAS_METER	0x08u

struct ule_fritz_values {
	unsigned known;		/* ULE_FRITZ_HAS_* */
	uint8_t  open;
	uint8_t  battery;
	int32_t  temp;
	uint32_t meter[ULE_FRITZ_METERS]; /* power, current, voltage, energy, factor */
};

/*
 * The standby rule in a plug's answer (docs/ule-stub-mails.md §19): 1 it switches
 * itself off after *s seconds below *power (0.01 W), 0 it has no active rule,
 * -1 r is no such answer.
 */
int ule_fritz_standby(const struct ule_rec *r, uint32_t *power, uint32_t *s);

/* The record that deletes it: power and time 0 [CR 7590AX/A-0046 §2]. */
#define ULE_FRITZ_STANDBY_LEN	24u
void ule_fritz_standby_clear(uint8_t d[ULE_FRITZ_STANDBY_LEN]);

/*
 * The LEDs a plug reports: ULE_FRITZ_LED_ON or _OFF, 0 another value, -1 r is
 * no such report; and the record that sets them [CR 7590AX/A-0047 §2].
 */
int ule_fritz_led(const struct ule_rec *r);
void ule_fritz_led_set(uint8_t d[ULE_FRITZ_LED_LEN], uint8_t led);

/* The last readings of a radiator controller. */
#define ULE_FRITZ_HAS_ROOM	0x01u
#define ULE_FRITZ_HAS_TARGET	0x02u
#define ULE_FRITZ_HAS_LOCK	0x04u	/* lock, low, confirm and fault */
#define ULE_FRITZ_HAS_CHARGE	0x08u
#define ULE_FRITZ_HAS_VALVE	0x10u
#define ULE_FRITZ_HAS_ECONOMY	0x20u
#define ULE_FRITZ_HAS_COMFORT	0x40u
#define ULE_FRITZ_HAS_WINDOW	0x80u
#define ULE_FRITZ_HAS_WMIN	0x100u
#define ULE_FRITZ_VALVE_MAX	100u	/* above it: no position */
#define ULE_FRITZ_NONE		0x80u	/* no offset, no window value */

struct ule_fritz_thermo {
	unsigned known;		/* those above */
	int16_t  temp;		/* 0.1 degrees C, its offset included */
	uint8_t  target;	/* 0.5 degrees C, or ULE_FRITZ_T_OFF, _ON */
	uint8_t  lock;
	uint8_t  low;		/* battery */
	uint8_t  confirm;	/* it wants an answer to its state */
	uint8_t  battery;	/* percent (assumed: not a voltage) */
	uint8_t  fault;		/* of its valve drive, 0 none; known with lock */
	uint8_t  valve;		/* 0 closed, percent (assumed) */
	uint8_t  economy, comfort;	/* 0.5 degrees C */
	uint8_t  window;	/* open-window detection: sensitivity */
	uint8_t  window_min;	/* ... minutes (assumed) */
	uint32_t changed;	/* when the target was, as ule_fritz_local_s(); 0 not said */
};

/* 1 if r is a radiator controller's record, taken into t; else 0. */
int ule_fritz_thermo(struct ule_fritz_thermo *t, const struct ule_rec *r);

/* 1 if r is a firmware version; then *major and *minor. */
int ule_fritz_firmware(const struct ule_rec *r, uint8_t *major, uint8_t *minor);

/*
 * What a radiator controller answers to the query for its week plan: 1 and the
 * plan's checksum, 0 if it holds none (assumed). 0: r is no such answer, -1: it
 * is one, but too short [CR 7590AX/A-0042 §6].
 */
int ule_fritz_plan_sum(const struct ule_rec *r, uint16_t *sum);

/*
 * A radiator controller's week plan comes in two records. 1 or 2: r is that
 * part, *first its first day, *n how many, *days their bytes. 0: r is no plan,
 * also if it is one without data [CR 7590AX/A-0042 §5]. -1: a plan of another
 * layout.
 */
int ule_fritz_plan(const struct ule_rec *r, unsigned *first, unsigned *n,
		   const uint8_t **days);

/*
 * A day of it as text: "comfort 06:00, economy 22:00", which of the two is
 * which being assumed. Returns how many switching times it has.
 */
unsigned ule_fritz_plan_day(const uint8_t d[ULE_FRITZ_PLAN_DAY], char *buf,
			    size_t cap);

/* 1 if r is an interface version that names a radiator controller. */
int ule_fritz_is_radiator(const struct ule_rec *r);

/* Local time as the device counts it: seconds since 1970. 0: no valid date. */
uint32_t ule_fritz_local_s(const struct dect_time *now);

/*
 * Data that set the target, wanted at that time (ule_fritz_local_s()): without
 * it the device does not take it. With ULE_FRITZ_T_KEEP and 0: no change.
 */
void ule_fritz_target_set(uint8_t d[ULE_FRITZ_RTEMP_LEN], uint8_t target,
			  uint32_t at);

/* The base's interface version, as the stock base says it. */
void ule_fritz_version_set(uint8_t d[ULE_FRITZ_VERSION_LEN]);

/* Take what record r holds into v: the ULE_FRITZ_HAS_ bit, 0 if nothing. */
unsigned ule_fritz_read(struct ule_fritz_values *v, const struct ule_rec *r);

#endif
