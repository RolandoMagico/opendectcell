// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Tests for src/libopendectcell/dect_dsaa2.c: AES-128 against the vectors of
 * FIPS 197 (appendix B and C.1), DSAA2 against values computed with openssl's
 * AES from the formulas of [CR 7590AX/A-0016, A-0019]. There is no vector from a
 * real device yet.
 */
#include "check.h"
#include "../src/libopendectcell/dect_dsaa2.h"

#include <string.h>

int main(void)
{
	static const uint8_t kb[16] = {
		0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
		0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c };
	static const uint8_t pb[16] = {
		0x32, 0x43, 0xf6, 0xa8, 0x88, 0x5a, 0x30, 0x8d,
		0x31, 0x31, 0x98, 0xa2, 0xe0, 0x37, 0x07, 0x34 };
	static const uint8_t cb[16] = {
		0x39, 0x25, 0x84, 0x1d, 0x02, 0xdc, 0x09, 0xfb,
		0xdc, 0x11, 0x85, 0x97, 0x19, 0x6a, 0x0b, 0x32 };
	static const uint8_t cc[16] = {
		0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
		0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a };
	static const uint8_t want_ks[16] = {
		0x66, 0xc5, 0x84, 0x17, 0x1d, 0x3c, 0x20, 0x53,
		0x6f, 0x0a, 0x09, 0xdc, 0x4d, 0x1e, 0x45, 0x3b };
	static const uint8_t want_res[4] = { 0xaa, 0x55, 0x73, 0x3c };
	static const uint8_t rand_f[8] = { 0xde, 0xad, 0xbe, 0xef, 0x12, 0x34, 0x56, 0x78 };
	static const uint8_t rand_p[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
	uint8_t k[16], p[16], out[16], res[4];
	unsigned i;

	dect_aes128(kb, pb, out);
	CHECK(!memcmp(out, cb, 16));
	for (i = 0; i < 16; i++) {
		k[i] = (uint8_t)i;
		p[i] = (uint8_t)(i * 0x11u);
	}
	dect_aes128(k, p, out);
	CHECK(!memcmp(out, cc, 16));
	dect_aes128(k, p, p);			/* in place */
	CHECK(!memcmp(p, cc, 16));

	/* AC 00 00 00 00, so K is all zero; RS 00 01 .. 0f */
	memset(p, 0, sizeof(p));
	dect_dsaa2_ks(p, k, out);
	CHECK(!memcmp(out, want_ks, 16));
	dect_dsaa2_res(out, rand_f, rand_p, res);
	CHECK(!memcmp(res, want_res, 4));

	/* an authentication with the UAK 30 31 .. 3f, RS 00 01 .. 0f */
	for (i = 0; i < 16; i++)
		p[i] = (uint8_t)(0x30u + i);
	dect_dsaa2_auth(p, k, rand_f, rand_p, res, out);
	CHECK(!memcmp(res, "\xce\xf6\xe1\x19", 4));
	CHECK(!memcmp(out, "\x2e\xd5\x24\x17\x6b\xb4\x0b\xc5"
			   "\x2c\x43\x66\x2a\x81\x51\xb7\xae", 16));
	return CHECK_DONE();
}
