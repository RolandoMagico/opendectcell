/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The STUB's ULE primitives and the vendor-format payload records
 * (ule_mail.h, docs/ule-stub-mails.md [CR 7590AX/A-0013, A-0014]).
 */
#include "ule_mail.h"
#include "ule_sec.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define ULE_PRIM_CAPS		0xF602u	/* contact answer and status */
#define ULE_CAPS_LEN		23u
#define ULE_RX_LEN		47u	/* P0-P46 */
#define ULE_CONF_LEN		7u	/* P0-P6 */
#define ULE_TX_LEN		53u
#define ULE_LU10_TX_LEN		66u
#define ULE_DROP_LEN		8u
#define ULE_PMID_LEN		4u
#define ULE_PAGE_LEN		3u
#define ULE_PAGE_KIND		0x0Au
#define ULE_DROP_FLAGS		0x08u	/* assumed: drop the queued data */
#define ULE_LU10_FILL		0xF0u

#define ULE_HOST_TASK		0x22u
#define ULE_STUB_TASK		0x02u

static uint16_t le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (unsigned)p[1] << 8);
}

static void put_le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

int ule_caps_decode(const struct dect_mail *m, struct ule_caps *c)
{
	const uint8_t *p = m->param;

	if (m->prim != ULE_PRIM_CAPS || m->param_len < ULE_CAPS_LEN)
		return -1;
	c->dect_state = p[2];
	c->secure = (p[12] >> 5) & 1u;
	c->queue = le16(p + 13);
	c->own_first = le16(p + 15);
	c->own_count = le16(p + 17);
	c->etsi_first = le16(p + 19);
	c->etsi_count = le16(p + 21);
	return 0;
}

int ule_rx_decode(const struct dect_mail *m, struct ule_rx *r)
{
	const uint8_t *p = m->param;

	if (m->prim != ULE_PRIM_RX_DATA || m->param_len < ULE_RX_LEN)
		return -1;
	r->flags = p[1];
	r->payload = p + 2;
	r->id = le16(p + 42);
	memcpy(r->pmid, p + 44, 3);
	return 0;
}

int ule_conf_decode(const struct dect_mail *m, struct ule_conf *c)
{
	const uint8_t *p = m->param;

	if (m->prim != ULE_PRIM_TX_CONF || m->param_len < ULE_CONF_LEN)
		return -1;
	c->status = p[1];
	c->job = le16(p + 2);
	memcpy(c->pmid, p + 4, 3);
	return 0;
}

int ule_lu10_decode(const struct dect_mail *m, struct ule_lu10 *l)
{
	if (m->prim != ULE_PRIM_LU10_RX || m->param_len < 2u)
		return -1;
	l->link = m->param[0];
	l->counter = m->param[1];
	l->pdu = m->param + 2;
	l->pdu_len = m->param_len - 2u;
	return 0;
}

int ule_rec_next(const uint8_t *p, size_t n, size_t *off, struct ule_rec *r)
{
	size_t o = *off;
	uint16_t type;
	uint8_t len;

	if (o + 4u > n)
		return 0;
	len = p[o];
	type = (uint16_t)((unsigned)p[o + 1] << 8 | p[o + 2]);
	if (!type || len > ULE_REC_DATA_MAX || o + 4u + len > n)
		return 0;
	r->len = len;
	r->type = type;
	r->extra = p[o + 3];
	r->data = p + o + 4;
	*off = o + 4u + len;
	return 1;
}

int ule_rec_put(uint8_t *p, size_t cap, size_t *off, uint16_t type,
		uint8_t extra, const uint8_t *data, uint8_t len)
{
	size_t o = *off;
	size_t lim = cap < ULE_PAYLOAD_TX_MAX ? cap : ULE_PAYLOAD_TX_MAX;

	if (!type || len > ULE_REC_DATA_MAX || o + 4u + len > lim)
		return -1;
	p[o] = len;
	p[o + 1] = (uint8_t)(type >> 8);
	p[o + 2] = (uint8_t)type;
	p[o + 3] = extra;
	if (len)
		memcpy(p + o + 4, data, len);
	*off = o + 4u + len;
	return 0;
}

