/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * dect-mqtt's translation (src/mqtt/ule_ha.c) and its settings, without a
 * broker: what goes out is noted in out[] and compared.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "mqtt_conf.h"
#include "ule_ha.h"

#define T0	1000000u
#define EPOCH	1782122400	/* 2026-06-22 10:00:00 UTC */

static struct ha h;
static char out[64][HA_PAYLOAD_MAX + 128];
static unsigned n_out;

static void add(const char *a, const char *b, const char *c)
{
	if (n_out < 64u)
		snprintf(out[n_out++], sizeof(out[0]), "%s%s%s", a, b, c);
}

static void t_publish(void *ctx, const char *topic, const char *payload,
		      int retain)
{
	char head[HA_TOPIC_MAX + 8];

	(void)ctx;
	snprintf(head, sizeof(head), "%s %s ", retain ? "R" : "-", topic);
	add(head, payload, "");
}

static void t_ctl(void *ctx, const char *line)
{
	(void)ctx;
	add("ctl ", line, "");
}

static void t_log(void *ctx, const char *text)
{
	(void)ctx;
	(void)text;
}

/* s is w, in which each '*' stands for any text. */
static int like(const char *w, const char *s)
{
	for (; *w != '*'; w++, s++)
		if (*w != *s)
			return 0;
		else if (!*w)
			return 1;
	do {
		if (like(w + 1, s))
			return 1;
	} while (*s++);
	return 0;
}

/* The next output is w. */
static unsigned at;

static void expect_(const char *w, int line)
{
	const char *got = at < n_out ? out[at] : "(nothing)";

	at++;
	check_count++;
	if (!like(w, got)) {
		check_failures++;
		fprintf(stderr, "test_mqtt.c:%d:\n  want %s\n  got  %s\n",
			line, w, got);
	}
}
#define EXPECT(w)	expect_(w, __LINE__)
#define EXPECT_END()	do { CHECK_EQ(n_out, at); n_out = at = 0; } while (0)

static void ctl(const char *line, uint64_t now)
{
	h.wall = EPOCH - (int64_t)(now / 1000u);
	ha_ctl_line(&h, line, strlen(line), now);
}

static void msg(const char *topic, const char *payload, int retained,
		uint64_t now)
{
	ha_message(&h, topic, payload, strlen(payload), retained, now);
}

#define SET	"opendectcell/ab12/0012/set"
#define PLUG	"ule device=2 id=0012 kind=plug seen=0 switch=off power=464 " \
		"current=381 voltage=231058 energy=854306 factor=532 temp=230"
#define CONTACT	"ule device=1 id=0011 kind=contact seen=40 open=1 battery=100"

static void start(void)
{
	const struct ha_ops ops = { NULL, t_publish, t_ctl, t_log };

	n_out = at = 0;
	ha_init(&h, "ab12", "1.2", &ops);
	snprintf(ha_dev(&h, "0011")->name, HA_NAME_MAX, "Door \"A\"\\");
	snprintf(ha_dev(&h, "0011")->dev_class, 24, "door");
}

