/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The encryption of a ULE device's short data (docs/ule-stub-mails.md §16
 * [CR 7590AX/A-0019 §B]): packets of a 0x0152, put together into a message,
 * checked and decrypted with AES-128-CCM (4-byte MIC, 2-byte length, no
 * associated data). No I/O, no daemon state; tested by tests/test_ule.c.
 */
#ifndef OPENDECTCELL_ULE_SEC_H
#define OPENDECTCELL_ULE_SEC_H

#include <stddef.h>
#include <stdint.h>

#define ULE_KEY_LEN		16u
#define ULE_NONCE_LEN		13u
#define ULE_MIC_LEN		4u
#define ULE_PKT_HDR		2u
#define ULE_PKT_DATA_MAX	36u	/* data bytes in one packet */
#define ULE_TX_PLAIN_MAX	(ULE_PKT_DATA_MAX - ULE_MIC_LEN)	/* in one packet */
#define ULE_MSG_MAX		512u	/* a message with its MIC; our limit */
#define ULE_RX_CONTROL		0x10u	/* 0x0152 P1 bit 4: a control packet */

/* One device. All zero: no key, nothing received or sent. */
struct ule_sec {
	uint8_t  key[ULE_KEY_LEN];
	int      have_key;
	uint64_t tx;		/* the counter of the next packet we send */
	uint64_t rx;		/* the counter of the next message's first packet */
	uint64_t first, next;	/* the message under way: its first, the next packet */
	size_t   len;		/* ... bytes so far */
	int      open;
	unsigned bad;		/* messages with a wrong MIC since the last good one */
	uint8_t  buf[ULE_MSG_MAX];
};

/* The packet header. n over ULE_PKT_DATA_MAX is possible; check it. */
struct ule_pkt {
	uint16_t seq;		/* 9 bits: the counter's low ones */
	uint8_t  n;
	uint8_t  more;
};

enum ule_sec_result {
	ULE_SEC_MSG = 0,	/* a message: decrypted, its MIC right */
	ULE_SEC_MORE,		/* another packet follows */
	ULE_SEC_FORM,		/* too long or too short: dropped */
	ULE_SEC_MIC,		/* the MIC is wrong: dropped */
	ULE_SEC_NO_KEY,
};

/* A new key, from the authentication: both counters start at 0. */
void ule_sec_key(struct ule_sec *s, const uint8_t key[ULE_KEY_LEN]);

void ule_pkt_parse(const uint8_t *payload, struct ule_pkt *p);

/* up: device to base. number: the device number, the PMID's low 16 bits. */
void ule_nonce(uint8_t nonce[ULE_NONCE_LEN], const uint8_t rfpi[5],
	       uint16_t number, uint64_t counter, int up);

/* n bytes in place, then the MIC; `ule_ccm_open` 0 if the MIC is right. */
void ule_ccm_seal(const uint8_t key[ULE_KEY_LEN],
		  const uint8_t nonce[ULE_NONCE_LEN], uint8_t *p, size_t n,
		  uint8_t mic[ULE_MIC_LEN]);
int ule_ccm_open(const uint8_t key[ULE_KEY_LEN],
		 const uint8_t nonce[ULE_NONCE_LEN], uint8_t *p, size_t n,
		 const uint8_t mic[ULE_MIC_LEN]);

/*
 * The 40-byte payload of a 0x0152. On ULE_SEC_MSG the plain text is
 * s->buf, *n bytes. The counter moves on only then, and only forwards, so
 * neither a forged nor a repeated packet changes anything.
 */
enum ule_sec_result ule_sec_rx(struct ule_sec *s, const uint8_t rfpi[5],
			       uint16_t number, const uint8_t *payload,
			       size_t *n);

/*
 * A message to the device, n bytes, as the one packet of a 0x015C: 40 bytes
 * in payload. Uses up one counter value, whatever becomes of the packet: a
 * value never serves twice. -1 without a key or if n does not fit.
 */
int ule_sec_tx(struct ule_sec *s, const uint8_t rfpi[5], uint16_t number,
	       const uint8_t *plain, size_t n, uint8_t *payload);

#endif
