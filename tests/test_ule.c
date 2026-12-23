/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The ULE primitives and payload records (src/stubd/ule_mail.[ch]). */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "../src/stubd/ule_store.h"
#include "../src/stubd/ule_mail.h"
#include "../src/stubd/ule_sec.h"
#include "../src/stubd/ule_fritz.h"

static const uint8_t pmid[3] = { 0x0a, 0xbc, 0xde };

static void test_caps(void)
{
	struct dect_mail m;
	struct ule_caps c;
	char line[200];

	memset(&m, 0, sizeof(m));
	m.prim = 0xF602;
	m.param_len = 22;
	CHECK_EQ(ule_caps_decode(&m, &c), -1);	/* too short */
	m.param_len = 23;
	m.param[2] = 0x01;
	m.param[12] = 0x20;
	m.param[13] = 0x10; m.param[14] = 0x00;	/* queue 16 */
	m.param[15] = 0x00; m.param[16] = 0x70;	/* 0x7000 */
	m.param[17] = 0x40; m.param[18] = 0x00;
	m.param[19] = 0x00; m.param[20] = 0x78;
	m.param[21] = 0x20; m.param[22] = 0x00;
	CHECK_EQ(ule_caps_decode(&m, &c), 0);
	CHECK_EQ(c.dect_state, 1);
	CHECK_EQ(c.secure, 1);
	CHECK_EQ(c.queue, 16);
	CHECK_EQ(c.own_first, 0x7000);
	CHECK_EQ(c.own_count, 0x40);
	CHECK_EQ(c.etsi_first, 0x7800);
	CHECK_EQ(c.etsi_count, 0x20);
	CHECK(ule_describe(&m, 0, line, sizeof(line)) > 0);
	CHECK(strstr(line, "queue 16") != NULL);
	CHECK(strstr(line, "vendor TPUI 0x7000 +64") != NULL);
	m.prim = 0xF601;
	CHECK_EQ(ule_describe(&m, 0, line, sizeof(line)), 0);
}

static void test_records(void)
{
	uint8_t p[40], d[20];
	struct ule_rec r;
	size_t off = 0;
	static const uint8_t on[2] = { 0x02, 0x01 };

	memset(p, 0, sizeof(p));
	CHECK_EQ(ule_rec_put(p, sizeof(p), &off, 0x40, 0, on, 2), 0);
	CHECK_EQ(off, 6);
	CHECK(!memcmp(p, "\x02\x00\x40\x00\x02\x01", 6));	/* A-0014 §3 */
	memset(d, 0x11, sizeof(d));
	CHECK_EQ(ule_rec_put(p, sizeof(p), &off, 0x23, 0, d, 20), 0);
	CHECK_EQ(off, 30);
	/* 38 bytes at most: 30 + 4 + 5 does not fit */
	CHECK_EQ(ule_rec_put(p, sizeof(p), &off, 0x02, 0, d, 5), -1);
	CHECK_EQ(ule_rec_put(p, sizeof(p), &off, 0x02, 0, d, 4), 0);
	CHECK_EQ(off, 38);
	CHECK_EQ(ule_rec_put(p, sizeof(p), &off, 0, 0, d, 0), -1);

	off = 0;
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 1);
	CHECK_EQ(r.type, 0x40);
	CHECK_EQ(r.len, 2);
	CHECK_EQ(r.data[1], 1);
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 1);
	CHECK_EQ(r.type, 0x23);
	CHECK_EQ(r.len, 20);
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 1);
	CHECK_EQ(r.type, 0x02);
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 0);	/* type 0 */

	/* a length over 34 ends the sequence */
	memset(p, 0, sizeof(p));
	p[0] = 35; p[2] = 0x20;
	off = 0;
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 0);
	/* a record running past the payload ends it */
	p[0] = 34; p[2] = 0x20;
	off = 4;
	memmove(p + 4, p, 4);
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 0);
	CHECK_EQ(off, 4);
	/* big-endian type */
	memset(p, 0, sizeof(p));
	p[0] = 0; p[1] = 0x01; p[2] = 0x02;
	off = 0;
	CHECK_EQ(ule_rec_next(p, sizeof(p), &off, &r), 1);
	CHECK_EQ(r.type, 0x0102);
	CHECK(ule_type_name(0x92) && !strcmp(ule_type_name(0x92),
					     "radiator-temperatures"));
	CHECK(ule_type_name(0x0102) == NULL);
}

static void test_rx(void)
{
	struct dect_mail m;
	struct ule_rx r;
	char line[300];

	memset(&m, 0, sizeof(m));
	m.prim = 0x0152;
	m.param_len = 46;
	CHECK_EQ(ule_rx_decode(&m, &r), -1);
	CHECK(ule_describe(&m, 0, line, sizeof(line)) > 0);
	CHECK(strstr(line, "too short") != NULL);
	m.param_len = 47;
	m.param[1] = 0x80;
	m.param[2] = 0x05;
	m.param[3] = 0x80 | 36u << 1 | 1u;
	m.param[42] = 0x34; m.param[43] = 0x12;
	memcpy(m.param + 44, pmid, 3);
	CHECK_EQ(ule_rx_decode(&m, &r), 0);
	CHECK_EQ(r.flags, 0x80);
	CHECK_EQ(r.id, 0x1234);
	CHECK(!memcmp(r.pmid, pmid, 3));
	CHECK_EQ(r.payload[0], 0x05);
	ule_describe(&m, 0, line, sizeof(line));
	CHECK(strstr(line, "seq 261, 36 bytes, more follows") != NULL);
	CHECK(strstr(line, "pmid [hidden]") != NULL);
	CHECK(strstr(line, "0abcde") == NULL);
	ule_describe(&m, 1, line, sizeof(line));
	CHECK(strstr(line, "pmid 0abcde") != NULL);
	/* truncation keeps the buffer terminated */
	CHECK_EQ(ule_describe(&m, 1, line, 10), 9);
	CHECK_EQ(strlen(line), 9);
}