static void test_values(void)
{
	start();
	/* before dect-stubd has listed its devices the base is offline */
	ha_mqtt_up(&h, T0);
	EXPECT("R opendectcell/ab12/status offline");
	EXPECT_END();
	ctl("hello api=165 lines=1 hs=1", T0);
	ctl("hs hs=1 state=registered name=X", T0);
	ctl(CONTACT, T0);
	ctl("ule device=2 id=0012 kind=plug", T0);
	ctl("ule device=3 id=0013", T0);	/* its kind is not known */
	EXPECT_END();
	ctl("ok verb=ule-watch devices=3", T0);
	EXPECT("- homeassistant/device/odc_ab12_0011/config {\"device\":{"
	       "\"identifiers\":[\"odc_ab12_0011\"],\"name\":"
	       "\"Door \\\"A\\\"\\\\\",\"model\":\"DECT ULE contact\"},"
	       "\"origin\":{\"name\":\"openDECTcell\",\"sw_version\":\"1.2\"},"
	       "\"availability_mode\":\"all\",\"availability\":["
	       "{\"topic\":\"opendectcell/ab12/status\"},"
	       "{\"topic\":\"opendectcell/ab12/0011/availability\"}],"
	       "\"state_topic\":\"opendectcell/ab12/0011/state\","
	       "\"components\":{\"open\":{\"platform\":\"binary_sensor\","
	       "\"unique_id\":\"odc_ab12_0011_open\",\"value_template\":"
	       "\"{{ value_json.open }}\",\"name\":null,\"device_class\":"
	       "\"door\"},\"battery\":*");
	EXPECT("R opendectcell/ab12/0011/state {\"open\":\"ON\",\"battery\":100,"
	       "\"last_report\":\"2026-06-22T09:59:20+00:00\"}");
	EXPECT("R opendectcell/ab12/0011/availability online");
	EXPECT("- homeassistant/device/odc_ab12_0012/config *");
	CHECK(strstr(out[at - 1u], "\"name\":\"ULE plug 0012\"") != NULL);
	CHECK(strstr(out[at - 1u], "\"platform\":\"switch\"") != NULL);
	CHECK(strstr(out[at - 1u], "\"command_topic\":\"" SET "\"") != NULL);
	/* nothing known after a start: unknown, and not there */
	EXPECT("R opendectcell/ab12/0012/state {\"switch\":null,\"power\":null,"
	       "\"current\":null,\"voltage\":null,\"power_factor\":null,"
	       "\"energy\":null,\"temperature\":null,\"standby\":null,\"standby_power\":null,"
	       "\"standby_delay\":null,\"led\":null,"
	       "\"last_report\":null}");
	EXPECT("R opendectcell/ab12/0012/availability offline");
	EXPECT("R opendectcell/ab12/status online");
	EXPECT_END();

	ctl(PLUG, T0);
	EXPECT("R opendectcell/ab12/0012/state {\"switch\":\"OFF\",\"power\":4.64,"
	       "\"current\":0.0381,\"voltage\":231.058,\"power_factor\":0.532,"
	       "\"energy\":854.306,\"temperature\":23.0,"
	       "\"standby\":null,\"standby_power\":null,"
	       "\"standby_delay\":null,\"led\":null,"
	       "\"last_report\":\"2026-06-22T10:00:00+00:00\"}");
	EXPECT("R opendectcell/ab12/0012/availability online");
	EXPECT_END();
	/* just plugged in: 0 V is no reading; below 0 degrees; a leap day */
	{
		static const char l[] = "ule device=2 id=0012 kind=plug seen=0 "
			"switch=on power=0 current=0 voltage=0 energy=5 "
			"factor=0 temp=-7";

		h.wall = 1835481599 - (int64_t)(T0 / 1000u);
		ha_ctl_line(&h, l, sizeof(l) - 1u, T0);
	}
	EXPECT("R opendectcell/ab12/0012/state {\"switch\":\"ON\",\"power\":null,"
	       "\"current\":null,\"voltage\":null,\"power_factor\":null,"
	       "\"energy\":0.005,\"temperature\":-0.7,"
	       "\"standby\":null,\"standby_power\":null,"
	       "\"standby_delay\":null,\"led\":null,"
	       "\"last_report\":\"2028-02-29T23:59:59+00:00\"}");
	EXPECT_END();

	/* its standby rule: a line of its own, sent with the next ule line */
	ctl("ule-info id=0012 standby=1 standby_power=200 standby_s=1800", T0);
	EXPECT_END();
	ctl(PLUG, T0);
	EXPECT("R opendectcell/ab12/0012/state *\"standby\":\"ON\","
	       "\"standby_power\":2.00,\"standby_delay\":1800,*");
	ctl("ule-info id=0012 standby=0", T0);
	ctl(PLUG, T0);
	EXPECT("R opendectcell/ab12/0012/state *\"standby\":\"OFF\","
	       "\"standby_power\":null,\"standby_delay\":null,*");
	/* an entry that is no active rule, and what LuCI did about it */
	ctl("ule-info id=0012 standby=0 standby_power=500 standby_s=0 "
	    "standby_clear=failed", T0);
	ctl(PLUG, T0);
	EXPECT("R opendectcell/ab12/0012/state *\"standby\":\"OFF\","
	       "\"standby_power\":null,\"standby_delay\":null,*");
	ctl(PLUG, T0);			/* no longer known */
	EXPECT("R opendectcell/ab12/0012/state *\"standby\":null,*");
	EXPECT_END();

	/* silent for 5 minutes: offline once; the contact stays */
	ha_tick(&h, T0 + 299999u);
	EXPECT_END();
	ha_tick(&h, T0 + 300000u);
	ha_tick(&h, T0 + 301000u);
	EXPECT("R opendectcell/ab12/0012/availability offline");
	EXPECT_END();
	ctl(PLUG, T0 + 400000u);
	EXPECT("R opendectcell/ab12/0012/state *");
	EXPECT("R opendectcell/ab12/0012/availability online");
	EXPECT_END();

	/* Home Assistant starts: all again, within 5 s; not for an old birth */
	msg("homeassistant/status", "online", 1, T0 + 400000u);
	msg("homeassistant/status", "offline", 0, T0 + 400000u);
	ha_tick(&h, T0 + 406000u);
	EXPECT_END();
	msg("homeassistant/status", "online", 0, T0 + 410000u);
	ha_tick(&h, T0 + 415100u);
	CHECK_EQ(n_out, 7);
	n_out = at = 0;

	/* removed: nothing of it stays */
	ctl("ule-gone id=0012", T0 + 420000u);
	EXPECT("R homeassistant/device/odc_ab12_0012/config ");
	EXPECT("R opendectcell/ab12/0012/state ");
	EXPECT("R opendectcell/ab12/0012/availability ");
	EXPECT_END();

	/* dect-stubd goes and comes back, now without knowing the door */
	ha_ctl_down(&h);
	EXPECT("R opendectcell/ab12/status offline");
	EXPECT("R opendectcell/ab12/0011/availability offline");
	EXPECT_END();
	ctl("ule device=1 id=0011 kind=contact", T0 + 430000u);
	ctl("ok verb=ule-watch devices=1", T0 + 430000u);
	EXPECT("- homeassistant/device/odc_ab12_0011/config *");
	EXPECT("R opendectcell/ab12/0011/state {\"open\":null,\"battery\":null,"
	       "\"last_report\":null}");
	EXPECT("R opendectcell/ab12/0011/availability online");
	EXPECT("R opendectcell/ab12/status online");
	EXPECT_END();

	/* without the broker nothing is sent; all comes after it is back */
	ha_mqtt_down(&h);
	ctl(CONTACT, T0 + 440000u);
	EXPECT_END();
	ha_mqtt_up(&h, T0 + 450000u);
	CHECK_EQ(n_out, 4);
}

