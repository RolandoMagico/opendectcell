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
	h->ops = *ops;
	h->asked = -1;
}

/* What dect-stubd said of it, and commands under way: forgotten. */
static void dev_clear(struct ha_dev *d)
{
	d->present = d->plug = d->contact = d->heard = 0;
	d->known = 0;
	d->announced = 0;
	d->online = d->want = d->sent = -1;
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

static void send_discovery(struct ha *h, struct ha_dev *d)
{
	static struct text t;
	const struct comp *list = d->plug ? plug_comps : contact_comps;
	const size_t n = d->plug ? sizeof(plug_comps) / sizeof(plug_comps[0]) :
			 sizeof(contact_comps) / sizeof(contact_comps[0]);
	struct comp main = { .name = NULL };
	char topic[HA_TOPIC_MAX], name[HA_NAME_MAX], more[HA_TOPIC_MAX + 64u];
	size_t i;

	t.len = 0;
	t.over = 0;
	snprintf(name, sizeof(name), "ULE %s %s", d->plug ? "plug" : "contact",
		 d->id);
	put(&t, "{\"device\":{\"identifiers\":[\"odc_%s_%s\"],\"name\":",
	    h->base, d->id);
	put_str(&t, d->name[0] ? d->name : name);
	put(&t, ",\"model\":\"DECT ULE %s\"},\"origin\":{\"name\":"
	    "\"openDECTcell\",\"sw_version\":", d->plug ? "plug" : "contact");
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
	put_comp(&t, h, d, &main, 1);
	for (i = 0; i < n; i++)
		put_comp(&t, h, d, &list[i], 0);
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

static void send_state(struct ha *h, struct ha_dev *d)
{
	static struct text t;
	const enum ha_value main = d->plug ? HA_SWITCH : HA_OPEN;
	const int64_t at = h->wall ? h->wall + (int64_t)(d->seen / 1000u) : 0;
	char topic[HA_TOPIC_MAX];

	t.len = 0;
	t.over = 0;
	put(&t, "{\"%s\":", d->plug ? "switch" : "open");
	if (d->known & BIT(main))
		put(&t, "\"%s\"", d->val[main] ? "ON" : "OFF");
	else
		put(&t, "null");
	if (d->plug) {
		put_val(&t, d, "power", HA_POWER, 2);
		put_val(&t, d, "current", HA_CURRENT, 4);
		put_val(&t, d, "voltage", HA_VOLTAGE, 3);
		put_val(&t, d, "power_factor", HA_FACTOR, 3);
		put_val(&t, d, "energy", HA_ENERGY, 3);
		put_val(&t, d, "temperature", HA_TEMP, 1);
	} else {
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

static void send_availability(struct ha *h, struct ha_dev *d, uint64_t now)
{
	/* a contact says nothing while nothing changes: no way to tell */
	const int online = d->contact ||
		(d->heard && now - d->seen < HA_PLUG_SILENT_MS);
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
	if (!h->mqtt || !h->ready || !d->present || (!d->plug && !d->contact))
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

		if (d->want < 0 || h->now < d->busy_until)
			continue;
		h->asked = (int)i;
		d->sent = d->want;
		d->sent_until = d->want_until;
		d->want = -1;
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
	if (!why || !strcmp(why, "waiting"))
		d->busy_until = h->now + HA_BUSY_MS;
	if (why && !strcmp(why, "waiting")) {
		/* its last job is still open; a newer command wins */
		if (d->want < 0) {
			d->want = d->sent;
			d->want_until = d->sent_until;
		}
	} else if (why) {
		say(h, "device %s not switched: %s", d->id, why);
		send_state(h, d);
	}
	d->sent = -1;
	pump(h);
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

static void ule_line(struct ha *h, const struct dect_ctl_msg *m, uint64_t now)
{
	struct ha_dev *d = ha_dev(h, dect_ctl_get(m, "id"));
	const char *kind = dect_ctl_get(m, "kind"), *sw;
	unsigned seen;

	if (!d)
		return;
	d->present = 1;
	d->plug = kind && !strcmp(kind, "plug");
	d->contact = kind && !strcmp(kind, "contact");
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
	} else if (!strcmp(m.verb, "ule-job")) {
		d = ha_dev(h, dect_ctl_get(&m, "id"));
		result = dect_ctl_get(&m, "result");
		if (!d || !result)
			return;
		/* retry: dect-stubd sends it again, unless a newer one comes */
		if (strcmp(result, "confirmed") && strcmp(result, "retry")) {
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
		   !strcmp(verb, "ule-switch")) {
		answered(h, NULL);
	} else if (!strcmp(m.verb, "error")) {
		result = dect_ctl_get(&m, "reason");
		if (verb && !strcmp(verb, "ule-switch"))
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
		if (h->ready && d->present && d->plug)
			send_availability(h, d, now);
	}
	pump(h);
}
