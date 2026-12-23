/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The STUB's ULE primitives and the payload records of the vendor-format
 * devices: encode and decode only. No I/O, no daemon state; tested by
 * tests/test_ule.c. The facts are in docs/ule-stub-mails.md
 * [CR 7590AX/A-0013, A-0014]; 0x0152, 0x015F and 0xF602 seen on the wire,
 * the others analysed only;
 * the design is docs/ule-layer.md.
 *
 * Byte order: 16-bit STUB parameters are little-endian, except the device
 * number in 0x0300 (big-endian); fields inside the payload records are
 * big-endian. A PMID is kept as its three parameter bytes, in mail order.
 */
#ifndef OPENDECTCELL_ULE_MAIL_H
#define OPENDECTCELL_ULE_MAIL_H

#include <stddef.h>
#include <stdint.h>

#include "dect_mail.h"

#define ULE_PRIM_RX_DATA	0x0152u	/* C->H: short data from a device */
#define ULE_PRIM_LU10_TX	0x0159u	/* H->C: LU10 PDU */
#define ULE_PRIM_LU10_RX	0x015Au	/* C->H: LU10 PDU */
#define ULE_PRIM_TX_DATA	0x015Cu	/* H->C: short data to a device */
#define ULE_PRIM_TX_CONF	0x015Du	/* C->H: confirms a 0x015C */
#define ULE_PRIM_DROP		0x015Eu	/* H->C: before removing a device */
#define ULE_PRIM_PMID		0x015Fu	/* H->C: enter or remove a PMID */
#define ULE_PRIM_PAGE		0x0300u	/* H->C: paging, P0 0x0A = ULE */

#define ULE_PAYLOAD_LEN		40u	/* short data, both ways */
#define ULE_PAYLOAD_TX_MAX	38u	/* what a host fills when sending */
#define ULE_REC_DATA_MAX	34u	/* longest record data */
#define ULE_LU10_PDU_LEN	64u
#define ULE_TX_FLAG_PAGE	0x04u	/* 0x015C P52 bit 2: also page */
#define ULE_TX_RESERVE		2u	/* places a host leaves free in the queue */
#define ULE_TX_WAIT_MS		15000u	/* ours: how long a 0x015D may take */
#define ULE_ASK_MS		3000u	/* ours: after a plug's first message */
#define ULE_TEMP_MS		300000u	/* ours: a temperature is old then */
#define ULE_RULE_TRIES		3u	/* the same for its standby rule */
#define ULE_CLEAR_MS		30000u	/* ours: how long the answer after a deletion may take */
#define ULE_LED_TRIES		3u	/* as for the standby rule */
#define ULE_TEMP_TRIES		3u	/* unanswered: it has no sensor */
#define ULE_CMD_WAIT_MS		20000u	/* ours: then a command expires */
#define ULE_SLEEP_MIN		15u	/* ours: sleep time of a device that says none */
#define ULE_SLEEP_MIN_MAX	120u	/* ours: we wait for none longer */
#define ULE_ONCE_MS		600000u	/* ours: step 2 is not repeated before */
#define ULE_START_MS		1000u	/* ours: between two sets of start records */
#define ULE_TIME_ONCE_MS	60000u	/* ours: a question this soon is not answered */
#define ULE_STEP2_MS		3000u	/* ours: no values so long after the query */
#define ULE_TAKEN_MS		60000u	/* ours: past the round of the delivery */
#define ULE_PLAN_MS		60000u	/* ours: how long an answer to ule-plan may take */
#define ULE_TIME_OLD_MS		60000u	/* a waiting time is sent anew then */
#define ULE_TX_FLAG_MORE	0x01u	/* 0x015C P52 bit 0: more jobs wait */
#define ULE_DROP_MORE		0x01u	/* 0x015E P3 bit 0: more follows (assumed) */
#define ULE_DROP_JOBS		0x08u	/* bit 3: the device's jobs are dropped */
#define ULE_CONF_DROPPED	0x08u	/* 0x015D P1 bit 3: the device's jobs are gone */