/* A contact: gone after three times its sleep time and 5 minutes. */
static void test_contact(void)
{
	start();
	ha_mqtt_up(&h, T0);
	/* not heard since the start: not known, not closed; then gone */
	ctl("ule device=1 id=0011 kind=contact", T0);
	n_out = at = 0;
	ctl("ok verb=ule-watch devices=1", T0 + 1000u);
	EXPECT("- homeassistant/device/odc_ab12_0011/config *");
	EXPECT("R opendectcell/ab12/0011/state {\"open\":null,*");
	EXPECT("R opendectcell/ab12/0011/availability online");
	EXPECT("R opendectcell/ab12/status online");
	ctl("ule device=1 id=0011 kind=contact", T0 + 60000u);
	EXPECT("R opendectcell/ab12/0011/state {\"open\":null,*");
	ha_tick(&h, T0 + 5699999u);
	EXPECT_END();
	ha_tick(&h, T0 + 5700000u);
	ha_tick(&h, T0 + 5701000u);
	EXPECT("R opendectcell/ab12/0011/availability offline");
	EXPECT_END();

	/* back; 30 minutes unless it says another sleep time */
	ctl("ule device=1 id=0011 kind=contact seen=0 open=0", T0 + 6000000u);
	EXPECT("R opendectcell/ab12/0011/state {\"open\":\"OFF\",*");
	EXPECT("R opendectcell/ab12/0011/availability online");
	ha_tick(&h, T0 + 6000000u + 5699999u);
	EXPECT_END();
	ctl("ule device=1 id=0011 kind=contact seen=0 open=0 sleep=10",
	    T0 + 12000000u);
	EXPECT("R opendectcell/ab12/0011/state *");
	ha_tick(&h, T0 + 12000000u + 2099999u);
	EXPECT_END();
	ha_tick(&h, T0 + 12000000u + 2100000u);
	EXPECT("R opendectcell/ab12/0011/availability offline");
	EXPECT_END();
	/* dect-mqtt starts anew: it goes by when dect-stubd heard it last */
	start();
	ha_mqtt_up(&h, T0 + 20000000u);
	ctl("ule device=1 id=0011 kind=contact seen=6000 open=0 sleep=30",
	    T0 + 20000000u);
	n_out = at = 0;
	ctl("ok verb=ule-watch devices=1", T0 + 20000000u);
	EXPECT("- homeassistant/device/odc_ab12_0011/config *");
	EXPECT("R opendectcell/ab12/0011/state *");
	EXPECT("R opendectcell/ab12/0011/availability offline");
	EXPECT("R opendectcell/ab12/status online");
	EXPECT_END();
}

