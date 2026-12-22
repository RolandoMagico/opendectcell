/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A ULE device's encrypted short data: see ule_sec.h. */
#include "ule_sec.h"

#include <string.h>

#include "dect_dsaa2.h"

#define SEQ_MASK	0x1FFu

void ule_sec_key(struct ule_sec *s, const uint8_t key[ULE_KEY_LEN])
{
	memset(s, 0, sizeof(*s));
	memcpy(s->key, key, sizeof(s->key));
	s->have_key = 1;
}

void ule_pkt_parse(const uint8_t *payload, struct ule_pkt *p)
{
	p->seq = (uint16_t)(payload[0] | (payload[1] & 0x80u) << 1);
	p->n = (uint8_t)(payload[1] >> 1 & 0x3Fu);
	p->more = payload[1] & 1u;
}

void ule_nonce(uint8_t nonce[ULE_NONCE_LEN], const uint8_t rfpi[5],
	       uint16_t number, uint64_t counter, int up)
{
	unsigned i;

	nonce[0] = 0;
	for (i = 0; i < 6u; i++)
		nonce[1u + i] = (uint8_t)(counter >> (40u - 8u * i));
	nonce[7] = (uint8_t)((unsigned)rfpi[3] << 1 | rfpi[4] >> 7);
	nonce[8] = (uint8_t)((rfpi[4] & 0xF8u) << 1);
	nonce[9] = (uint8_t)(number >> 8);
	nonce[10] = (uint8_t)number;
	nonce[11] = up ? 0x87 : 0x07;
	nonce[12] = 0;
}

/* Counter block i, encrypted. */
static void ctr(const uint8_t key[ULE_KEY_LEN],
		const uint8_t nonce[ULE_NONCE_LEN], size_t i, uint8_t out[16])
{
	uint8_t a[16];

	a[0] = 0x01;
	memcpy(a + 1, nonce, ULE_NONCE_LEN);
	a[14] = (uint8_t)(i >> 8);
	a[15] = (uint8_t)i;
	dect_aes128(key, a, out);
}

static void crypt(const uint8_t key[ULE_KEY_LEN],
		  const uint8_t nonce[ULE_NONCE_LEN], uint8_t *p, size_t n)
{
	uint8_t k[16];
	size_t i;

	for (i = 0; i < n; i++) {
		if (!(i % 16u))
			ctr(key, nonce, i / 16u + 1u, k);
		p[i] ^= k[i % 16u];
	}
}

/* The encrypted MIC of the plain text. */
static void mac(const uint8_t key[ULE_KEY_LEN],
		const uint8_t nonce[ULE_NONCE_LEN], const uint8_t *p, size_t n,
		uint8_t mic[ULE_MIC_LEN])
{
	uint8_t x[16], k[16];
	size_t i;

	x[0] = 0x09;
	memcpy(x + 1, nonce, ULE_NONCE_LEN);
	x[14] = (uint8_t)(n >> 8);
	x[15] = (uint8_t)n;
	dect_aes128(key, x, x);
	for (i = 0; i < n; i++) {
		x[i % 16u] ^= p[i];
		if (i % 16u == 15u || i + 1u == n)
			dect_aes128(key, x, x);
	}
	ctr(key, nonce, 0, k);
	for (i = 0; i < ULE_MIC_LEN; i++)
		mic[i] = x[i] ^ k[i];
}

void ule_ccm_seal(const uint8_t key[ULE_KEY_LEN],
		  const uint8_t nonce[ULE_NONCE_LEN], uint8_t *p, size_t n,
		  uint8_t mic[ULE_MIC_LEN])
{
	mac(key, nonce, p, n, mic);
	crypt(key, nonce, p, n);
}

int ule_ccm_open(const uint8_t key[ULE_KEY_LEN],
		 const uint8_t nonce[ULE_NONCE_LEN], uint8_t *p, size_t n,
		 const uint8_t mic[ULE_MIC_LEN])
{
	uint8_t want[ULE_MIC_LEN], diff = 0;
	unsigned i;

	crypt(key, nonce, p, n);
	mac(key, nonce, p, n, want);
	for (i = 0; i < ULE_MIC_LEN; i++)
		diff |= want[i] ^ mic[i];
	return diff ? -1 : 0;
}

enum ule_sec_result ule_sec_rx(struct ule_sec *s, const uint8_t rfpi[5],
			       uint16_t number, const uint8_t *payload,
			       size_t *n)
{
	uint8_t nonce[ULE_NONCE_LEN];
	struct ule_pkt p;

	if (!s->have_key)
		return ULE_SEC_NO_KEY;
	ule_pkt_parse(payload, &p);
	if (p.n > ULE_PKT_DATA_MAX) {
		s->open = 0;
		return ULE_SEC_FORM;
	}
	/* a first packet, or not the one expected: a message starts here */
	if (!s->open || p.seq != (s->next & SEQ_MASK)) {
		s->first = s->rx + ((p.seq - s->rx) & SEQ_MASK);
		s->next = s->first;
		s->len = 0;
		s->open = 1;
	}
	if (s->len + p.n > sizeof(s->buf)) {
		s->open = 0;
		return ULE_SEC_FORM;
	}
	memcpy(s->buf + s->len, payload + ULE_PKT_HDR, p.n);
	s->len += p.n;
	s->next++;
	if (p.more)
		return ULE_SEC_MORE;
	s->open = 0;
	if (s->len <= ULE_MIC_LEN)
		return ULE_SEC_FORM;
	s->len -= ULE_MIC_LEN;
	ule_nonce(nonce, rfpi, number, s->first, 1);
	if (ule_ccm_open(s->key, nonce, s->buf, s->len, s->buf + s->len)) {
		s->bad++;
		return ULE_SEC_MIC;
	}
	s->rx = s->next;
	s->bad = 0;
	*n = s->len;
	return ULE_SEC_MSG;
}

int ule_sec_tx(struct ule_sec *s, const uint8_t rfpi[5], uint16_t number,
	       const uint8_t *plain, size_t n, uint8_t *payload)
{
	uint8_t nonce[ULE_NONCE_LEN];
	uint8_t *data = payload + ULE_PKT_HDR;

	if (!s->have_key || !n || n > ULE_TX_PLAIN_MAX)
		return -1;
	memset(payload, 0, ULE_PKT_HDR + ULE_PKT_DATA_MAX + 2u);
	payload[0] = (uint8_t)s->tx;
	payload[1] = (uint8_t)((s->tx >> 1 & 0x80u) | (n + ULE_MIC_LEN) << 1);
	memcpy(data, plain, n);
	ule_nonce(nonce, rfpi, number, s->tx, 0);
	ule_ccm_seal(s->key, nonce, data, n, data + n);
	s->tx++;
	return 0;
}