static const struct {
	uint16_t type;
	const char *name;
} type_names[] = {
	{ 0x01, "stay-awake" },		{ 0x02, "device-state" },
	{ 0x03, "date-time" },		{ 0x04, "sleep-time" },
	{ 0x05, "update-available" },	{ 0x06, "firmware-version" },
	{ 0x07, "interface-version" },	{ 0x08, "data-check" },
	{ 0x0A, "product-name" },	{ 0x0C, "paging-setting" },
	{ 0x0D, "device-name" },	{ 0x0E, "rfpi-on-move" },
	{ 0x10, "device-description" },	{ 0x11, "device-data" },
	{ 0x20, "temperature" },	{ 0x23, "meter-readings" },
	{ 0x24, "statistics-request" },	{ 0x25, "statistics-setting" },
	{ 0x26, "statistics-data" },	{ 0x28, "switch-initial-data" },
	{ 0x29, "environment-readings" }, { 0x2A, "switch-sound-event" },
	{ 0x34, "supply-statistics-request" },
	{ 0x35, "supply-statistics-setting" },
	{ 0x36, "supply-statistics-data" },
	{ 0x40, "switch-230v" },	{ 0x50, "switch-default-state" },
	{ 0x51, "switch-led" },		{ 0x52, "switch-lock" },
	{ 0x60, "switch-rule-standby-off" },
	{ 0x61, "switch-rule-countdown" },
	{ 0x62, "switch-rule-sound" },	{ 0x81, "schedules" },
	{ 0x90, "radiator-state" },	{ 0x92, "radiator-temperatures" },
	{ 0x93, "radiator-holiday" },	{ 0x94, "radiator-parameters" },
	{ 0x95, "button-state" },	{ 0x97, "button-display-setting" },
	{ 0x99, "button-display-management" },
	{ 0x9A, "button-display-multistate" },
	{ 0x9B, "radiator-adaptive-heating" },
	{ 0x9C, "temperature-sensor" },	{ 0x9D, "radiator-limits" },
	{ 0xA0, "data-block" },
};

const char *ule_type_name(uint16_t type)
{
	size_t i;

	for (i = 0; i < sizeof(type_names) / sizeof(type_names[0]); i++)
		if (type_names[i].type == type)
			return type_names[i].name;
	return NULL;
}

static void mail_init(struct dect_mail *m, uint16_t prim, uint16_t len)
{
	memset(m, 0, sizeof(*m));
	m->src = ULE_HOST_TASK;
	m->dst = ULE_STUB_TASK;
	m->prim = prim;
	m->param_len = len;
}

void ule_enc_pmid(struct dect_mail *m, const uint8_t pmid[3], int add)
{
	mail_init(m, ULE_PRIM_PMID, ULE_PMID_LEN);
	memcpy(m->param, pmid, 3);
	m->param[3] = add ? 1u : 0u;
}

int ule_enc_data(struct dect_mail *m, uint16_t job, const uint8_t *payload,
		 size_t len, const uint8_t pmid[3], uint16_t devno,
		 uint8_t flags)
{
	if (len > ULE_PAYLOAD_LEN)
		return -1;
	mail_init(m, ULE_PRIM_TX_DATA, ULE_TX_LEN);
	put_le16(m->param + 1, job);
	if (len)
		memcpy(m->param + 7, payload, len);
	memcpy(m->param + 47, pmid, 3);
	put_le16(m->param + 50, devno);
	/* the vendor clears the page flag in what goes to the STUB */
	m->param[52] = (uint8_t)(flags & ~ULE_TX_FLAG_PAGE);
	return 0;
}

void ule_enc_drop(struct dect_mail *m, const uint8_t pmid[3], uint16_t devno)
{
	mail_init(m, ULE_PRIM_DROP, ULE_DROP_LEN);
	memcpy(m->param, pmid, 3);
	m->param[3] = ULE_DROP_FLAGS;
	put_le16(m->param + 6, devno);
}

void ule_enc_page(struct dect_mail *m, uint16_t devno)
{
	mail_init(m, ULE_PRIM_PAGE, ULE_PAGE_LEN);
	m->param[0] = ULE_PAGE_KIND;
	m->param[1] = (uint8_t)(devno >> 8);	/* big-endian here */
	m->param[2] = (uint8_t)devno;
}