static void test_switch(void)
{
	start();
	ha_mqtt_up(&h, T0);
	ctl(PLUG, T0);
	msg(SET, "ON", 0, T0);			/* not ready yet */
	ctl("ok verb=ule-watch devices=1", T0);
	n_out = at = 0;

	msg(SET, "ON", 1, T0);			/* retained */
	msg(SET, "on", 0, T0);
	msg(SET, "", 0, T0);
	msg("opendectcell/ab12/0011/set", "ON", 0, T0);	/* the contact */
	msg("opendectcell/ab12/0099/set", "ON", 0, T0);
	EXPECT_END();

	msg(SET, "ON", 0, T0);
	EXPECT("ctl ule-switch id=0012 state=on");
	/* while that is under way, only the last one counts */
	msg(SET, "OFF", 0, T0);
	msg(SET, "ON", 0, T0);
	msg(SET, "OFF", 0, T0);
	EXPECT_END();
	ctl("ok verb=ule-switch job=1", T0);
	EXPECT_END();
	ctl("ule-job id=0012 job=1 result=confirmed", T0 + 900u);
	EXPECT("ctl ule-switch id=0012 state=off");
	EXPECT_END();
	/* dect-stubd still has a job: again after that one's end */
	ctl("error verb=ule-switch reason=waiting", T0 + 900u);
	EXPECT_END();
	ctl("ule-job id=0012 job=2 result=confirmed", T0 + 5000u);
	EXPECT("ctl ule-switch id=0012 state=off");
	ctl("ok verb=ule-switch job=3", T0 + 5000u);
	EXPECT_END();
	/* a failed job: the state is said again */
	ctl("ule-job id=0012 job=3 result=expired", T0 + 25000u);
	EXPECT("R opendectcell/ab12/0012/state {\"switch\":\"OFF\"*");
	EXPECT_END();

	/* given back: dect-stubd repeats it, nothing to say; a newer one goes */
	msg(SET, "ON", 0, T0 + 26000u);
	EXPECT("ctl ule-switch id=0012 state=on");
	ctl("ok verb=ule-switch job=4", T0 + 26000u);
	ctl("ule-job id=0012 job=4 result=retry", T0 + 26100u);
	EXPECT_END();
	msg(SET, "OFF", 0, T0 + 26200u);
	EXPECT("ctl ule-switch id=0012 state=off");
	ctl("ok verb=ule-switch job=5", T0 + 26200u);
	ctl("ule-job id=0012 job=5 result=confirmed", T0 + 26300u);
	EXPECT_END();

	/* never late: a waiting command is dropped after 20 s */
	msg(SET, "ON", 0, T0 + 30000u);
	EXPECT("ctl ule-switch id=0012 state=on");
	ctl("error verb=ule-switch reason=waiting", T0 + 30000u);
	ha_tick(&h, T0 + 49999u);
	EXPECT_END();
	ha_tick(&h, T0 + 50000u);
	EXPECT("R opendectcell/ab12/0012/state *");
	ctl("ule-job id=0012 job=4 result=confirmed", T0 + 50001u);
	EXPECT_END();

	/* the clock is moved: the reports' dates with it, and only then */
	ha_clock(&h, T0 + 56000u, EPOCH + 56 - 50 + 1);
	EXPECT_END();
	ha_clock(&h, T0 + 57000u, EPOCH + 3000);
	EXPECT("R opendectcell/ab12/0012/state *");
	EXPECT_END();

	/* refused: not tried again */
	msg(SET, "ON", 0, T0 + 60000u);
	EXPECT("ctl ule-switch id=0012 state=on");
	ctl("error verb=ule-switch reason=no-key", T0 + 60000u);
	EXPECT("R opendectcell/ab12/0012/state *");
	ha_tick(&h, T0 + 61000u);
	EXPECT_END();

	/* a job whose end never comes blocks for 25 s only */
	msg(SET, "ON", 0, T0 + 70000u);
	EXPECT("ctl ule-switch id=0012 state=on");
	ctl("ok verb=ule-switch job=5", T0 + 70000u);
	msg(SET, "OFF", 0, T0 + 80000u);
	EXPECT_END();
	ha_tick(&h, T0 + 95000u);
	EXPECT("ctl ule-switch id=0012 state=off");
	EXPECT_END();

	/* dect-stubd restarts: the command is not carried out afterwards */
	ha_ctl_down(&h);
	n_out = at = 0;
	ctl(PLUG, T0 + 96000u);
	ctl("ok verb=ule-watch devices=1", T0 + 96000u);
	ha_tick(&h, T0 + 97000u);
	CHECK_EQ(n_out, 4);
	n_out = at = 0;

	/* a plug that is only shown */
	ha_dev(&h, "0012")->read_only = 1;
	msg(SET, "ON", 0, T0 + 98000u);
	EXPECT_END();
	ha_mqtt_up(&h, T0 + 98000u);
	EXPECT("- homeassistant/device/odc_ab12_0012/config *");
	CHECK(strstr(out[0], "\"switch\":{\"platform\":\"binary_sensor\"") != NULL);
	CHECK(strstr(out[0], "outlet") == NULL);
	/* but its LEDs can be set */
	CHECK(strstr(out[0], "\"led\":{\"platform\":\"switch\"") != NULL);
	n_out = at = 0;
	msg(SET, "led off", 0, T0 + 98000u);
	EXPECT("ctl ule-led id=0012 state=off");
}

#define LSTATE	"R opendectcell/ab12/0012/state "