static void test_conf_lu10(void)
{
	struct dect_mail m;
	struct ule_conf c;
	struct ule_lu10 l;

	memset(&m, 0, sizeof(m));
	m.prim = 0x015D;
	m.param_len = 7;
	m.param[1] = 0x08;
	m.param[2] = 0x02; m.param[3] = 0x01;
	memcpy(m.param + 4, pmid, 3);
	CHECK_EQ(ule_conf_decode(&m, &c), 0);
	CHECK_EQ(c.status, 0x08);
	CHECK_EQ(c.job, 0x0102);
	CHECK(!memcmp(c.pmid, pmid, 3));

	memset(&m, 0, sizeof(m));
	m.prim = 0x015A;
	m.param_len = 66;
	m.param[0] = 3; m.param[1] = 7;
	CHECK_EQ(ule_lu10_decode(&m, &l), 0);
	CHECK_EQ(l.link, 3);
	CHECK_EQ(l.counter, 7);
	CHECK_EQ(l.pdu_len, 64);
}

static void test_encode(void)
{
	struct dect_mail m;
	uint8_t pay[40];

	ule_enc_pmid(&m, pmid, 1);
	CHECK_EQ(m.prim, 0x015F);
	CHECK_EQ(m.src, 0x22);
	CHECK_EQ(m.dst, 0x02);
	CHECK_EQ(m.param_len, 4);
	CHECK(!memcmp(m.param, "\x0a\xbc\xde\x01", 4));
	ule_enc_pmid(&m, pmid, 0);
	CHECK_EQ(m.param[3], 0);

	memset(pay, 0xAB, sizeof(pay));
	CHECK_EQ(ule_enc_data(&m, 0x1234, pay, 41, pmid, 1, 0), -1);
	CHECK_EQ(ule_enc_data(&m, 0x1234, pay, 6, pmid, 0x0102,
			      ULE_TX_FLAG_PAGE | 0x01), 0);
	CHECK_EQ(m.prim, 0x015C);
	CHECK_EQ(m.param_len, 53);
	CHECK_EQ(m.param[0], 0);
	CHECK_EQ(m.param[1], 0x34);
	CHECK_EQ(m.param[2], 0x12);
	CHECK_EQ(m.param[7], 0xAB);
	CHECK_EQ(m.param[12], 0xAB);
	CHECK_EQ(m.param[13], 0);	/* the rest of the payload */
	CHECK(!memcmp(m.param + 47, pmid, 3));
	CHECK_EQ(m.param[50], 0x02);
	CHECK_EQ(m.param[51], 0x01);
	CHECK_EQ(m.param[52], 0x01);	/* the page bit cleared */

	ule_enc_drop(&m, pmid, 0x0102, ULE_DROP_JOBS);
	CHECK_EQ(m.prim, 0x015E);
	CHECK_EQ(m.param_len, 8);
	CHECK(!memcmp(m.param, "\x0a\xbc\xde\x08\x00\x00\x02\x01", 8));

	ule_enc_page(&m, 0x0102);
	CHECK_EQ(m.prim, 0x0300);
	CHECK_EQ(m.param_len, 3);
	CHECK(!memcmp(m.param, "\x0a\x01\x02", 3));	/* big-endian */
}

