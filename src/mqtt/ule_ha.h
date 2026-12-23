/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The ULE devices for Home Assistant (docs/home-assistant.md): dect-stubd's
 * control lines in, MQTT messages out, and commands the other way. No I/O and
 * no clock of its own; tested by tests/test_mqtt.c.
 */
#ifndef OPENDECTCELL_ULE_HA_H
#define OPENDECTCELL_ULE_HA_H

#include <stddef.h>
#include <stdint.h>

#define HA_DEV_MAX	32u
#define HA_BASE_MAX	17u		/* with the terminator */
#define HA_NAME_MAX	64u
#define HA_TOPIC_MAX	96u
#define HA_PAYLOAD_MAX	8192u
#define HA_CMD_MS	20000u		/* older, a command is dropped */
#define HA_BUSY_MS	25000u		/* longer than any job at dect-stubd */
#define HA_PLUG_SILENT_MS 300000u	/* a plug reports every 2 minutes */
#define HA_SLEEP_MIN	15u		/* of a thermostat that says none */
#define HA_CONTACT_SLEEP_MIN 30u	/* of a contact that says none */
#define HA_MODE_OFF	0		/* a command, below any target */
#define HA_MODE_HEAT	1
#define HA_TARGET_MIN	80		/* 0.1 degrees C */
#define HA_TARGET_MAX	280
#define HA_TARGET_STEP	5
#define HA_HEATING_FROM	5		/* %, unless set */
#define HA_BIRTH_TOPIC	"homeassistant/status"

/* Of an energy report, in the order of the topics' JSON. */
enum ha_value {
	HA_POWER,		/* 0.01 W */
	HA_CURRENT,		/* 0.1 mA */
	HA_VOLTAGE,		/* 1 mV */
	HA_ENERGY,		/* 1 Wh */
	HA_FACTOR,		/* 0.001 */
	HA_TEMP,		/* 0.1 degrees C */
	HA_BATTERY,		/* % */
	HA_OPEN,		/* 0, 1 */
	HA_SWITCH,		/* 0, 1 */
	HA_TARGET,		/* 0.1 degrees C */
	HA_WANTED,		/* 0.1 degrees C: a target that waits */
	HA_LOW,			/* 0, 1 */
	HA_LOCK,		/* 0, 1 */
	HA_VALVE,		/* %, 0 is closed */
	HA_FAULT,		/* of the valve drive, 0 none */
	/* of a ule-info line, up to HA_VALUES */
	HA_ECONOMY,		/* 0.1 degrees C */
	HA_COMFORT,		/* 0.1 degrees C */
	HA_WINDOW,		/* open-window detection: sensitivity */
	HA_WINDOW_MIN,		/* ... minutes */
	HA_STANDBY,		/* 0, 1 */
	HA_STANDBY_POWER,	/* 0.01 W */
	HA_STANDBY_S,		/* s */
	HA_LED,			/* 0, 1: the LEDs at a plug's keys */
	HA_VALUES
};

struct ha_dev {
	char     id[5];		/* the device number, four hex digits */
	/* settings */
	char     name[HA_NAME_MAX];
	char     dev_class[24];	/* of a contact: door, window, ... */
	int      read_only;	/* not to be switched or set */
	/* what dect-stubd says */
	int      present;
	int      plug, contact, thermostat;
	char     setting[12];	/* temperature, off, always on; "" not known */
	int      wanted_off;	/* what waits is "off" */
	char     order[12];	/* what became of the last target */
	unsigned sleep;		/* minutes between two reports, 0 not said */
	char     firmware[12];	/* "" not known */
	int      info;		/* a ule-info came, its ule line not yet */
	uint64_t since;		/* present since, our clock, ms */
	int      heard;
	uint64_t seen;		/* our clock, ms */
	unsigned known;		/* bit per ha_value */
	long long val[HA_VALUES];
	/* what the broker has */
	int      announced;
	int      online;	/* -1: not said yet */
	/* a command: wanted, on its way to dect-stubd, a job at the chip */
	int      want;		/* 1, 0, or a target or HA_MODE_*; -1 none */
	uint64_t want_until;
	int      sent;
	uint64_t sent_until;
	int      led_want;	/* 1, 0 for the LEDs; -1 none */
	uint64_t led_until;
	uint64_t busy_until;	/* wait for a ule-job line, but not for ever */
};

struct ha_ops {
	void *ctx;
	void (*publish)(void *ctx, const char *topic, const char *payload,
			int retain);
	void (*ctl)(void *ctx, const char *line);	/* to dect-stubd */
	void (*log)(void *ctx, const char *text);
};

struct ha {
	char base[HA_BASE_MAX];
	const char *version;
	int heating_from;	/* a valve this far open heats, % */
	struct ha_ops ops;
	struct ha_dev dev[HA_DEV_MAX];
	unsigned n;
	int mqtt;		/* connected */
	int ready;		/* dect-stubd has listed its devices */
	int asked;		/* the device whose command waits for ok, -1 */
	int asked_led;		/* and it is one for its LEDs */
	uint64_t now;		/* of the last call */
	uint64_t birth_at;	/* send all again then, 0: no */
	int64_t wall;		/* the wall clock at our clock's 0, s; 0: not set */
};

void ha_init(struct ha *h, const char *base, const char *version,
	     const struct ha_ops *ops);

/* The device with this id, made if it is new. NULL: no id, or no room. */
struct ha_dev *ha_dev(struct ha *h, const char *id);

/* A line from dect-stubd, without its newline. */
void ha_ctl_line(struct ha *h, const char *line, size_t len, uint64_t now);
void ha_ctl_down(struct ha *h);

/* Before the lines of the same moment: the wall clock, 0: not set. If it was set or moved, last_report is said again. */
void ha_clock(struct ha *h, uint64_t now, int64_t epoch);

void ha_mqtt_up(struct ha *h, uint64_t now);
void ha_mqtt_down(struct ha *h);
void ha_message(struct ha *h, const char *topic, const char *payload,
		size_t len, int retained, uint64_t now);

/* At least once a second. */
void ha_tick(struct ha *h, uint64_t now);

/* "<base>/status", for the last will and the good-bye. */
void ha_status_topic(const char *base, char *out, size_t cap);
/* The pattern of the command topics. */
void ha_set_pattern(const char *base, char *out, size_t cap);

#endif