/* The LEDs at a socket's keys [CR 7590AX/A-0047]. */
static void test_led(void)
{
	start();
	ha_mqtt_up(&h, T0);
	ctl(PLUG, T0);
	msg(SET, "led on", 0, T0);		/* not ready yet */
	ctl("ok verb=ule-watch devices=1", T0);
	/* its own availability: that of the device, and that it is known */
	CHECK(strstr(out[1], "\"led\":{\"platform\":\"switch\",\"unique_id\":\"odc_ab12_0012_led\"") != NULL);
	CHECK(strstr(out[1], "\"entity_category\":\"config\",\"optimistic\":false") != NULL);
	CHECK(strstr(out[1], "\"payload_off\":\"led off\",\"command_topic\":\"" SET "\"") != NULL);
	CHECK(strstr(out[1], "\"availability\":[{\"topic\":\"opendectcell/ab12/status\"},"
		     "{\"topic\":\"opendectcell/ab12/0012/availability\"},"
		     "{\"topic\":\"opendectcell/ab12/0012/state\",\"value_template\":") != NULL);
	n_out = at = 0;

	msg(SET, "led on", 1, T0);		/* retained */
	msg(SET, "LED on", 0, T0);
	msg(SET, "led", 0, T0);
	msg("opendectcell/ab12/0011/set", "led on", 0, T0);
	EXPECT_END();

	/* shown is what dect-stubd says, not what was ordered */
	msg(SET, "led off", 0, T0);
	EXPECT("ctl ule-led id=0012 state=off");
	ctl("ule-info id=0012 led=on led_order=waiting", T0);
	ctl(PLUG, T0);
	EXPECT(LSTATE "*\"led\":\"ON\",*");
	ctl("ok verb=ule-led queued=1", T0);
	ctl("ule-info id=0012 led=off led_order=done", T0);
	ctl(PLUG, T0);
	EXPECT(LSTATE "*\"led\":\"OFF\",*");
	ctl("ule-info id=0012 standby=0", T0);
	ctl(PLUG, T0);
	EXPECT(LSTATE "*\"led\":null,*");
	EXPECT_END();

	/* the LEDs, and the load right behind: refused, then sent again */
	msg(SET, "led on", 0, T0);
	msg(SET, "ON", 0, T0);
	EXPECT("ctl ule-led id=0012 state=on");
	ctl("ok verb=ule-led queued=1", T0);
	EXPECT("ctl ule-switch id=0012 state=on");
	ctl("error verb=ule-switch reason=waiting", T0);
	EXPECT_END();
	ctl("ule-job id=0012 job=1 result=delivered", T0 + 2000u);
	EXPECT("ctl ule-switch id=0012 state=on");
	ctl("ok verb=ule-switch job=2", T0 + 2000u);
	/* the load, and the LEDs right behind: not held back, the last counts */
	msg(SET, "OFF", 0, T0 + 2000u);
	msg(SET, "led off", 0, T0 + 2000u);
	EXPECT("ctl ule-led id=0012 state=off");
	msg(SET, "led on", 0, T0 + 2000u);
	msg(SET, "led off", 0, T0 + 2000u);
	msg(SET, "led on", 0, T0 + 2000u);
	ctl("ok verb=ule-led queued=1", T0 + 2000u);
	EXPECT("ctl ule-led id=0012 state=on");
	ctl("ok verb=ule-led queued=1", T0 + 2000u);
	EXPECT_END();
	ctl("ule-job id=0012 job=2 result=confirmed", T0 + 3000u);
	EXPECT("ctl ule-switch id=0012 state=off");
	ctl("ok verb=ule-switch job=3", T0 + 3000u);

	/* refused: said, and not tried again */
	msg(SET, "led off", 0, T0 + 4000u);
	EXPECT("ctl ule-led id=0012 state=off");
	/* the next one waits for that answer, but not longer than 20 s */
	msg(SET, "led on", 0, T0 + 4000u);
	ha_tick(&h, T0 + 24000u);
	ctl("error verb=ule-led reason=not-ready", T0 + 24000u);
	EXPECT(LSTATE "*");
	EXPECT_END();

	/* dect-stubd restarts: nothing from before is carried out */
	msg(SET, "led off", 0, T0 + 30000u);
	msg(SET, "led on", 0, T0 + 30000u);
	EXPECT("ctl ule-led id=0012 state=off");
	ha_ctl_down(&h);
	n_out = at = 0;
	ctl(PLUG, T0 + 31000u);
	ctl("ok verb=ule-watch devices=1", T0 + 31000u);
	ha_tick(&h, T0 + 32000u);
	CHECK_EQ(n_out, 4);
}

#define TSET	"opendectcell/ab12/0010/set"
#define THERMO	"ule device=1 id=0010 kind=thermostat seen=0 temp=225 " \
		"target=180 battery=70 low=0 lock=1 sleep=15"
#define TSTATE	"R opendectcell/ab12/0010/state "

