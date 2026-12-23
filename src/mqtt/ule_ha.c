// SPDX-License-Identifier: GPL-2.0-or-later
/* The ULE devices for Home Assistant: see ule_ha.h. */
#include "ule_ha.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dect_ctl.h"

#define BIT(v)	(1u << (v))

struct text {
	char   buf[HA_PAYLOAD_MAX];
	size_t len;
	int    over;
};

__attribute__((format(printf, 2, 3)))
static void put(struct text *t, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(t->buf + t->len, sizeof(t->buf) - t->len, fmt, ap);
	va_end(ap);
	if (n < 0 || (size_t)n >= sizeof(t->buf) - t->len)
		t->over = 1;
	else
		t->len += (size_t)n;
}

/* A JSON string; control characters become blanks. */
static void put_str(struct text *t, const char *s)
{
	put(t, "\"");
	for (; *s; s++) {
		if (*s == '"' || *s == '\\')
			put(t, "\\%c", *s);
		else if ((unsigned char)*s < 0x20u)
			put(t, " ");
		else
			put(t, "%c", *s);
	}
	put(t, "\"");
}

__attribute__((format(printf, 2, 3)))
static void say(struct ha *h, const char *fmt, ...)
{
	char b[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	h->ops.log(h->ops.ctx, b);
}

void ha_status_topic(const char *base, char *out, size_t cap)
{
	snprintf(out, cap, "opendectcell/%s/status", base);
}

void ha_set_pattern(const char *base, char *out, size_t cap)
{
	snprintf(out, cap, "opendectcell/%s/+/set", base);
}

static void publish(struct ha *h, const char *topic, const char *payload,
		    int retain)
{
	if (h->mqtt)
		h->ops.publish(h->ops.ctx, topic, payload, retain);
}

static void dev_topic(const struct ha *h, const struct ha_dev *d,
		      const char *what, char out[HA_TOPIC_MAX])
{
	snprintf(out, HA_TOPIC_MAX, "opendectcell/%s/%s/%s", h->base, d->id,
		 what);
}

static void config_topic(const struct ha *h, const struct ha_dev *d,
			 char out[HA_TOPIC_MAX])
{
	snprintf(out, HA_TOPIC_MAX, "homeassistant/device/odc_%s_%s/config",
		 h->base, d->id);
}

void ha_init(struct ha *h, const char *base, const char *version,
	     const struct ha_ops *ops)
{
	memset(h, 0, sizeof(*h));
	snprintf(h->base, sizeof(h->base), "%s", base);
	h->version = version;
	h->heating_from = HA_HEATING_FROM;
	h->ops = *ops;
	h->asked = -1;
}

/* What dect-stubd said of it, and commands under way: forgotten. */
static void dev_clear(struct ha_dev *d)
{
	d->present = d->plug = d->contact = d->thermostat = d->heard = 0;
	d->setting[0] = d->order[0] = d->firmware[0] = '\0';
	d->wanted_off = 0;
	d->sleep = 0;
	d->info = 0;
	d->known = 0;
	d->announced = 0;
	d->online = d->want = d->sent = d->led_want = -1;
	d->busy_until = 0;
}

struct ha_dev *ha_dev(struct ha *h, const char *id)
{
	struct ha_dev *d;
	unsigned i;

	if (!id || strlen(id) != 4u ||
	    strspn(id, "0123456789abcdef") != 4u)
		return NULL;
	for (i = 0; i < h->n; i++)
		if (!strcmp(h->dev[i].id, id))
			return &h->dev[i];
	if (h->n >= HA_DEV_MAX)
		return NULL;
	d = &h->dev[h->n++];
	memset(d, 0, sizeof(*d));
	memcpy(d->id, id, sizeof(d->id));
	dev_clear(d);
	return d;
}

/* ---- to the broker ---- */

/*
 * One component of a device: its key, the discovery options that are its own.
 * The key is also the value's name in the state JSON.
 */
struct comp {
	const char *key;
	const char *platform;
	const char *name;	/* NULL: the device's own name */
	const char *more;	/* more JSON, with a leading comma */
};

#define DIAG	",\"entity_category\":\"diagnostic\""
#define MEAS	",\"state_class\":\"measurement\""

static const struct comp plug_comps[] = {
	{ "power", "sensor", "Power",
	  ",\"device_class\":\"power\",\"unit_of_measurement\":\"W\"" MEAS },
	{ "current", "sensor", "Current",
	  ",\"device_class\":\"current\",\"unit_of_measurement\":\"A\"" MEAS },
	{ "voltage", "sensor", "Voltage",
	  ",\"device_class\":\"voltage\",\"unit_of_measurement\":\"V\"" MEAS },
	{ "power_factor", "sensor", "Power factor",
	  ",\"device_class\":\"power_factor\"" MEAS },
	/* assumed units (docs/ule-stub-mails.md §21), so diagnostic */
	{ "energy", "sensor", "Energy",
	  ",\"device_class\":\"energy\",\"unit_of_measurement\":\"kWh\","
	  "\"state_class\":\"total_increasing\"" DIAG },
	{ "temperature", "sensor", "Temperature",
	  ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\""
	  MEAS DIAG },
	{ "standby", "binary_sensor", "Standby switch-off", DIAG },
	{ "standby_power", "sensor", "Standby threshold",
	  ",\"device_class\":\"power\",\"unit_of_measurement\":\"W\"" DIAG },
	{ "standby_delay", "sensor", "Standby delay",
	  ",\"device_class\":\"duration\",\"unit_of_measurement\":\"s\"" DIAG },
	{ "last_report", "sensor", "Last report",
	  ",\"device_class\":\"timestamp\",\"enabled_by_default\":false" DIAG },
};

static const struct comp contact_comps[] = {
	{ "battery", "sensor", "Battery",
	  ",\"device_class\":\"battery\",\"unit_of_measurement\":\"%\""
	  MEAS DIAG },
	{ "last_report", "sensor", "Last report",
	  ",\"device_class\":\"timestamp\"" DIAG },
};

/* its main component is put_climate()'s */
static const struct comp thermo_comps[] = {
	{ "temperature", "sensor", "Temperature",
	  ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\""
	  MEAS },
	{ "wanted", "sensor", "Requested target",
	  ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\"" },
	{ "wanted_setting", "sensor", "Requested setting",
	  ",\"device_class\":\"enum\",\"options\":[\"none\","
	  "\"temperature\",\"off\"]" },
	{ "order", "sensor", "Target request",
	  ",\"device_class\":\"enum\",\"options\":[\"none\",\"waiting\","
	  "\"delivered\",\"taken\",\"failed\",\"expired\",\"replaced\"]" },
	{ "setting", "sensor", "Heating setting",
	  ",\"device_class\":\"enum\",\"options\":[\"temperature\",\"off\","
	  "\"always on\"]" },
	{ "battery", "sensor", "Battery",
	  ",\"device_class\":\"battery\",\"unit_of_measurement\":\"%\""
	  MEAS DIAG },
	{ "battery_low", "binary_sensor", "Battery low",
	  ",\"device_class\":\"battery\"" DIAG },
	{ "key_lock", "binary_sensor", "Keys locked", DIAG },
	{ "valve", "sensor", "Valve position",
	  ",\"unit_of_measurement\":\"%\",\"icon\":\"mdi:valve\"" MEAS },
	/* put_fault() */
	{ "valve_status", "sensor", "Valve status",
	  ",\"device_class\":\"enum\",\"options\":[\"ok\",\"cannot adapt\","
	  "\"valve travel too short\",\"valve does not move\","
	  "\"preparing for mounting\",\"ready for mounting\",\"adapting\","
	  "\"other\"]" DIAG },
	{ "economy", "sensor", "Economy temperature",
	  ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\""
	  DIAG },
	{ "comfort", "sensor", "Comfort temperature",
	  ",\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\""
	  DIAG },
	{ "window", "sensor", "Open window sensitivity", DIAG },
	{ "window_duration", "sensor", "Open window duration",
	  ",\"device_class\":\"duration\",\"unit_of_measurement\":\"min\""
	  DIAG },
	{ "last_report", "sensor", "Last report",
	  ",\"device_class\":\"timestamp\"" DIAG },
};

static const char *kind_name(const struct ha_dev *d)
{
	return d->plug ? "plug" : d->contact ? "contact" : "radiator control";
}

/*
 * No optimism, as there is a state topic: a mode or target that waits is not
 * shown as the device's. One topic for both commands, so that they stay in order.
 */
static void put_climate(struct text *t, const struct ha *h,
			const struct ha_dev *d)
{
	char topic[HA_TOPIC_MAX];

	dev_topic(h, d, "state", topic);
	put(t, "\"climate\":{\"platform\":\"climate\",\"unique_id\":"
	    "\"odc_%s_%s_climate\",\"name\":null,\"modes\":[\"off\",\"heat\"],"
	    "\"mode_state_topic\":\"%s\",\"mode_state_template\":"
	    "\"{{ value_json.mode }}\",\"action_topic\":\"%s\","
	    "\"action_template\":\"{{ value_json.action }}\","
	    "\"current_temperature_topic\":\"%s\","
	    "\"current_temperature_template\":"
	    "\"{{ value_json.temperature }}\",\"temperature_state_topic\":"
	    "\"%s\",\"temperature_state_template\":"
	    "\"{{ value_json.target }}\",\"temperature_unit\":\"C\","
	    "\"min_temp\":%d,\"max_temp\":%d,\"temp_step\":0.5,"
	    "\"precision\":0.1", h->base, d->id, topic, topic, topic, topic,
	    HA_TARGET_MIN / 10, HA_TARGET_MAX / 10);
	if (!d->read_only) {
		dev_topic(h, d, "set", topic);
		put(t, ",\"temperature_command_topic\":\"%s\","
		    "\"mode_command_topic\":\"%s\"", topic, topic);
	}
	put(t, "}");
}

static void put_comp(struct text *t, const struct ha *h,
		     const struct ha_dev *d, const struct comp *c, int first)
{
	put(t, "%s\"%s\":{\"platform\":\"%s\",\"unique_id\":\"odc_%s_%s_%s\","
	    "\"value_template\":\"{{ value_json.%s }}\",\"name\":",
	    first ? "" : ",", c->key, c->platform, h->base, d->id, c->key,
	    c->key);
	if (c->name)
		put_str(t, c->name);
	else
		put(t, "null");
	put(t, "%s}", c->more);
}

/*
 * The LEDs at a plug's keys, on the same topic as its switch, so that the
 * broker's access lists stay as they are. Unavailable while their state is not
 * known, so it needs a list of its own, in place of the device's.
 */
static void put_led(struct text *t, const struct ha *h, const struct ha_dev *d)
{
	const char *b = h->base, *id = d->id;

	put(t, ",\"led\":{\"platform\":\"switch\",\"unique_id\":"
	    "\"odc_%s_%s_led\",\"name\":\"LED\",\"icon\":\"mdi:led-on\","
	    "\"entity_category\":\"config\",\"optimistic\":false,"
	    "\"value_template\":\"{{ value_json.led }}\","
	    "\"state_on\":\"ON\",\"state_off\":\"OFF\","
	    "\"payload_on\":\"led on\",\"payload_off\":\"led off\","
	    "\"command_topic\":\"opendectcell/%s/%s/set\","
	    "\"availability\":[{\"topic\":\"opendectcell/%s/status\"},"
	    "{\"topic\":\"opendectcell/%s/%s/availability\"},"
	    "{\"topic\":\"opendectcell/%s/%s/state\",\"value_template\":"
	    "\"{{ 'online' if value_json.led in ['ON', 'OFF'] else 'offline' "
	    "}}\"}]}", b, id, b, id, b, b, id, b, id);
}

static void send_discovery(struct ha *h, struct ha_dev *d)
{
	static struct text t;
	const struct comp *list = d->plug ? plug_comps :
				  d->contact ? contact_comps : thermo_comps;
	const size_t n = d->plug ? sizeof(plug_comps) / sizeof(plug_comps[0]) :
			 d->contact ? sizeof(contact_comps) /
				      sizeof(contact_comps[0]) :
			 sizeof(thermo_comps) / sizeof(thermo_comps[0]);
	struct comp main = { .name = NULL };
	char topic[HA_TOPIC_MAX], name[HA_NAME_MAX], more[HA_TOPIC_MAX + 64u];
	size_t i;

	t.len = 0;
	t.over = 0;
	snprintf(name, sizeof(name), "ULE %s %s", kind_name(d), d->id);
	put(&t, "{\"device\":{\"identifiers\":[\"odc_%s_%s\"],\"name\":",
	    h->base, d->id);
	put_str(&t, d->name[0] ? d->name : name);
	put(&t, ",\"model\":\"DECT ULE %s\"", kind_name(d));
	if (d->firmware[0]) {
		put(&t, ",\"sw_version\":");
		put_str(&t, d->firmware);
	}
	put(&t, "},\"origin\":{\"name\":\"openDECTcell\",\"sw_version\":");
	put_str(&t, h->version);
	put(&t, "},\"availability_mode\":\"all\",\"availability\":["
	    "{\"topic\":\"opendectcell/%s/status\"},"
	    "{\"topic\":\"opendectcell/%s/%s/availability\"}],"
	    "\"state_topic\":\"opendectcell/%s/%s/state\",\"components\":{",
	    h->base, h->base, d->id, h->base, d->id);
	if (d->contact) {
		main.key = "open";
		main.platform = "binary_sensor";
		snprintf(more, sizeof(more), ",\"device_class\":\"%s\"",
			 d->dev_class[0] ? d->dev_class : "opening");
	} else if (d->read_only) {
		main.key = "switch";
		main.platform = "binary_sensor";
		snprintf(more, sizeof(more), ",\"device_class\":\"power\"");
	} else {
		main.key = "switch";
		main.platform = "switch";
		snprintf(more, sizeof(more), ",\"device_class\":\"outlet\","
			 "\"optimistic\":false,\"command_topic\":"
			 "\"opendectcell/%s/%s/set\"", h->base, d->id);
	}
	main.more = more;
	if (d->thermostat)
		put_climate(&t, h, d);
	else
		put_comp(&t, h, d, &main, 1);
	for (i = 0; i < n; i++)
		put_comp(&t, h, d, &list[i], 0);
	if (d->plug)
		put_led(&t, h, d);
	put(&t, "}}");
	if (t.over) {
		say(h, "device %s: its description is too long, not sent",
		    d->id);
		return;
	}
	config_topic(h, d, topic);
	publish(h, topic, t.buf, 0);
}

/* "name":value with digits behind the point, or null if it is not known. */
static void put_val(struct text *t, const struct ha_dev *d, const char *name,
		    enum ha_value v, unsigned digits)
{
	long long x = d->val[v], div = 1;
	unsigned i;

	put(t, ",\"%s\":", name);
	if (!(d->known & BIT(v))) {
		put(t, "null");
		return;
	}
	for (i = 0; i < digits; i++)
		div *= 10;
	if (x < 0) {
		put(t, "-");
		x = -x;
	}
	put(t, "%lld", x / div);
	if (digits)
		put(t, ".%0*lld", (int)digits, x % div);
}

/* The date of day n since 1970-01-01, 2000 to 2099. */
static void put_time(struct text *t, int64_t epoch)
{
	static const uint8_t len[12] = { 31, 28, 31, 30, 31, 30,
					 31, 31, 30, 31, 30, 31 };
	const unsigned sec = (unsigned)(epoch % 86400);
	unsigned day = (unsigned)(epoch / 86400) - 10957u, y = 0, m = 0, n;

	while (day >= (n = y % 4u ? 365u : 366u)) {
		day -= n;
		y++;
	}
	while (day >= (n = len[m] + (m == 1u && y % 4u == 0u ? 1u : 0u))) {
		day -= n;
		m++;
	}
	put(t, "\"20%02u-%02u-%02uT%02u:%02u:%02u+00:00\"", y, m + 1u,
	    day + 1u, sec / 3600u, sec / 60u % 60u, sec % 60u);
}

static void put_onoff(struct text *t, const struct ha_dev *d, const char *name,
		      enum ha_value v)
{
	put(t, ",\"%s\":%s", name, !(d->known & BIT(v)) ? "null" :
	    d->val[v] ? "\"ON\"" : "\"OFF\"");
}

/* The state of the valve drive [CR 7590AX/A-0039 §2]. */
static void put_fault(struct text *t, const struct ha_dev *d)
{
	static const char *const name[] = {
		"ok", "cannot adapt", "valve travel too short",
		"valve does not move", "preparing for mounting",
		"ready for mounting", "adapting",
	};
	const long long v = d->val[HA_FAULT];

	put(t, ",\"valve_status\":");
	if (!(d->known & BIT(HA_FAULT)))
		put(t, "null");
	else
		put_str(t, v >= 0 && v < (long long)(sizeof(name) /
			   sizeof(name[0])) ? name[v] : "other");
}

/*
 * Home Assistant takes a null for "not known", not for "as before". A valve
 * may stay open by a few percent while the room cools down
 * [CR 7590AX/A-0041 §1].
 */
static const char *action(const struct ha *h, const struct ha_dev *d)
{
	if (!strcmp(d->setting, "off"))
		return "\"off\"";
	if (!(d->known & BIT(HA_VALVE)))
		return "null";
	return d->val[HA_VALVE] >= h->heating_from ? "\"heating\"" :
						     "\"idle\"";
}

static void put_thermo(struct text *t, const struct ha *h,
		       const struct ha_dev *d)
{
	const char *mode = !d->setting[0] ? "null" :
			   !strcmp(d->setting, "off") ? "\"off\"" : "\"heat\"";

	put(t, "{\"mode\":%s,\"action\":%s", mode, action(h, d));
	put_val(t, d, "target", HA_TARGET, 1);
	put_val(t, d, "temperature", HA_TEMP, 1);
	put_val(t, d, "wanted", HA_WANTED, 1);
	put(t, ",\"wanted_setting\":\"%s\",\"order\":", d->wanted_off ? "off" :
	    d->known & BIT(HA_WANTED) ? "temperature" : "none");
	put_str(t, d->order[0] ? d->order : "none");
	put(t, ",\"setting\":");
	if (d->setting[0])
		put_str(t, d->setting);
	else
		put(t, "null");
	put_val(t, d, "battery", HA_BATTERY, 0);
	put_onoff(t, d, "battery_low", HA_LOW);
	put_onoff(t, d, "key_lock", HA_LOCK);
	put_val(t, d, "valve", HA_VALVE, 0);
	put_fault(t, d);
	put_val(t, d, "economy", HA_ECONOMY, 1);
	put_val(t, d, "comfort", HA_COMFORT, 1);
	put_val(t, d, "window", HA_WINDOW, 0);
	put_val(t, d, "window_duration", HA_WINDOW_MIN, 0);
}

static void send_state(struct ha *h, struct ha_dev *d)
{
	static struct text t;
	const enum ha_value main = d->plug ? HA_SWITCH : HA_OPEN;
	const int64_t at = h->wall ? h->wall + (int64_t)(d->seen / 1000u) : 0;
	char topic[HA_TOPIC_MAX];

	t.len = 0;
	t.over = 0;
	if (d->thermostat)
		put_thermo(&t, h, d);
	else
		put(&t, "{\"%s\":%s", d->plug ? "switch" : "open",
		    !(d->known & BIT(main)) ? "null" :
		    d->val[main] ? "\"ON\"" : "\"OFF\"");
	if (d->plug) {
		put_val(&t, d, "power", HA_POWER, 2);
		put_val(&t, d, "current", HA_CURRENT, 4);
		put_val(&t, d, "voltage", HA_VOLTAGE, 3);
		put_val(&t, d, "power_factor", HA_FACTOR, 3);
		put_val(&t, d, "energy", HA_ENERGY, 3);
		put_val(&t, d, "temperature", HA_TEMP, 1);
		put_onoff(&t, d, "standby", HA_STANDBY);
		put_val(&t, d, "standby_power", HA_STANDBY_POWER, 2);
		put_val(&t, d, "standby_delay", HA_STANDBY_S, 0);
		put_onoff(&t, d, "led", HA_LED);
	} else if (d->contact) {
		put_val(&t, d, "battery", HA_BATTERY, 0);
	}
	put(&t, ",\"last_report\":");
	/* 2000 to 2099: what put_time() can say */
	if (d->heard && at >= 946684800 && at < 4102444800LL)
		put_time(&t, at);
	else
		put(&t, "null");
	put(&t, "}");
	dev_topic(h, d, "state", topic);
	if (!t.over)
		publish(h, topic, t.buf, 1);
}

/* Silent so long, a device is gone: one that sleeps may miss two reports. */
static uint64_t silent_ms(const struct ha_dev *d)
{
	const unsigned sleep = d->sleep ? d->sleep :
			       d->contact ? HA_CONTACT_SLEEP_MIN : HA_SLEEP_MIN;

	return d->plug ? HA_PLUG_SILENT_MS :
	       60000u * (3u * (uint64_t)sleep + 5u);
}

static void send_availability(struct ha *h, struct ha_dev *d, uint64_t now)
{
	/*
	 * A contact not heard yet is unknown (docs/home-assistant.md §10, decision 3),
	 * and gone when it should have reported long since.
	 */
	const int online = (d->heard || d->contact) &&
		now - (d->heard ? d->seen : d->since) < silent_ms(d);
	char topic[HA_TOPIC_MAX];

	if (!h->mqtt || online == d->online)
		return;
	if (d->online >= 0 || !online)
		say(h, "device %s is %s", d->id, online ? "back" :
		    "not heard, offline");
	d->online = online;
	dev_topic(h, d, "availability", topic);
	publish(h, topic, online ? "online" : "offline", 1);
}

/* All of device d that the broker does not have yet, and its state. */
static void send_dev(struct ha *h, struct ha_dev *d, uint64_t now)
{
	if (!h->mqtt || !h->ready || !d->present || (!d->plug && !d->contact && !d->thermostat))
		return;
	if (!d->announced) {
		send_discovery(h, d);
		d->announced = 1;
	}
	send_state(h, d);
	send_availability(h, d, now);
}

static void send_status(struct ha *h, int online)
{
	char topic[HA_TOPIC_MAX];

	ha_status_topic(h->base, topic, sizeof(topic));
	publish(h, topic, online ? "online" : "offline", 1);
}

static void send_all(struct ha *h, uint64_t now)
{
	unsigned i;

	h->birth_at = 0;
	for (i = 0; i < h->n; i++) {
		h->dev[i].announced = 0;
		h->dev[i].online = -1;
		send_dev(h, &h->dev[i], now);
	}
	send_status(h, h->ready);
}

/* ---- commands ---- */

/* One command at a time: dect-stubd's answer does not name the device. */
static void pump(struct ha *h)
{
	char line[64];
	unsigned i;

	for (i = 0; i < h->n && h->ready && h->asked < 0; i++) {
		struct ha_dev *d = &h->dev[i];

		if (d->want < 0 || h->now < d->busy_until) {
			/* dect-stubd keeps it until it can be sent */
			if (d->led_want < 0)
				continue;
			h->asked = (int)i;
			h->asked_led = 1;
			snprintf(line, sizeof(line), "ule-led id=%s state=%s",
				 d->id, d->led_want ? "on" : "off");
			d->led_want = -1;
			h->ops.ctl(h->ops.ctx, line);
			break;
		}
		h->asked = (int)i;
		h->asked_led = 0;
		d->sent = d->want;
		d->sent_until = d->want_until;
		d->want = -1;
		if (d->thermostat && d->sent < HA_TARGET_MIN)
			snprintf(line, sizeof(line), "ule-target id=%s mode=%s",
				 d->id, d->sent == HA_MODE_OFF ? "off" : "heat");
		else if (d->thermostat)
			snprintf(line, sizeof(line), "ule-target id=%s temp=%d",
				 d->id, d->sent);
		else
			snprintf(line, sizeof(line), "ule-switch id=%s state=%s",
				 d->id, d->sent ? "on" : "off");
		h->ops.ctl(h->ops.ctx, line);
	}
}

/* dect-stubd's answer to the command of h->asked; why NULL: it took it. */
static void answered(struct ha *h, const char *why)
{
	struct ha_dev *d;

	if (h->asked < 0)
		return;
	d = &h->dev[h->asked];
	h->asked = -1;
	if (h->asked_led) {
		h->asked_led = 0;
		if (why) {
			say(h, "device %s: its LEDs not set: %s", d->id, why);
			send_state(h, d);
		}
		pump(h);
		return;
	}
	/* dect-stubd keeps a target, and takes a newer one at any time */
	if (!d->thermostat && (!why || !strcmp(why, "waiting")))
		d->busy_until = h->now + HA_BUSY_MS;
	if (why && !strcmp(why, "waiting")) {
		/* its last job is still open; a newer command wins */
		if (d->want < 0) {
			d->want = d->sent;
			d->want_until = d->sent_until;
		}
	} else if (why) {
		say(h, "device %s not %s: %s", d->id,
		    d->thermostat ? "set" : "switched", why);
		send_state(h, d);
	}
	d->sent = -1;
	pump(h);
}

/* "19.5" in 0.1 degrees C, -1 if it is no target the device may have. */
static int target_of(const char *p, size_t len)
{
	size_t i = 0;
	int v = 0;

	while (i < len && i < 2u && p[i] >= '0' && p[i] <= '9')
		v = 10 * v + p[i++] - '0';
	if (!i)
		return -1;
	v *= 10;
	if (i < len) {
		if (p[i++] != '.' || i == len || p[i] < '0' || p[i] > '9')
			return -1;
		v += p[i++] - '0';
		while (i < len && p[i] == '0')
			i++;
	}
	return i == len && v >= HA_TARGET_MIN && v <= HA_TARGET_MAX &&
	       v % HA_TARGET_STEP == 0 ? v : -1;
}

/* A target or a mode for a thermostat, from the broker. */
static void set_target(struct ha *h, struct ha_dev *d, const char *payload,
		       size_t len, int retained, uint64_t now)
{
	const int v = len == 3u && !memcmp(payload, "off", 3) ? HA_MODE_OFF :
		      len == 4u && !memcmp(payload, "heat", 4) ? HA_MODE_HEAT :
		      target_of(payload, len);

	if (retained || v < 0 || d->read_only || !h->ready) {
		say(h, "a target for device %s ignored: %s", d->id,
		    retained ? "it is a retained one" : v < 0 ?
		    "not off, heat, or 8 to 28 in steps of 0.5" : !h->ready ?
		    "the base is not ready" : "not to be set");
		return;
	}
	if (v < HA_TARGET_MIN)
		say(h, "device %s: mode %s", d->id,
		    v == HA_MODE_OFF ? "off" : "heat");
	else
		say(h, "device %s: target %d.%d C", d->id, v / 10, v % 10);
	/* a target not sent yet switches it on by itself */
	if (v == HA_MODE_HEAT && d->want >= HA_TARGET_MIN)
		return;
	d->want = v;
	d->want_until = now + HA_CMD_MS;
	pump(h);
}

/* A command for a plug's LEDs, from the broker: 1, or 0 if it is none. */
static int set_led(struct ha *h, struct ha_dev *d, const char *payload,
		   size_t len, int retained, uint64_t now)
{
	const int on = len == 6u && !memcmp(payload, "led on", 6) ? 1 :
		       len == 7u && !memcmp(payload, "led off", 7) ? 0 : -1;

	if (on < 0 || !d->plug)
		return 0;
	/* read_only is about the load */
	if (retained || !h->ready) {
		say(h, "a command for the LEDs of device %s ignored: %s", d->id,
		    retained ? "it is a retained one" :
		    "the base is not ready");
		return 1;
	}
	say(h, "device %s: LED %s", d->id, on ? "on" : "off");
	d->led_want = on;
	d->led_until = now + HA_CMD_MS;
	pump(h);
	return 1;
}

void ha_message(struct ha *h, const char *topic, const char *payload,
		size_t len, int retained, uint64_t now)
{
	char want[HA_TOPIC_MAX];
	unsigned i;

	h->now = now;
	if (!strcmp(topic, HA_BIRTH_TOPIC)) {
		/* retained: said before we came; we have sent all by then */
		if (!retained && len == 6u && !memcmp(payload, "online", 6))
			h->birth_at = now + 1u + now % 5000u;
		return;
	}
	for (i = 0; i < h->n; i++) {
		struct ha_dev *d = &h->dev[i];
		int on;

		dev_topic(h, d, "set", want);
		if (strcmp(topic, want))
			continue;
		if (d->thermostat) {
			set_target(h, d, payload, len, retained, now);
			return;
		}
		if (set_led(h, d, payload, len, retained, now))
			return;
		on = len == 2u && !memcmp(payload, "ON", 2) ? 1 :
		     len == 3u && !memcmp(payload, "OFF", 3) ? 0 : -1;
		if (retained || on < 0 || !d->plug || d->read_only ||
		    !h->ready) {
			say(h, "a command for device %s ignored: %s", d->id,
			    retained ? "it is a retained one" : on < 0 ?
			    "neither ON nor OFF" : !h->ready ?
			    "the base is not ready" : "not to be switched");
			return;
		}
		say(h, "device %s: switch %s", d->id, on ? "on" : "off");
		d->want = on;
		d->want_until = now + HA_CMD_MS;
		pump(h);
		return;
	}
}

/* ---- from dect-stubd ---- */

static void take(struct ha_dev *d, const struct dect_ctl_msg *m,
		 const char *key, enum ha_value v)
{
	const char *s = dect_ctl_get(m, key);
	char *end;
	long long x;

	d->known &= ~BIT(v);
	if (!s || !*s)
		return;
	x = strtoll(s, &end, 10);
	if (*end)
		return;
	d->val[v] = x;
	d->known |= BIT(v);
}

/* The firmware is part of a device's description: a new one is sent again. */
static void set_firmware(struct ha_dev *d, const char *s)
{
	if (strlen(s) >= sizeof(d->firmware))
		s = "";
	if (!strcmp(d->firmware, s))
		return;
	snprintf(d->firmware, sizeof(d->firmware), "%s", s);
	d->announced = 0;
}

/* What seldom changes. The ule line right after it sends all. */
static void info_line(struct ha *h, const struct dect_ctl_msg *m)
{
	struct ha_dev *d = ha_dev(h, dect_ctl_get(m, "id"));
	const char *s = dect_ctl_get(m, "firmware");

	if (!d)
		return;
	d->info = 1;
	take(d, m, "economy", HA_ECONOMY);
	take(d, m, "comfort", HA_COMFORT);
	take(d, m, "window", HA_WINDOW);
	take(d, m, "window_min", HA_WINDOW_MIN);
	take(d, m, "standby", HA_STANDBY);
	/* the numbers of an entry that is no active rule are for LuCI */
	s = dect_ctl_get(m, "standby");
	if (s && !strcmp(s, "1")) {
		take(d, m, "standby_power", HA_STANDBY_POWER);
		take(d, m, "standby_s", HA_STANDBY_S);
	} else {
		d->known &= ~(BIT(HA_STANDBY_POWER) | BIT(HA_STANDBY_S));
	}
	s = dect_ctl_get(m, "led");
	d->known &= ~BIT(HA_LED);
	if (s && (!strcmp(s, "on") || !strcmp(s, "off"))) {
		d->val[HA_LED] = !strcmp(s, "on");
		d->known |= BIT(HA_LED);
	}
	s = dect_ctl_get(m, "firmware");
	set_firmware(d, s ? s : "");
}

static void ule_line(struct ha *h, const struct dect_ctl_msg *m, uint64_t now)
{
	struct ha_dev *d = ha_dev(h, dect_ctl_get(m, "id"));
	const char *kind = dect_ctl_get(m, "kind"), *sw, *s;
	unsigned seen;

	if (!d)
		return;
	/* without a ule-info before it nothing of that is known */
	if (!d->info) {
		d->known &= BIT(HA_ECONOMY) - 1u;
		set_firmware(d, "");
	}
	d->info = 0;
	if (!d->present)
		d->since = now;
	d->present = 1;
	d->plug = kind && !strcmp(kind, "plug");
	d->contact = kind && !strcmp(kind, "contact");
	d->thermostat = kind && !strcmp(kind, "thermostat");
	d->heard = !dect_ctl_get_uint(m, "seen", 0, 0xFFFFFFFFu, &seen);
	if (d->heard)
		d->seen = now - 1000u * (uint64_t)seen;
	take(d, m, "power", HA_POWER);
	take(d, m, "current", HA_CURRENT);
	take(d, m, "voltage", HA_VOLTAGE);
	take(d, m, "energy", HA_ENERGY);
	take(d, m, "factor", HA_FACTOR);
	take(d, m, "temp", HA_TEMP);
	take(d, m, "battery", HA_BATTERY);
	take(d, m, "open", HA_OPEN);
	take(d, m, "target", HA_TARGET);
	take(d, m, "wanted", HA_WANTED);
	s = dect_ctl_get(m, "wanted");
	d->wanted_off = s && !strcmp(s, "off");
	take(d, m, "low", HA_LOW);
	take(d, m, "lock", HA_LOCK);
	take(d, m, "valve", HA_VALVE);
	take(d, m, "fault", HA_FAULT);
	s = dect_ctl_get(m, "target");
	snprintf(d->setting, sizeof(d->setting), "%s", !s ? "" :
		 !strcmp(s, "off") ? "off" : !strcmp(s, "on") ? "always on" :
		 "temperature");
	/* only what the description names */
	s = dect_ctl_get(m, "order");
	snprintf(d->order, sizeof(d->order), "%s", s &&
		 (!strcmp(s, "waiting") || !strcmp(s, "delivered") ||
		  !strcmp(s, "taken") || !strcmp(s, "failed") ||
		  !strcmp(s, "expired") || !strcmp(s, "replaced")) ? s : "");
	if (dect_ctl_get_uint(m, "sleep", 1, 1440, &d->sleep))
		d->sleep = 0;
	/* 0 V: just plugged in, it has not measured yet [CR 7590AX/A-0028] */
	if (!(d->known & BIT(HA_VOLTAGE)) || !d->val[HA_VOLTAGE])
		d->known &= ~(BIT(HA_POWER) | BIT(HA_CURRENT) |
			      BIT(HA_VOLTAGE) | BIT(HA_FACTOR));
	sw = dect_ctl_get(m, "switch");
	d->known &= ~BIT(HA_SWITCH);
	if (sw && (!strcmp(sw, "on") || !strcmp(sw, "off"))) {
		d->val[HA_SWITCH] = !strcmp(sw, "on");
		d->known |= BIT(HA_SWITCH);
	}
	send_dev(h, d, now);
}

/* A removed device: gone from Home Assistant, nothing left at the broker. */
static void gone(struct ha *h, struct ha_dev *d)
{
	char topic[HA_TOPIC_MAX];

	config_topic(h, d, topic);
	publish(h, topic, "", 1);
	dev_topic(h, d, "state", topic);
	publish(h, topic, "", 1);
	dev_topic(h, d, "availability", topic);
	publish(h, topic, "", 1);
	say(h, "device %s was removed", d->id);
	dev_clear(d);
}

void ha_clock(struct ha *h, uint64_t now, int64_t epoch)
{
	const int64_t wall = epoch ? epoch - (int64_t)(now / 1000u) : 0;
	const int64_t d = wall - h->wall;
	unsigned i;

	/* both count seconds: 2 s of play */
	if (!wall == !h->wall && d >= -2 && d <= 2)
		return;
	h->wall = wall;
	if (!h->mqtt || !h->ready)
		return;
	for (i = 0; i < h->n; i++)
		if (h->dev[i].announced && h->dev[i].heard)
			send_state(h, &h->dev[i]);
}

void ha_ctl_line(struct ha *h, const char *line, size_t len, uint64_t now)
{
	const char *verb, *result;
	struct dect_ctl_msg m;
	struct ha_dev *d;

	h->now = now;
	if (dect_ctl_parse(line, len, &m))
		return;
	verb = dect_ctl_get(&m, "verb");
	if (!strcmp(m.verb, "ule")) {
		ule_line(h, &m, now);
	} else if (!strcmp(m.verb, "ule-info")) {
		info_line(h, &m);
	} else if (!strcmp(m.verb, "ule-job")) {
		d = ha_dev(h, dect_ctl_get(&m, "id"));
		result = dect_ctl_get(&m, "result");
		if (!d || !result)
			return;
		/* retry: dect-stubd sends it again, unless a newer one comes */
		if (strcmp(result, "confirmed") && strcmp(result, "retry") &&
		    strcmp(result, "delivered")) {
			say(h, "device %s: a job %s", d->id, result);
			send_dev(h, d, now);
		}
		d->busy_until = 0;
		pump(h);
	} else if (!strcmp(m.verb, "ule-gone")) {
		d = ha_dev(h, dect_ctl_get(&m, "id"));
		if (d)
			gone(h, d);
	} else if (!strcmp(m.verb, "ok") && verb &&
		   !strcmp(verb, "ule-watch")) {
		h->ready = 1;
		say(h, "dect-stubd is there");
		send_all(h, now);
	} else if (!strcmp(m.verb, "ok") && verb &&
		   (!strcmp(verb, "ule-switch") || !strcmp(verb, "ule-led") ||
		    !strcmp(verb, "ule-target"))) {
		answered(h, NULL);
	} else if (!strcmp(m.verb, "error")) {
		result = dect_ctl_get(&m, "reason");
		if (verb && (!strcmp(verb, "ule-switch") ||
			     !strcmp(verb, "ule-led") ||
			     !strcmp(verb, "ule-target")))
			answered(h, result ? result : "?");
		else
			say(h, "dect-stubd refuses %s: %s", verb ? verb : "us",
			    result ? result : "?");
	}
}

void ha_ctl_down(struct ha *h)
{
	char topic[HA_TOPIC_MAX];
	unsigned i;

	if (h->ready) {
		say(h, "dect-stubd is gone");
		send_status(h, 0);
	}
	for (i = 0; i < h->n; i++) {
		struct ha_dev *d = &h->dev[i];

		/* it may be removed before dect-stubd comes back */
		if (h->ready && d->online == 1) {
			dev_topic(h, d, "availability", topic);
			publish(h, topic, "offline", 1);
		}
		dev_clear(d);
	}
	h->ready = 0;
	h->asked = -1;
}

void ha_mqtt_up(struct ha *h, uint64_t now)
{
	h->mqtt = 1;
	send_all(h, now);
}

void ha_mqtt_down(struct ha *h)
{
	h->mqtt = 0;
	h->birth_at = 0;
}

void ha_tick(struct ha *h, uint64_t now)
{
	unsigned i;

	h->now = now;
	if (h->birth_at && now >= h->birth_at)
		send_all(h, now);
	for (i = 0; i < h->n; i++) {
		struct ha_dev *d = &h->dev[i];

		if (d->want >= 0 && now >= d->want_until) {
			d->want = -1;
			say(h, "device %s: a command dropped, too late",
			    d->id);
			send_dev(h, d, now);
		}
		if (d->led_want >= 0 && now >= d->led_until) {
			d->led_want = -1;
			say(h, "device %s: a command for its LEDs dropped, "
			    "too late", d->id);
		}
		if (h->ready && d->present &&
		    (d->plug || d->contact || d->thermostat))
			send_availability(h, d, now);
	}
	pump(h);
}