static void test_thermo(void)
{
	struct ule_fritz_thermo t;
	/* 21.5 measured, target 18, economy 16, comfort 21, offset 0 */
	uint8_t d[12] = { 0, 0x2B, 0x24, 0x20, 0x2A, 0, 8, 10 };
	uint8_t st[10] = { 0, 0x02, 0, 0, 70 };
	struct ule_rec r = { 12, ULE_FRITZ_RTEMP, 0, d };
	struct ule_rec q = { 10, ULE_FRITZ_RSTATE, 0, st };
	uint8_t v[ULE_FRITZ_VERSION_LEN], major = 0, minor = 0;
	struct dect_time now;

	memset(&t, 0, sizeof(t));
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.known, ULE_FRITZ_HAS_ROOM | ULE_FRITZ_HAS_TARGET |
		 ULE_FRITZ_HAS_ECONOMY | ULE_FRITZ_HAS_COMFORT |
		 ULE_FRITZ_HAS_WINDOW | ULE_FRITZ_HAS_WMIN);
	CHECK_EQ(t.economy, 0x20u);
	CHECK_EQ(t.comfort, 0x2Au);
	CHECK_EQ(t.window, 8u);
	CHECK_EQ(t.window_min, 10u);
	CHECK_EQ(t.temp, 215);
	CHECK_EQ(t.target, 0x24u);
	d[5] = 0xFE;			/* sign inverted: +1 degree */
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.temp, 225);
	r.len = 5;			/* no offset in it */
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.temp, 215);
	CHECK_EQ(t.known, ULE_FRITZ_HAS_ROOM | ULE_FRITZ_HAS_TARGET |
		 ULE_FRITZ_HAS_ECONOMY | ULE_FRITZ_HAS_COMFORT);
	r.len = 12;
	d[5] = 0x80;
	d[2] = ULE_FRITZ_T_OFF;
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.temp, 215);
	CHECK_EQ(t.target, ULE_FRITZ_T_OFF);
	d[1] = 0xFD;			/* neither */
	d[2] = 0xFF;
	d[3] = d[4] = 0xFF;
	d[6] = d[7] = 0x80;
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.known, 0u);
	r.len = 2;
	CHECK_EQ(ule_fritz_thermo(&t, &r), 0);
	CHECK_EQ(ule_fritz_thermo(&t, &q), 1);
	CHECK_EQ(t.known, ULE_FRITZ_HAS_LOCK | ULE_FRITZ_HAS_CHARGE |
		 ULE_FRITZ_HAS_VALVE);
	CHECK_EQ(t.valve, 0u);
	CHECK_EQ(t.fault, 0u);
	st[3] = 5;
	st[9] = 100;
	CHECK_EQ(ule_fritz_thermo(&t, &q), 1);
	CHECK_EQ(t.valve, 100u);
	CHECK_EQ(t.fault, 5u);
	q.len = 9;			/* too short for the valve */
	CHECK_EQ(ule_fritz_thermo(&t, &q), 1);
	CHECK_EQ(t.known, ULE_FRITZ_HAS_LOCK | ULE_FRITZ_HAS_CHARGE);
	q.len = 10;
	CHECK_EQ(t.battery, 70u);
	CHECK_EQ(t.lock, 1u);
	CHECK_EQ(t.low, 0u);
	CHECK_EQ(t.confirm, 0u);
	st[1] = 0x81;
	st[4] = 101;
	st[9] = 0xFD;			/* [CR 7590AX/A-0039 §3] */
	CHECK_EQ(ule_fritz_thermo(&t, &q), 1);
	CHECK_EQ(t.known, ULE_FRITZ_HAS_LOCK);
	CHECK_EQ(t.lock, 0u);
	CHECK_EQ(t.low, 1u);
	CHECK_EQ(t.confirm, 1u);
	r.type = ULE_FRITZ_TEMP;
	r.len = 4;
	CHECK_EQ(ule_fritz_thermo(&t, &r), 0);
	/* as the Thermo 301 said it [CR 7590AX/A-0034 §6] */
	memcpy(v, "\x00\x01\x0a\x00\x00\x01\x40\0\0\0\0\0\0\0\0", 15);
	q.type = ULE_FRITZ_VERSION;
	q.len = 15;
	q.data = v;
	CHECK_EQ(ule_fritz_is_radiator(&q), 1);
	q.len = 6;
	CHECK_EQ(ule_fritz_is_radiator(&q), 0);
	q.len = 15;
	v[6] = 0x80;
	CHECK_EQ(ule_fritz_is_radiator(&q), 0);

	/* 5.35 [CR 7590AX/A-0040 §3] */
	memcpy(v, "\x23\x05", 2);
	q.type = ULE_FRITZ_FIRMWARE;
	q.len = 2;
	CHECK_EQ(ule_fritz_firmware(&q, &major, &minor), 1);
	CHECK_EQ(major, 5u);
	CHECK_EQ(minor, 35u);
	v[0] = 100;
	CHECK_EQ(ule_fritz_firmware(&q, &major, &minor), 0);
	v[0] = 1;
	q.len = 1;
	CHECK_EQ(ule_fritz_firmware(&q, &major, &minor), 0);
	CHECK_EQ(minor, 35u);

	/* what the device itself wrote for this minute and second
	 * [CR 7590AX/A-0034 §7] */
	memset(&now, 0, sizeof(now));
	now.year = 26;
	now.month = 12;
	now.day = 22;
	now.hour = 14;
	now.minute = 52;
	now.second = 26;
	CHECK_EQ(ule_fritz_local_s(&now), 0x6B2A8EAAu);
	ule_fritz_target_set(d, 43, 0x6B2A8EAAu);
	CHECK(!memcmp(d, "\x02\x00\x2b\xff\xff\x80\x80\x80\x6b\x2a\x8e\xaa", 12));
	r.type = ULE_FRITZ_RTEMP;
	r.len = 12;
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.changed, 0x6B2A8EAAu);
	r.len = 11;
	CHECK_EQ(ule_fritz_thermo(&t, &r), 1);
	CHECK_EQ(t.changed, 0u);
	now.month = 0;
	CHECK_EQ(ule_fritz_local_s(&now), 0u);
	ule_fritz_target_set(d, ULE_FRITZ_T_KEEP, 0);
	CHECK(!memcmp(d, "\x02\x00\xff\xff\xff\x80\x80\x80\0\0\0\0", 12));
	ule_fritz_version_set(v);
	CHECK(!memcmp(v, "\x01\x01\x0c\x00\xff\xff\xff\0\0\0\0\0\0\0\0", 15));
}