static void test_thermo(void)
{
	static const char *const bad[] = { "7.5", "28.5", "20.3", "20.25", "", "20.",
		".5", "of", "off ", "Heat", "auto", "OFF", "ON", "020.0", "-20", "2e1", "20 " };
	unsigned i;

	start();
	ha_mqtt_up(&h, T0);
	ctl(THERMO, T0);
	n_out = at = 0;
	ctl("ok verb=ule-watch devices=1", T0);
	EXPECT("- homeassistant/device/odc_ab12_0010/config *");
	CHECK(strstr(out[0], "\"platform\":\"climate\"") != NULL);
	CHECK(strstr(out[0], "\"min_temp\":8,\"max_temp\":28,\"temp_step\":0.5") != NULL);
	CHECK(strstr(out[0], "\"temperature_command_topic\":\"" TSET "\"") != NULL);
	CHECK(strstr(out[0], "\"action_topic\":\"opendectcell/ab12/0010/state\"") != NULL);
	/* on the same topic, and nothing is taken for granted */
	CHECK(strstr(out[0], "\"mode_command_topic\":\"" TSET "\"") != NULL);
	CHECK(strstr(out[0], "\"modes\":[\"off\",\"heat\"]") != NULL);
	CHECK(strstr(out[0], "optimistic") == NULL);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":null,"
	       "\"target\":18.0,\"temperature\":22.5,"
	       "\"wanted\":null,\"wanted_setting\":\"none\",\"order\":\"none\",\"setting\":\"temperature\","
	       "\"battery\":70,\"battery_low\":\"OFF\",\"key_lock\":\"ON\","
	       "\"valve\":null,\"valve_status\":null,"
	       "\"economy\":null,\"comfort\":null,\"window\":null,"
	       "\"window_duration\":null,\"last_report\":\"2026-06-22T10:00:00+00:00\"}");
	EXPECT("R opendectcell/ab12/0010/availability online");
	EXPECT("R opendectcell/ab12/status online");
	EXPECT_END();

	msg(TSET, "19.0", 1, T0);		/* retained */
	msg(TSET, "off", 1, T0);
	msg(TSET, "heat", 1, T0);
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		msg(TSET, bad[i], 0, T0);
	EXPECT_END();

	/* the target stays the device's until it has taken the new one */
	msg(TSET, "19.0", 0, T0);
	EXPECT("ctl ule-target id=0010 temp=190");
	msg(TSET, "20", 0, T0);
	msg(TSET, "21.50", 0, T0);
	EXPECT_END();
	ctl("ok verb=ule-target queued=1", T0);
	/* no wait for the first: dect-stubd puts the newer one in its place */
	EXPECT("ctl ule-target id=0010 temp=215");
	ctl("ok verb=ule-target queued=1", T0);
	EXPECT_END();
	ctl(THERMO " order=waiting wanted=215", T0 + 1000u);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":null,"
	       "\"target\":18.0,\"temperature\":22.5,"
	       "\"wanted\":21.5,\"wanted_setting\":\"temperature\",\"order\":\"waiting\",*");
	EXPECT_END();
	/* minutes later still no failure, nothing sent again */
	ha_tick(&h, T0 + 900000u);
	EXPECT_END();
	ctl("ule-job id=0010 job=5 result=delivered", T0 + 960000u);
	EXPECT_END();
	ctl("ule device=1 id=0010 kind=thermostat seen=0 temp=220 target=215 "
	    "battery=70 low=1 lock=0 sleep=15 order=taken", T0 + 961000u);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":null,"
	       "\"target\":21.5,\"temperature\":22.0,"
	       "\"wanted\":null,\"wanted_setting\":\"none\",\"order\":\"taken\",\"setting\":\"temperature\","
	       "\"battery\":70,\"battery_low\":\"ON\",\"key_lock\":\"OFF\",*");
	EXPECT_END();

	/* off, always on, and a word we do not know */
	ctl("ule device=1 id=0010 kind=thermostat seen=0 target=off sleep=15 "
	    "order=else", T0 + 962000u);
	EXPECT(TSTATE "{\"mode\":\"off\",\"action\":\"off\","
	       "\"target\":null,\"temperature\":null,"
	       "\"wanted\":null,\"wanted_setting\":\"none\",\"order\":\"none\",\"setting\":\"off\",*");
	ctl("ule device=1 id=0010 kind=thermostat seen=0 target=on sleep=15",
	    T0 + 963000u);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":null,"
	       "\"target\":null,\"temperature\":null,"
	       "\"wanted\":null,\"wanted_setting\":\"none\",\"order\":\"none\",\"setting\":\"always on\",*");
	EXPECT_END();

	/* the valve: open, closed, not known, and the state of its drive */
	ctl(THERMO " valve=57 fault=0", T0 + 963000u);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":\"heating\",*"
	       "\"valve\":57,\"valve_status\":\"ok\",*");
	ctl(THERMO " valve=0 fault=5", T0 + 963000u);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":\"idle\",*"
	       "\"valve\":0,\"valve_status\":\"ready for mounting\",*");
	ctl(THERMO " fault=7", T0 + 963000u);
	EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":null,*"
	       "\"valve\":null,\"valve_status\":\"other\",*");
	ctl("ule device=1 id=0010 kind=thermostat seen=0 target=off valve=57 "
	    "sleep=15", T0 + 963000u);
	EXPECT(TSTATE "{\"mode\":\"off\",\"action\":\"off\",*");
	EXPECT_END();

	/* it heats from 5 % on, or from what is set */
	{
		static const struct { int from, valve; const char *is; } v[] = {
			{ 5, 0, "idle" }, { 5, 4, "idle" }, { 5, 5, "heating" },
			{ 5, 100, "heating" }, { 1, 0, "idle" },
			{ 1, 1, "heating" }, { 100, 99, "idle" },
			{ 100, 100, "heating" },
		};
		char line[256], want[256];

		CHECK_EQ(h.heating_from, 5);
		for (i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
			h.heating_from = v[i].from;
			snprintf(line, sizeof(line), "%s valve=%d fault=0",
				 THERMO, v[i].valve);
			snprintf(want, sizeof(want), TSTATE "{\"mode\":"
				 "\"heat\",\"action\":\"%s\",*\"valve\":%d,*",
				 v[i].is, v[i].valve);
			ctl(line, T0 + 963000u);
			EXPECT(want);
		}
		h.heating_from = 1;
		ctl(THERMO, T0 + 963000u);
		EXPECT(TSTATE "{\"mode\":\"heat\",\"action\":null,*");
		ctl("ule device=1 id=0010 kind=thermostat seen=0 target=off "
		    "valve=100 sleep=15", T0 + 963000u);
		EXPECT(TSTATE "{\"mode\":\"off\",\"action\":\"off\",*");
		h.heating_from = HA_HEATING_FROM;
	}
	EXPECT_END();

	/* what seldom changes; its firmware is in the description */
	ctl("ule-info id=0010 economy=160 comfort=210 window=8 window_min=10",
	    T0 + 963000u);
	EXPECT_END();
	ctl(THERMO, T0 + 963000u);
	EXPECT(TSTATE "*\"economy\":16.0,\"comfort\":21.0,\"window\":8,"
	       "\"window_duration\":10,*");
	EXPECT_END();
	ctl("ule-info id=0010 comfort=210 firmware=5.35", T0 + 963000u);
	ctl(THERMO, T0 + 963000u);
	EXPECT("- homeassistant/device/odc_ab12_0010/config *\"model\":"
	       "\"DECT ULE radiator control\",\"sw_version\":\"5.35\"},*");
	EXPECT(TSTATE "*\"economy\":null,\"comfort\":21.0,\"window\":null,*");
	ctl("ule-info id=0010 firmware=5.35", T0 + 963000u);
	ctl(THERMO, T0 + 963000u);
	EXPECT(TSTATE "*");
	EXPECT_END();

	/* gone after three times its sleep time and 5 minutes */
	ha_tick(&h, T0 + 963000u + 2999999u);
	EXPECT_END();
	ha_tick(&h, T0 + 963000u + 3000000u);
	EXPECT("R opendectcell/ab12/0010/availability offline");
	EXPECT_END();
	ctl("ule-info id=0010 firmware=5.35", T0 + 5000000u);
	ctl("ule device=1 id=0010 kind=thermostat seen=0 sleep=30",
	    T0 + 5000000u);
	EXPECT(TSTATE "{\"mode\":null,\"action\":null,"
	       "\"target\":null,*");
	EXPECT("R opendectcell/ab12/0010/availability online");
	ha_tick(&h, T0 + 5000000u + 5699999u);
	EXPECT_END();

	/* refused: said once, the state again */
	msg(TSET, "8", 0, T0 + 10700000u);
	EXPECT("ctl ule-target id=0010 temp=80");
	ctl("error verb=ule-target reason=no-clock", T0 + 10700000u);
	EXPECT(TSTATE "*");
	ha_tick(&h, T0 + 10700000u);
	EXPECT("R opendectcell/ab12/0010/availability offline");
	EXPECT_END();

	/* only shown */
	ha_dev(&h, "0010")->read_only = 1;
	msg(TSET, "20", 0, T0 + 10800000u);
	msg(TSET, "off", 0, T0 + 10800000u);
	msg(TSET, "heat", 0, T0 + 10800000u);
	EXPECT_END();
	ha_mqtt_up(&h, T0 + 10800000u);
	CHECK(strstr(out[0], "command_topic") == NULL);
}