struct out {
	char  *buf;
	size_t cap;
	size_t n;
};

static void outf(struct out *o, const char *fmt, ...)
{
	va_list ap;
	int w;

	if (o->n + 1u >= o->cap)
		return;
	va_start(ap, fmt);
	w = vsnprintf(o->buf + o->n, o->cap - o->n, fmt, ap);
	va_end(ap);
	if (w < 0)
		return;
	o->n += (size_t)w;
	if (o->n >= o->cap)
		o->n = o->cap - 1u;
}

static void out_pmid(struct out *o, const uint8_t pmid[3], int show_ids)
{
	if (show_ids)
		outf(o, " pmid %02x%02x%02x", pmid[0], pmid[1], pmid[2]);
	else
		outf(o, " pmid [hidden]");
}

static void out_records(struct out *o, const uint8_t *p, size_t n)
{
	struct ule_rec r;
	size_t off = 0, i;
	const char *name;

	while (ule_rec_next(p, n, &off, &r)) {
		name = ule_type_name(r.type);
		outf(o, " [%04x", r.type);
		if (name)
			outf(o, " %s", name);
		if (r.extra)
			outf(o, " x%02x", r.extra);
		outf(o, ":");
		for (i = 0; i < r.len; i++)
			outf(o, " %02x", r.data[i]);
		outf(o, "]");
	}
	if (off < n && p[off])
		outf(o, " rest@%u", (unsigned)off);
}

size_t ule_describe(const struct dect_mail *m, int show_ids, char *buf,
		    size_t cap)
{
	struct out o = { buf, cap, 0 };
	struct ule_caps c;
	struct ule_rx r;
	struct ule_conf cf;
	struct ule_lu10 l;
	struct ule_pkt pk;

	if (!cap)
		return 0;
	buf[0] = '\0';
	if (!ule_caps_decode(m, &c)) {
		outf(&o, "ule: caps queue %u, vendor TPUI 0x%04x +%u, "
		     "ETSI TPUI 0x%04x +%u, state 0x%02x, secure %u",
		     c.queue, c.own_first, c.own_count, c.etsi_first,
		     c.etsi_count, c.dect_state, c.secure);
	} else if (!ule_rx_decode(m, &r)) {
		outf(&o, "ule: rx data id 0x%04x flags 0x%02x", r.id, r.flags);
		out_pmid(&o, r.pmid, show_ids);
		/* encrypted: only the packet's header can be read */
		ule_pkt_parse(r.payload, &pk);
		if (r.flags & ULE_RX_CONTROL)
			outf(&o, " control");
		else
			outf(&o, " seq %u, %u bytes%s", pk.seq, pk.n,
			     pk.more ? ", more follows" : "");
	} else if (!ule_conf_decode(m, &cf)) {
		outf(&o, "ule: tx conf job 0x%04x status 0x%02x%s", cf.job,
		     cf.status, cf.status & ULE_CONF_ERROR ? " (error?)" : "");
		out_pmid(&o, cf.pmid, show_ids);
	} else if (!ule_lu10_decode(m, &l)) {
		outf(&o, "ule: rx lu10 link %u counter %u, %u bytes", l.link,
		     l.counter, (unsigned)l.pdu_len);
	} else {
		switch (m->prim) {
		case ULE_PRIM_RX_DATA:
		case ULE_PRIM_TX_CONF:
			outf(&o, "ule: prim %04x too short (%u bytes)",
			     m->prim, m->param_len);
			break;
		case ULE_PRIM_TX_DATA:
		case ULE_PRIM_DROP:
		case ULE_PRIM_PMID:
		case ULE_PRIM_LU10_TX:
		case ULE_PRIM_PAGE:
			outf(&o, "ule: host prim %04x, %u bytes", m->prim,
			     m->param_len);
			break;
		default:
			return 0;
		}
	}
	return o.n;
}

size_t ule_describe_records(const uint8_t *p, size_t n, char *buf,
			    size_t cap)
{
	struct out o = { buf, cap, 0 };

	if (!cap)
		return 0;
	buf[0] = '\0';
	out_records(&o, p, n);
	return o.n;
}