static void test_standby(void)
{
	/* the answer observed [CR 7590AX/A-0030 §3], then made up */
	uint8_t d[24] = { 0, 0, 0, 0, 0x14, 0, 5, 0, 0, 0, 0xC8, 0, 0, 7, 8,
			  0, 0, 0, 0x0F };
	struct ule_rec r = { 24, ULE_FRITZ_STANDBY, 0, d };
	uint8_t c[ULE_FRITZ_STANDBY_LEN];
	uint32_t p = 0, s = 0;

	CHECK_EQ(ule_fritz_standby(&r, &p, &s), 1);
	CHECK_EQ(p, 200u);
	CHECK_EQ(s, 1800u);
	d[10] = 0;			/* no power */
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), 0);
	d[9] = d[10] = 0xFF;
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), 0);
	d[9] = 0;
	d[13] = d[14] = 0;		/* no time */
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), 0);
	d[13] = d[14] = 0xFF;
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), 0);
	d[13] = 0;
	d[0] = 1;			/* a query */
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), -1);
	d[0] = 0;
	d[4] = 1;			/* another kind of rule */
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), -1);
	d[4] = 0x14;
	r.len = 14;
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), -1);
	r.len = 24;
	r.type = ULE_FRITZ_COUNTDOWN;
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), -1);
	/* an entry that is no active rule, observed [CR 7590AX/A-0046 §1] */
	memset(d, 0, sizeof(d));
	d[4] = 0x14;
	d[6] = 5;
	d[9] = 1;
	d[10] = 0xF4;
	d[18] = 0x0F;
	r.type = ULE_FRITZ_STANDBY;
	CHECK_EQ(ule_fritz_standby(&r, &p, &s), 0);
	CHECK_EQ(p, 500u);
	CHECK_EQ(s, 0u);
	/* the record that deletes it: the same, set, with both 0 */
	d[0] = 2;
	d[9] = d[10] = 0;
	memset(c, 0xAA, sizeof(c));
	ule_fritz_standby_clear(c);
	CHECK(!memcmp(c, d, sizeof(c)));
}

/* The LEDs at a plug's keys [CR 7590AX/A-0047 §2]. */
static void test_led(void)
{
	static const uint8_t on[5] = { 2, 0, 0, 0, 2 }, off[5] = { 2, 0, 0, 0, 3 };
	uint8_t d[5];
	struct ule_rec r = { .type = 0x51, .len = 5, .data = d };

	ule_fritz_led_set(d, ULE_FRITZ_LED_ON);
	CHECK(!memcmp(d, on, sizeof(d)));
	CHECK_EQ(ule_fritz_led(&r), -1);	/* ours, no report */
	d[0] = 0;
	CHECK_EQ(ule_fritz_led(&r), ULE_FRITZ_LED_ON);
	ule_fritz_led_set(d, ULE_FRITZ_LED_OFF);
	CHECK(!memcmp(d, off, sizeof(d)));
	d[0] = 0;
	CHECK_EQ(ule_fritz_led(&r), ULE_FRITZ_LED_OFF);
	d[3] = 1;
	CHECK_EQ(ule_fritz_led(&r), 0);
	d[3] = 0;
	d[4] = 1;
	CHECK_EQ(ule_fritz_led(&r), 0);
	d[4] = 2;
	d[2] = 1;			/* another LED */
	CHECK_EQ(ule_fritz_led(&r), -1);
	d[2] = 0;
	r.len = 4;
	CHECK_EQ(ule_fritz_led(&r), -1);
	r.len = 5;
	r.type = 0x52;
	CHECK_EQ(ule_fritz_led(&r), -1);
}

static void test_readings(void)
{
	/* made-up figures in the layout of [CR 7590AX/A-0023, A-0027] */
	static const uint8_t p[] = {
		20, 0x00, 0x23, 0, 0, 0, 1, 0xD0, 0, 0, 1, 0x7D, 0, 3, 0x86, 0x96,
		0, 13, 9, 34, 0, 0, 2, 20,
		4, 0x00, 0x20, 0, 0xFF, 0xFF, 0xFF, 0xF6 };
	static const uint8_t c[] = {
		7, 0x00, 0x11, 0, 0, 0x80, 0, 0, 0, 0, 1,
		2, 0x00, 0x02, 0, 0x5A, 0 };
	uint8_t bad[7] = { 0, 0x80, 0, 0, 0, 0, 2 };
	struct ule_fritz_values v;
	struct ule_rec r;
	size_t off = 0;

	memset(&v, 0, sizeof(v));
	CHECK(ule_rec_next(p, sizeof(p), &off, &r));
	CHECK_EQ(ule_fritz_read(&v, &r), ULE_FRITZ_HAS_METER);
	CHECK_EQ(v.meter[0], 464u);
	CHECK_EQ(v.meter[1], 381u);
	CHECK_EQ(v.meter[2], 231062u);
	CHECK_EQ(v.meter[3], 854306u);
	CHECK_EQ(v.meter[4], 532u);
	CHECK(ule_rec_next(p, sizeof(p), &off, &r));
	CHECK_EQ(ule_fritz_read(&v, &r), ULE_FRITZ_HAS_TEMP);
	CHECK(v.temp == -10);
	off = 0;
	CHECK(ule_rec_next(c, sizeof(c), &off, &r));
	CHECK_EQ(ule_fritz_read(&v, &r), ULE_FRITZ_HAS_CONTACT);
	CHECK_EQ(v.open, 1);
	CHECK(ule_rec_next(c, sizeof(c), &off, &r));
	CHECK_EQ(ule_fritz_read(&v, &r), ULE_FRITZ_HAS_BATTERY);
	CHECK_EQ(v.battery, 90);
	CHECK_EQ(v.known, 0x0Fu);
	/* a value out of range, a record too short: nothing taken */
	r.type = ULE_FRITZ_CONTACT;
	r.len = 7;
	r.data = bad;
	CHECK_EQ(ule_fritz_read(&v, &r), 0u);
	bad[6] = 0;
	r.len = 6;
	CHECK_EQ(ule_fritz_read(&v, &r), 0u);
	CHECK_EQ(v.open, 1);
	r.type = ULE_FRITZ_METER;
	CHECK_EQ(ule_fritz_read(&v, &r), 0u);
}