#define TOK	"ok verb=ule-target queued=1"

/* Off, and on again [CR 7590AX/A-0045]. */
static void test_mode(void)
{
	start();
	ha_mqtt_up(&h, T0);
	ctl(THERMO, T0);
	ctl("ok verb=ule-watch devices=1", T0);
	n_out = at = 0;

	/* "off" waits: seen, but not as the mode */
	msg(TSET, "off", 0, T0);
	EXPECT("ctl ule-target id=0010 mode=off");
	ctl(TOK, T0);
	ctl(THERMO " order=waiting wanted=off", T0);
	EXPECT(TSTATE "{\"mode\":\"heat\",*\"target\":18.0,*\"wanted\":null,"
	       "\"wanted_setting\":\"off\",\"order\":\"waiting\",*");
	EXPECT_END();

	/* the automation: "heat", then three targets within the same moment */
	msg(TSET, "heat", 0, T0);
	EXPECT("ctl ule-target id=0010 mode=heat");
	msg(TSET, "19", 0, T0);
	msg(TSET, "20", 0, T0);
	msg(TSET, "21", 0, T0);
	EXPECT_END();
	ctl(TOK, T0);
	EXPECT("ctl ule-target id=0010 temp=210");
	/* "off" right behind them is the last word */
	msg(TSET, "off", 0, T0);
	ctl(TOK, T0);
	EXPECT("ctl ule-target id=0010 mode=off");
	ctl(TOK, T0);
	EXPECT_END();

	/* a target first, "heat" behind it: the target stays */
	msg(TSET, "19", 0, T0);
	EXPECT("ctl ule-target id=0010 temp=190");
	msg(TSET, "20.5", 0, T0);
	msg(TSET, "heat", 0, T0);
	ctl(TOK, T0);
	EXPECT("ctl ule-target id=0010 temp=205");
	ctl(TOK, T0);
	EXPECT_END();

	/* "heat" takes the place of an "off" that has not gone out */
	msg(TSET, "19", 0, T0);
	EXPECT("ctl ule-target id=0010 temp=190");
	msg(TSET, "off", 0, T0);
	msg(TSET, "heat", 0, T0);
	ctl(TOK, T0);
	EXPECT("ctl ule-target id=0010 mode=heat");
	ctl("ok verb=ule-target queued=0", T0);
	EXPECT_END();

	/* no target to go back to: the state again, nothing is repeated */
	msg(TSET, "heat", 0, T0);
	EXPECT("ctl ule-target id=0010 mode=heat");
	ctl("error verb=ule-target reason=no-target", T0);
	EXPECT(TSTATE "{\"mode\":\"heat\",*");
	ha_tick(&h, T0 + 1000u);
	EXPECT_END();
}