/* The ULE figures of a 23-byte 0xF602. */
struct ule_caps {
	uint8_t  dect_state;	/* P2 */
	uint8_t  secure;	/* P12 bit 5 */
	uint16_t queue;		/* P13-P14: the STUB's data queue, entries */
	uint16_t own_first;	/* P15-P16: vendor-format TPUI range */
	uint16_t own_count;	/* P17-P18 */
	uint16_t etsi_first;	/* P19-P20: ETSI ULE TPUI range */
	uint16_t etsi_count;	/* P21-P22 */
};

/* 0x0152: short data from a device. payload points into the mail. */
struct ule_rx {
	uint8_t        flags;	/* P1 */
	const uint8_t *payload;	/* P2-P41 */
	uint16_t       id;	/* P42-P43 */
	uint8_t        pmid[3];	/* P44-P46 */
};

/* 0x015D: the STUB's answer to a 0x015C. */
struct ule_conf {
	uint8_t  status;	/* P1; only 0 is delivered [CR 7590AX/A-0024 §2] */
	uint16_t job;		/* P2-P3 */
	uint8_t  pmid[3];	/* P4-P6 */
};

/* 0x015A: an LU10 PDU from a device. pdu points into the mail. */
struct ule_lu10 {
	uint8_t        link;
	uint8_t        counter;
	const uint8_t *pdu;
	size_t         pdu_len;
};

/* One record of a vendor-format payload. data points into the payload. */
struct ule_rec {
	uint8_t        len;
	uint16_t       type;
	uint8_t        extra;
	const uint8_t *data;
};

/* 0 on success, -1 if m is not that primitive or too short. */
int ule_caps_decode(const struct dect_mail *m, struct ule_caps *c);
int ule_rx_decode(const struct dect_mail *m, struct ule_rx *r);
int ule_conf_decode(const struct dect_mail *m, struct ule_conf *c);
int ule_lu10_decode(const struct dect_mail *m, struct ule_lu10 *l);

/*
 * The next record of payload p (n bytes) from *off, which it advances.
 * 1: a record in r; 0: the end (type 0, a length over 34, or not enough
 * bytes left).
 */
int ule_rec_next(const uint8_t *p, size_t n, size_t *off, struct ule_rec *r);

/*
 * Append a record at *off of p (cap bytes, at most ULE_PAYLOAD_TX_MAX
 * used). 0 on success, -1 if it does not fit or len is over 34.
 */
int ule_rec_put(uint8_t *p, size_t cap, size_t *off, uint16_t type,
		uint8_t extra, const uint8_t *data, uint8_t len);

/* The vendor's name for a record type, or NULL if not known. */
const char *ule_type_name(uint16_t type);

/* Host -> chip mails, from task 0x22 to the STUB's task 0x02. */
void ule_enc_pmid(struct dect_mail *m, const uint8_t pmid[3], int add);
/* -1 if len is over ULE_PAYLOAD_LEN; the rest of the payload is zero */
int ule_enc_data(struct dect_mail *m, uint16_t job, const uint8_t *payload,
		 size_t len, const uint8_t pmid[3], uint16_t devno,
		 uint8_t flags);
/* flags: ULE_DROP_JOBS, with ULE_DROP_MORE if a job follows at once */
void ule_enc_drop(struct dect_mail *m, const uint8_t pmid[3],
		  uint16_t devno, uint8_t flags);
void ule_enc_page(struct dect_mail *m, uint16_t devno);

/*
 * One log line for a ULE mail (0xF602 too), without a newline. show_ids 0
 * hides PMIDs. 0 if m is no ULE mail, else the length written (truncated
 * to cap - 1).
 */
size_t ule_describe(const struct dect_mail *m, int show_ids, char *buf,
		    size_t cap);

/* The records of a decrypted message as text, with a leading blank each. */
size_t ule_describe_records(const uint8_t *p, size_t n, char *buf,
			    size_t cap);

#endif