static void test_store(void)
{
	static const char path[] = BUILD_DIR "/ule-test/devices";
	static struct ule_table t, u;
	struct ule_dev d = { .alg = ULE_ALG_DSAA2,
			     .id = { 0x80, 0xA8, 1, 2, 3, 0x12, 0x34 },
			     .id_len = 7 };
	uint8_t tp[3];
	struct stat st;
	unsigned i;
	FILE *f;

	(void)unlink(path);
	CHECK_EQ(ule_table_load(&t, path), 0);		/* no file: none */
	CHECK_EQ(ule_table_number(&t, 0, 390), 0);
	d.number = ule_table_number(&t, 0x10, 2);
	CHECK_EQ(d.number, 0x10);
	memset(d.uak, 0xA5, sizeof(d.uak));
	CHECK_EQ(ule_table_put(&t, &d), 0);
	d.number = 0x0123;
	ule_dev_pmid(&d, tp);
	CHECK(!memcmp(tp, "\x00\x01\x23", 3));

	d.id[6] = 0x35;
	d.number = ule_table_number(&t, 0x10, 2);
	CHECK_EQ(d.number, 0x11);
	CHECK_EQ(ule_table_put(&t, &d), 1);
	CHECK_EQ(ule_table_number(&t, 0x10, 2), 0);	/* the range is full */

	/* the same device again: replaced, its number kept */
	d.number = 0;
	d.uak[0] = 1;
	d.alg = ULE_ALG_DSAA;
	CHECK_EQ(ule_table_put(&t, &d), 1);
	CHECK_EQ(t.n, 2u);
	CHECK_EQ(t.dev[1].number, 0x11);
	CHECK_EQ(t.dev[1].uak[0], 1);

	CHECK_EQ(ule_table_save(&t, path), 0);
	CHECK_EQ(stat(path, &st), 0);
	CHECK_EQ(st.st_mode & 0777, 0600);
	CHECK_EQ(ule_table_load(&u, path), 2);
	CHECK(!memcmp(&t, &u, sizeof(t)));

	/* full, and an identity that does not fit */
	for (i = 2; i < ULE_DEV_MAX; i++) {
		d.id[5] = (uint8_t)(0x80 + i);
		CHECK_EQ(ule_table_put(&t, &d), (int)i);
	}
	d.id[5] = 0;
	CHECK_EQ(ule_table_put(&t, &d), -1);
	d.id_len = 0;
	CHECK_EQ(ule_table_put(&t, &d), -1);
	CHECK_EQ(ule_table_save(&t, path), 0);
	CHECK_EQ(ule_table_load(&u, path), (int)ULE_DEV_MAX);

	/* a damaged file is reported, not taken as empty */
	f = fopen(path, "ab");
	CHECK(f != NULL);
	if (f) {
		fputc(0, f);
		fclose(f);
	}
	CHECK_EQ(ule_table_load(&u, path), -1);
	CHECK_EQ(u.n, 0u);

	/* a file of the second format, 40 bytes a device: no kind */
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		uint8_t old[2][40] = { { 7, 0x80, 0xA8, 1, 2, 3, 4, 5 },
				       { 7, 0x80, 0xA8, 1, 2, 3, 4, 6 } };

		old[0][38] = 0x10;
		old[0][39] = ULE_ALG_DSAA;
		old[1][38] = 0x11;
		old[1][39] = ULE_ALG_DSAA2;
		fwrite("DUL2", 1, 4, f);
		fwrite(old, 1, sizeof(old), f);
		fclose(f);
	}
	CHECK_EQ(ule_table_load(&u, path), 2);
	CHECK_EQ(u.dev[0].alg, ULE_ALG_DSAA);
	CHECK_EQ(u.dev[0].kind, ULE_KIND_NONE);
	CHECK_EQ(u.dev[1].alg, ULE_ALG_DSAA2);
	CHECK_EQ(u.dev[1].number, 0x11);
	/* the kind is written, and kept when the device enrols again */
	u.dev[1].kind = ULE_KIND_PLUG;
	CHECK_EQ(ule_table_save(&u, path), 0);
	CHECK_EQ(ule_table_load(&t, path), 2);
	CHECK(!memcmp(&t, &u, sizeof(t)));
	d = t.dev[1];
	d.kind = ULE_KIND_NONE;
	CHECK_EQ(ule_table_put(&t, &d), 1);
	CHECK_EQ(t.dev[1].kind, ULE_KIND_PLUG);
	/* removed: the one behind moves up, its number stays */
	/* a thermostat's lock: the fourth format */
	t.dev[0].kind = ULE_KIND_THERMO;
	t.dev[0].lock = ULE_LOCK_ON;
	CHECK_EQ(ule_table_save(&t, path), 0);
	CHECK_EQ(ule_table_load(&u, path), 2);
	CHECK_EQ(u.dev[0].kind, ULE_KIND_THERMO);
	CHECK_EQ(u.dev[0].lock, ULE_LOCK_ON);
	CHECK_EQ(u.dev[1].kind, ULE_KIND_PLUG);
	CHECK_EQ(u.dev[1].lock, ULE_LOCK_UNKNOWN);
	CHECK(!memcmp(u.dev[1].uak, t.dev[1].uak, ULE_UAK_LEN));

	ule_table_del(&t, 2);
	CHECK_EQ(t.n, 2u);
	ule_table_del(&t, 0);
	CHECK_EQ(t.n, 1u);
	CHECK_EQ(t.dev[0].number, 0x11);
	CHECK_EQ(t.dev[1].id_len, 0);
	CHECK_EQ(ule_table_number(&t, 0x10, 2), 0x10);
	ule_table_del(&t, 0);
	CHECK_EQ(ule_table_save(&t, path), 0);
	CHECK_EQ(ule_table_load(&t, path), 0);

	/* a file of the first format, 39 bytes a device: all DSAA2 */
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		uint8_t old[39] = { 7, 0x80, 0xA8, 1, 2, 3, 4, 5 };

		old[21] = 0x5A;
		old[38] = 0x10;
		fwrite("DUL1", 1, 4, f);
		fwrite(old, 1, sizeof(old), f);
		fclose(f);
	}
	CHECK_EQ(ule_table_load(&u, path), 1);
	CHECK_EQ(u.dev[0].alg, ULE_ALG_DSAA2);
	CHECK_EQ(u.dev[0].uak[0], 0x5A);
	CHECK_EQ(u.dev[0].number, 0x10);
	CHECK_EQ(ule_table_save(&u, path), 0);
	CHECK_EQ(ule_table_load(&t, path), 1);
	CHECK(!memcmp(&t, &u, sizeof(t)));
	(void)unlink(path);
}

