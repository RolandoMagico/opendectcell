/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The ULE primitives and payload records (src/stubd/ule_mail.[ch]). */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "../src/stubd/ule_store.h"
#include "../src/stubd/ule_mail.h"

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
	memcpy(m.param + 2, "\x02\x00\x40\x00\x02\x01", 6);
	m.param[42] = 0x34; m.param[43] = 0x12;
	memcpy(m.param + 44, pmid, 3);
	CHECK_EQ(ule_rx_decode(&m, &r), 0);
	CHECK_EQ(r.flags, 0x80);
	CHECK_EQ(r.id, 0x1234);
	CHECK(!memcmp(r.pmid, pmid, 3));
	CHECK_EQ(r.payload[2], 0x40);
	ule_describe(&m, 0, line, sizeof(line));
	CHECK(strstr(line, "[0040 switch-230v: 02 01]") != NULL);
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

	ule_enc_drop(&m, pmid, 0x0102);
	CHECK_EQ(m.prim, 0x015E);
	CHECK_EQ(m.param_len, 8);
	CHECK(!memcmp(m.param, "\x0a\xbc\xde\x08\x00\x00\x02\x01", 8));

	ule_enc_page(&m, 0x0102);
	CHECK_EQ(m.prim, 0x0300);
	CHECK_EQ(m.param_len, 3);
	CHECK(!memcmp(m.param, "\x0a\x01\x02", 3));	/* big-endian */
}

static void test_store(void)
{
	static const char path[] = BUILD_DIR "/ule-test/devices";
	static struct ule_table t, u;
	struct ule_dev d = { .id = { 0x80, 0xA8, 1, 2, 3, 0x12, 0x34 },
			     .id_len = 7, .pmid = { 0x0E, 0x12, 0x34 } };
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
	CHECK_EQ(ule_pmid_is_default(d.pmid, d.id, d.id_len), 1);

	d.id[6] = 0x35;
	d.number = ule_table_number(&t, 0x10, 2);
	CHECK_EQ(d.number, 0x11);
	CHECK_EQ(ule_table_put(&t, &d), 1);
	CHECK_EQ(ule_table_number(&t, 0x10, 2), 0);	/* the range is full */
	CHECK_EQ(ule_pmid_is_default(d.pmid, d.id, d.id_len), 0);
	d.pmid[0] = 0;
	d.pmid[2] = 0x35;
	CHECK_EQ(ule_pmid_is_default(d.pmid, d.id, d.id_len), 2);

	/* the same device again: replaced, its number kept */
	d.number = 0;
	d.uak[0] = 1;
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
	(void)unlink(path);
}

int main(void)
{
	test_store();
	test_caps();
	test_records();
	test_rx();
	test_conf_lu10();
	test_encode();
	return CHECK_DONE();
}