static int load(struct mqtt_conf *c, const char *text, char *err, size_t cap)
{
	static const char path[] = BUILD_DIR "/test_mqtt.conf";
	FILE *f = fopen(path, "w");
	int r;

	CHECK(f != NULL);
	if (!f)
		return -2;
	fputs(text, f);
	fclose(f);
	r = mqtt_conf_load(c, path, err, cap);
	(void)unlink(path);
	return r;
}

static void test_conf(void)
{
	static struct mqtt_conf c;
	char err[320] = "";

	CHECK_EQ(load(&c, "host broker.example\nuser u\npassword p w#\"\\ \n"
		      "base 00ff\ntls 1\nca_file /etc/x.pem\nport 8883\n"
		      "device 0011\nname The door\nclass door\n"
		      "device 0012\nreadonly 1\n", err, sizeof(err)), 0);
	CHECK(!strcmp(c.password, "p w#\"\\ "));
	CHECK_EQ(c.port, 8883);
	CHECK_EQ(c.tls, 1);
	CHECK_EQ(c.n, 2);
	CHECK(!strcmp(c.dev[0].name, "The door"));
	CHECK(!strcmp(c.dev[0].dev_class, "door"));
	CHECK_EQ(c.dev[0].read_only, 0);
	CHECK_EQ(c.dev[1].read_only, 1);
	CHECK_EQ(load(&c, "host b\nbase 1\n", err, sizeof(err)), 0);
	CHECK_EQ(c.port, 1883);
	CHECK_EQ(c.heating_from, 5);
	CHECK_EQ(load(&c, "host b\nbase 1\nheating_from 100\n", err,
		      sizeof(err)), 0);
	CHECK_EQ(c.heating_from, 100);
	CHECK_EQ(load(&c, "host b\nbase 1\nheating_from 0\n", err,
		      sizeof(err)), -1);
	CHECK_EQ(load(&c, "host b\nbase 1\nheating_from 101\n", err,
		      sizeof(err)), -1);

	CHECK_EQ(load(&c, "base 1\n", err, sizeof(err)), -1);
	CHECK(strstr(err, "host") != NULL);
	CHECK_EQ(load(&c, "host b\n", err, sizeof(err)), -1);
	CHECK(strstr(err, "base") != NULL);
	CHECK_EQ(load(&c, "host b\nbase 1\npassword secret\n", err,
		      sizeof(err)), -1);
	CHECK(strstr(err, "secret") == NULL);
	/* a line that is none, a value never in the message */
	CHECK_EQ(load(&c, "host b\nsecret\nbase 1\n", err, sizeof(err)), -1);
	CHECK(strstr(err, "secret") == NULL && strstr(err, "line 2") != NULL);
	CHECK_EQ(load(&c, "host b\nbase 1/#\n", err, sizeof(err)), -1);
	CHECK_EQ(load(&c, "host b\nbase 1\nport 0\n", err, sizeof(err)), -1);
	CHECK_EQ(load(&c, "host b\nbase 1\nname x\n", err, sizeof(err)), -1);
	CHECK_EQ(load(&c, "host b\nbase 1\ndevice 12\n", err, sizeof(err)), -1);
	CHECK_EQ(load(&c, "host b\nbase 1\ndevice 0011\nclass a\"b\n", err,
		      sizeof(err)), -1);
	CHECK_EQ(load(&c, "host b\nbase 1", err, sizeof(err)), -1);
	CHECK_EQ(mqtt_conf_load(&c, BUILD_DIR "/no-such-file", err,
				sizeof(err)), -1);
}

/* 32 devices with the longest names: every description fits. */
static void test_size(void)
{
	char id[5], line[64];
	unsigned i, k;

	start();
	for (i = 1; i < HA_DEV_MAX; i++) {
		snprintf(id, sizeof(id), "%04x", 0x100u + i);
		CHECK(ha_dev(&h, id) != NULL);
		for (k = 0; k + 1u < HA_NAME_MAX; k++)
			ha_dev(&h, id)->name[k] = '"';
		snprintf(line, sizeof(line), "ule device=1 id=%s kind=%s",
			 id, i == 1u ? "thermostat" : "plug");
		ctl(line, T0);
	}
	CHECK(ha_dev(&h, "0fff") == NULL);
	CHECK(ha_dev(&h, "12") == NULL);
	CHECK(ha_dev(&h, "001G") == NULL);
	ha_mqtt_up(&h, T0);
	n_out = at = 0;
	ctl("ok verb=ule-watch devices=31", T0);
	EXPECT("- homeassistant/device/odc_ab12_0101/config *");
	CHECK(strlen(out[0]) > 1500u && strcmp(out[0] + strlen(out[0]) - 3,
					       "}}}") == 0);
}

int main(void)
{
	test_values();
	test_contact();
	test_switch();
	test_led();
	test_thermo();
	test_mode();
	test_conf();
	test_size();
	return CHECK_DONE();
}