/* One packet of a message, as in 0x0152 P2-P41. */
static void packet(uint8_t p[40], uint64_t cnt, const uint8_t *d, size_t n, int more)
{
	memset(p, 0, 40);
	p[0] = (uint8_t)cnt;
	p[1] = (uint8_t)((cnt >> 1 & 0x80u) | n << 1 | (more ? 1u : 0u));
	memcpy(p + 2, d, n);
}

/*
 * The encryption. The expected bytes come from a CCM in Python on openssl's
 * AES, itself checked with vector 1 of RFC 3610.
 */
static void test_sec(void)
{
	static const uint8_t rfpi[5] = { 0x01, 0x23, 0x45, 0x67, 0x89 };
	static const uint8_t plain[32] = {
		0x02, 0x00, 0x40, 0x00, 0x02, 0x01, 0x14, 0x00,
		0x23, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00,
		0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00,
		0x00, 0x04, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 };
	static const uint8_t want[36] = {
		0x7d, 0x26, 0xce, 0x71, 0x45, 0x60, 0xe9, 0xff,
		0xc9, 0x01, 0x68, 0x6a, 0x4b, 0x22, 0xe4, 0xb7,
		0x37, 0xc9, 0x03, 0x6b, 0x14, 0xbf, 0x6b, 0x43,
		0x17, 0x0f, 0xed, 0x19, 0x1e, 0xf7, 0x9f, 0x45,
		0x88, 0x93, 0x08, 0x33 };
	static const uint8_t want_nonce[13] = {
		0, 0, 0, 0, 0, 0x01, 0xff, 0xcf, 0x10, 0x00, 0x10, 0x87, 0 };
	struct ule_sec s;
	uint8_t key[16], nonce[13], msg[80], p[40];
	char line[300];
	unsigned i;
	size_t n = 0;

	for (i = 0; i < 16; i++)
		key[i] = (uint8_t)(0x10u + i);
	ule_nonce(nonce, rfpi, 0x0010, 0x1FF, 1);
	CHECK(!memcmp(nonce, want_nonce, 13));
	memcpy(msg, plain, 32);
	ule_ccm_seal(key, nonce, msg, 32, msg + 32);
	CHECK(!memcmp(msg, want, 36));
	ule_nonce(nonce, rfpi, 0x0010, 0, 0);
	CHECK_EQ(nonce[11], 0x07);

	/* no key: nothing; then packet 0x1FF after lost ones */
	memset(&s, 0, sizeof(s));
	packet(p, 0x1FF, msg, 36, 0);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_NO_KEY);
	ule_sec_key(&s, key);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MSG);
	CHECK_EQ(n, 32u);
	CHECK(!memcmp(s.buf, plain, 32));
	CHECK_EQ(s.rx, 0x200u);
	ule_describe_records(s.buf, n, line, sizeof(line));
	CHECK(strstr(line, "[0040 switch-230v: 02 01]") != NULL);
	/* the same again: a repeat does not pass */
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MIC);
	CHECK_EQ(s.rx, 0x200u);
	CHECK_EQ(s.bad, 1u);

	/* two packets, over the wrap of the 9 bits; one tag for both */
	for (i = 0; i < 40; i++)
		msg[i] = (uint8_t)i;
	ule_nonce(nonce, rfpi, 0x10, 0x3FF, 1);
	ule_ccm_seal(key, nonce, msg, 34, msg + 34);
	packet(p, 0x3FF, msg, 36, 1);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MORE);
	packet(p, 0x400, msg + 36, 2, 0);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MSG);
	CHECK_EQ(n, 34u);
	for (i = 0; i < 34; i++)
		CHECK_EQ(s.buf[i], i);
	CHECK_EQ(s.rx, 0x401u);
	CHECK_EQ(s.bad, 0u);

	/* the second packet lost: dropped, and the next message is read */
	packet(p, 0x401, msg, 36, 1);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MORE);
	memcpy(msg, plain, 6);
	ule_nonce(nonce, rfpi, 0x10, 0x403, 1);
	ule_ccm_seal(key, nonce, msg, 6, msg + 6);
	packet(p, 0x403, msg, 10, 0);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MSG);
	CHECK_EQ(n, 6u);
	/* another device number, a length over 36, no room for a MIC */
	packet(p, 0x404, msg, 10, 0);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x11, p, &n), ULE_SEC_MIC);
	p[1] = 37u << 1;
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_FORM);
	packet(p, 0x404, msg, 4, 0);
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_FORM);
	/* a message without end stops at our limit */
	packet(p, 0x404, msg, 36, 1);
	for (i = 0; i < 14; i++) {
		p[0] = (uint8_t)(4u + i);
		CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_MORE);
	}
	p[0] = 4u + 14u;
	CHECK_EQ(ule_sec_rx(&s, rfpi, 0x10, p, &n), ULE_SEC_FORM);
	CHECK_EQ(s.rx, 0x404u);
}

static enum ule_fritz_time ask(const char *d, const struct dect_time *now)
{
	const struct ule_rec r = { 6, 3, 0, (const uint8_t *)d };

	return ule_fritz_time_check(&r, now);
}

static void test_fritz_time(void)
{
	struct dect_time t = { .year = 26, .month = 12, .day = 31,
			       .hour = 23, .minute = 59, .second = 30 };
	struct ule_rec r = { 5, 3, 0, (const uint8_t *)"\x01\0\0\x01\x01" };
	uint8_t d[6];

	/* as the Control 350 asks: 2000-01-01 00:00 [CR 7590AX/A-0023] */
	CHECK_EQ(ask("\x01\x00\x00\x01\x01\x00", &t), ULE_FRITZ_TIME_DUE);
	CHECK_EQ(ask("\x00\x00\x00\x01\x01\x00", &t), ULE_FRITZ_TIME_NONE);
	CHECK_EQ(ask("\x01\x3b\x17\x1f\x0c\x1a", &t), ULE_FRITZ_TIME_GOOD);
	CHECK_EQ(ask("\x01\x3a\x17\x1f\x0c\x1a", &t), ULE_FRITZ_TIME_GOOD); /* 90 s */
	CHECK_EQ(ask("\x01\x39\x17\x1f\x0c\x1a", &t), ULE_FRITZ_TIME_DUE); /* 150 s */
	/* the next year begins, 30 s ahead; then no dates at all */
	CHECK_EQ(ask("\x01\x00\x00\x01\x01\x1b", &t), ULE_FRITZ_TIME_GOOD);
	CHECK_EQ(ask("\x01\x3b\x17\x20\x0c\x1a", &t), ULE_FRITZ_TIME_DUE);
	CHECK_EQ(ask("\x01\x3b\x17\x1f\x0d\x1a", &t), ULE_FRITZ_TIME_DUE);
	CHECK_EQ(ask("\x01\xff\xff\xff\xff\xff", &t), ULE_FRITZ_TIME_DUE);
	CHECK_EQ(ule_fritz_time_check(&r, &t), ULE_FRITZ_TIME_NONE);	/* short */
	r.len = 6;
	r.type = 0x40;
	CHECK_EQ(ule_fritz_time_check(&r, &t), ULE_FRITZ_TIME_NONE);
	/* over a leap day: 2028-02-29 23:59 to 03-01 00:00 */
	t = (struct dect_time){ .year = 28, .month = 3, .day = 1 };
	CHECK_EQ(ask("\x01\x3b\x17\x1d\x02\x1c", &t), ULE_FRITZ_TIME_GOOD);
	CHECK_EQ(ask("\x01\x3b\x17\x1c\x02\x1c", &t), ULE_FRITZ_TIME_DUE);
	t.year = 27;	/* no leap year */
	CHECK_EQ(ask("\x01\x3b\x17\x1c\x02\x1b", &t), ULE_FRITZ_TIME_GOOD);
	CHECK_EQ(ask("\x01\x3b\x17\x1d\x02\x1b", &t), ULE_FRITZ_TIME_DUE);

	t = (struct dect_time){ .year = 26, .month = 12, .day = 22,
				.hour = 9, .minute = 45, .second = 59 };
	ule_fritz_time_set(d, &t);
	CHECK(!memcmp(d, "\x02\x2d\x09\x16\x0c\x1a", 6));
}

static void test_fritz_switch(void)
{
	struct ule_rec r = { 2, 0x40, 0, (const uint8_t *)"\x00\x01" };
	uint8_t d[2];

	CHECK_EQ(ule_fritz_switch_state(&r), 1);
	r.data = (const uint8_t *)"\x00\x00";
	CHECK_EQ(ule_fritz_switch_state(&r), 0);
	r.data = (const uint8_t *)"\x01\x01";	/* whatever D0 is */
	CHECK_EQ(ule_fritz_switch_state(&r), 1);
	r.data = (const uint8_t *)"\x02\x00";
	CHECK_EQ(ule_fritz_switch_state(&r), 0);
	r.data = (const uint8_t *)"\x00\x02";
	CHECK_EQ(ule_fritz_switch_state(&r), -1);
	r.data = (const uint8_t *)"\x00\x01";
	r.len = 1;
	CHECK_EQ(ule_fritz_switch_state(&r), -1);
	r.len = 2;
	r.type = 0x11;
	CHECK_EQ(ule_fritz_switch_state(&r), -1);
	ule_fritz_switch_set(d, 1);
	CHECK(!memcmp(d, "\x02\x01", 2));
	ule_fritz_switch_set(d, 0);
	CHECK(!memcmp(d, "\x02\x00", 2));
	ule_fritz_switch_set(d, -1);
	CHECK(!memcmp(d, "\x01\x02", 2));
}

/* The expected bytes are from the same Python CCM as in test_sec(). */
static void test_sec_tx(void)
{
	static const uint8_t rfpi[5] = { 0x01, 0x23, 0x45, 0x67, 0x89 };
	static const uint8_t on[6] = { 0x02, 0x00, 0x40, 0x00, 0x02, 0x01 };
	static const uint8_t want0[12] = { 0x00, 0x14, 0x6c, 0x2b, 0x32, 0x94, 0xa8, 0xd6, 0xdf, 0x3f, 0x9e, 0x98 };
	static const uint8_t want1ff[12] = { 0xff, 0x94, 0xb7, 0x99, 0xb9, 0xb2, 0x15, 0x58, 0xcd, 0x47, 0x69, 0x66 };
	struct ule_sec s;
	uint8_t key[16], p[40], big[33];
	unsigned i;

	for (i = 0; i < 16; i++)
		key[i] = (uint8_t)(0x10u + i);
	memset(big, 0x5a, sizeof(big));
	memset(&s, 0, sizeof(s));
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, on, 6, p), -1);	/* no key */
	ule_sec_key(&s, key);
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, on, 6, p), 0);
	CHECK(!memcmp(p, want0, 12));
	for (i = 12; i < 40; i++)
		CHECK_EQ(p[i], 0);
	CHECK_EQ(s.tx, 1u);
	/* the same plain text again looks different */
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, on, 6, p), 0);
	CHECK(memcmp(p + 2, want0 + 2, 10) != 0);
	/* 9 bits of the counter in the header */
	s.tx = 0x1FF;
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, on, 6, p), 0);
	CHECK(!memcmp(p, want1ff, 12));
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, big, 32, p), 0);
	CHECK_EQ(p[1] >> 1 & 0x3F, 36);
	CHECK_EQ(s.tx, 0x201u);
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, big, 33, p), -1);
	CHECK_EQ(ule_sec_tx(&s, rfpi, 0x10, big, 0, p), -1);
	CHECK_EQ(s.tx, 0x201u);
	/* a new key starts from 0 */
	ule_sec_key(&s, key);
	CHECK_EQ(s.tx, 0u);
}

static void test_plan(void)
{
	uint8_t d[34], none[8];
	struct ule_rec r = { 33, ULE_FRITZ_PLAN, 1, d };
	char text[ULE_FRITZ_PLAN_DAY_TEXT];
	const uint8_t *days = NULL;
	unsigned first = 9, n = 9, i;

	memset(d, 0xFF, sizeof(d));
	memset(none, 0xFF, sizeof(none));
	d[0] = 0;
	CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), 1);
	CHECK_EQ(first, 0u);
	CHECK_EQ(n, 4u);
	CHECK(days == d + 1);
	r.extra = 0;			/* the first part names one more */
	CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), -1);
	r.len = 24;
	CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), 2);
	CHECK_EQ(first, 4u);
	CHECK_EQ(n, 3u);
	CHECK(days == d);
	r.extra = 1;
	CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), -1);
	for (i = 1; i <= 34u; i++) {
		r.len = (uint8_t)i;
		r.extra = 2;
		CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), -1);
	}
	r.len = 0;			/* the rest of a packet */
	r.extra = 0xE6;
	CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), 0);
	r.len = 24;
	r.extra = 0;
	r.type = ULE_FRITZ_RTEMP;
	CHECK_EQ(ule_fritz_plan(&r, &first, &n, &days), 0);

	/* what it really answers with: a checksum */
	{
		uint8_t c[5] = { 0x00, 0x91, 0, 0, 0 };
		struct ule_rec q = { 5, ULE_FRITZ_CHECK, 0, c };
		uint16_t sum = 1;
		unsigned all = 2;

		CHECK_EQ(ule_fritz_plan_sum(&q, &sum), 1);
		CHECK_EQ(sum, 0u);
		CHECK_EQ(ule_fritz_plan(&q, &first, &n, &days), 0);
		c[3] = 0xC8;
		c[4] = 0x36;
		CHECK_EQ(ule_fritz_plan_sum(&q, &sum), 1);
		for (i = 0; i < 7u * ULE_FRITZ_PLAN_DAY; i++)
			all += 0xFFu;
		CHECK_EQ(sum, (uint16_t)(0u - all));
		CHECK_EQ(sum, ULE_FRITZ_PLAN_EMPTY);
		q.len = 4;
		CHECK_EQ(ule_fritz_plan_sum(&q, &sum), -1);
		q.len = 1;
		CHECK_EQ(ule_fritz_plan_sum(&q, &sum), 0);
		q.len = 5;
		c[1] = 0x93;		/* the holidays' */
		CHECK_EQ(ule_fritz_plan_sum(&q, &sum), 0);
		c[1] = 0x91;
		q.type = ULE_FRITZ_VERSION;
		CHECK_EQ(ule_fritz_plan_sum(&q, &sum), 0);
	}

	CHECK_EQ(ule_fritz_plan_day(none, text, sizeof(text)), 0u);
	CHECK(!strcmp(text, "no switching times"));
	d[0] = 24;
	d[1] = 34;
	d[5] = 0x5F;
	d[6] = 0;
	CHECK_EQ(ule_fritz_plan_day(d, text, sizeof(text)), 4u);
	CHECK(!strcmp(text, "comfort 06:00, economy 08:30, economy 23:45, "
		      "comfort 00:00"));
	memset(d, 0x5F, 8);
	d[7] = 0x60;			/* no time of a day */
	CHECK_EQ(ule_fritz_plan_day(d, text, sizeof(text)), 8u);
	CHECK(strstr(text, "economy 0x60?") != NULL);
	d[7] = 0x5F;
	CHECK_EQ(ule_fritz_plan_day(d, text, sizeof(text)), 8u);
	CHECK(strlen(text) < sizeof(text) - 1u && strstr(text + 110, "23:45"));
}

int main(void)
{
	test_fritz_time();
	test_fritz_switch();
	test_sec_tx();
	test_sec();
	test_store();
	test_standby();
	test_thermo();
	test_plan();
	test_led();
	test_readings();
	test_caps();
	test_records();
	test_rx();
	test_conf_lu10();
	test_encode();
	return CHECK_DONE();
}
