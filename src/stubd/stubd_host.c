// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * dect-stubd, host of the base stack: the callbacks struct dect_base asks its host for
 * (store, send, random, clock, events), the subscription store and the handset keys written into
 * the chip, roaming fetch, stored capabilities, the park and its read-back. Moved out of
 * dect-stubd.c unchanged.
 */
#define _POSIX_C_SOURCE 200809L
#include "stubd_internal.h"

/* ---- GAP registration: drive the host C-plane stack over the STUB ---- */

/*
 * Fill buf with n random bytes from the kernel. RAND_F, RS and the base's challenges come from here: if the
 * kernel cannot give random numbers the daemon stops rather than hand out guessable ones (security review
 * 2026-11-02, L-1: it used to fall back to a clock-seeded generator without a word).
 */
static void gen_rand(struct stubd *s, uint8_t *buf, size_t n)
{
	size_t got = 0;

	/* the file the daemon opened (/dev/urandom; the tests' fixed bytes) first, then the kernel's call */
	if (s->rand_fd >= 0 && read(s->rand_fd, buf, n) == (ssize_t)n)
		return;
	while (got < n) {
		ssize_t r = getrandom(buf + got, n - got, 0);

		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0) {
			fprintf(stderr, "dect-stubd: no random numbers (%s); stopping\n", strerror(errno));
			_exit(70);
		}
		got += (size_t)r;
	}
}

/*
 * The chip subscription slot this run is working with.
 *
 * Resolution order: -a subslot=N, else the slot the store was saved with,
 * else DECT_MM_REG_SLOT.
 *
 * This must NOT go through dect_mm_sub_slot(). MM only learns the slot in
 * reg_start(), which runs on connection-up, while send_subscription() runs
 * from the poll loop as soon as the session is up -- before any handset has
 * connected. Reading it from MM therefore returned the default 1 for every
 * handset, so all three UAKs were written to chip slot 1, overwriting each
 * other, while the log cheerfully printed the stored slot from the record.
 * Measured 2026-10-24: "restored subscription for slot 2" immediately
 * followed by "cleared chip subscription slots other than 1".
 */
uint8_t stubd_sub_slot(const struct stubd *s)
{
	return (uint8_t)dect_base_slot(&s->base, s->base.cur);
}

/* Handset i became current: its file, and its warnings not given yet. */
static void hs_took(struct stubd *s, unsigned i)
{
	s->sub_path = s->hs[i].path;
}

/* Handset i's record as the working copy, at start (dect_base_load()). */
void hs_load(struct stubd *s, unsigned i)
{
	dect_base_load(&s->base, i);
	hs_took(s, i);
}

/* The library made another handset current: its file, and say so. */
static void hs_switched(struct stubd *s, const char *why)
{
	hs_took(s, s->base.cur);
	printf("sub: now serving %s (slot %u)%s\n", s->sub_path,
	       stubd_sub_slot(s), why);
}

/* dect_base's switched(): the library made another handset current. */
static void base_switched(void *ctx, const char *why)
{
	hs_switched(ctx, why);
}

static void sub_save(struct stubd *s)
{
	struct sub_record r;
	int fd;

	if (!s->sub_path || !s->base.rec.uak_valid)
		return;
	memset(&r, 0, sizeof(r));
	r.magic = SUB_MAGIC;
	r.slot = stubd_sub_slot(s);
	memcpy(r.uak, s->base.rec.uak, DECT_MM_UAK_LEN);
	r.magic = SUB_MAGIC2;
	/* the current handset's identity; the link MM may serve another */
	if (s->base.rec.port_id_len) {
		r.port_id_len = (uint8_t)s->base.rec.port_id_len;
		memcpy(r.port_id, s->base.rec.port_id, sizeof(r.port_id));
	} else {
		r.port_id_len = (uint8_t)s->base.main_link.link.mm.port_id_len;
		memcpy(r.port_id, s->base.main_link.link.mm.port_id, sizeof(r.port_id));
	}
	r.cc_port_id_len = (uint8_t)s->base.rec.cc_port_id_len;
	memcpy(r.cc_port_id, s->base.rec.cc_port_id, sizeof(r.cc_port_id));
	r.cc_fixed_id_len = (uint8_t)s->base.rec.cc_fixed_id_len;
	memcpy(r.cc_fixed_id, s->base.rec.cc_fixed_id, sizeof(r.cc_fixed_id));

	/*
	 * Replace the store atomically: write a temporary file beside it,
	 * fsync it, rename it over the store, then fsync the directory. The
	 * record holds the UAK, and losing it means re-registering the handset
	 * by hand. It used to be truncated and rewritten in place, so a crash,
	 * a full overlay or a power cut mid-write destroyed the old record
	 * before the new one existed. fchmod() because O_CREAT's mode does not
	 * touch a temporary file left over from an earlier attempt. Found by
	 * the second external review, the clean-room record/an external review-1-24102026.md,
	 * finding 6.
	 */
	{
		char tmp[512], dir[512];
		char *slash;
		int ok;

		if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", s->sub_path) >=
		    sizeof(tmp)) {
			printf("sub: path too long: %s\n", s->sub_path);
			return;
		}
		fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (fd < 0) {
			printf("sub: cannot write %s: %s\n", tmp, strerror(errno));
			return;
		}
		ok = fchmod(fd, 0600) == 0 &&
		     write(fd, &r, sizeof(r)) == (ssize_t)sizeof(r) &&
		     fsync(fd) == 0;
		if (close(fd) != 0)
			ok = 0;
		if (!ok || rename(tmp, s->sub_path) != 0) {
			printf("sub: could not save %s (%s); the old record "
			       "is untouched\n", s->sub_path, strerror(errno));
			unlink(tmp);
			return;
		}
		snprintf(dir, sizeof(dir), "%s", s->sub_path);
		slash = strrchr(dir, '/');
		if (slash) {
			*(slash == dir ? slash + 1 : slash) = '\0';
			fd = open(dir, O_RDONLY);
			if (fd >= 0) {
				(void)fsync(fd);
				close(fd);
			}
		}
		printf("sub: subscription saved to %s\n", s->sub_path);
		if (s->base.cur < s->base.n_hs) {
			s->base.loaded[s->base.cur] = 1;	/* it exists now */
			s->base.absent[s->base.cur] = 0;	/* and is no longer free */
		}
	}
}

/* dect_base's save(): the current handset's file (dect_base.h). */
static void base_save(void *ctx, unsigned i, const struct dect_hs_rec *r)
{
	(void)i;
	(void)r;		/* the working copy, which sub_save() writes */
	sub_save(ctx);
}

/* dect_base's send(): the control-slot queue (send_mail()). */
static int base_send(void *ctx, const struct dect_mail *m)
{
	struct stubd *s = ctx;
	int r = send_mail(s, (unsigned int)s->tx_slot, m);

	if (s->verbose)
		log_mail(m, "tx M", s->show_params);
	return r;
}

/* dect_base's random(): /dev/urandom (gen_rand()). */
static void base_random(void *ctx, uint8_t *out, size_t n)
{
	gen_rand(ctx, out, n);
}

/* dect_base's log(): standard output, which procd puts in the syslog. */
static void base_log(void *ctx, const char *line)
{
	(void)ctx;
	printf("%s\n", line);
}

/* dect_base's install(): every handset this box serves (send_subscription()). */
static void base_install(void *ctx)
{
	send_subscription(ctx);
}

/* dect_base's event(): to the bridge's client. */
static void base_event(void *ctx, struct dect_ctl_out *o)
{
	ctl_send_bridge(ctx, o);
}

/* dect_base's pump(): the link's queued frames to the control slot. */
static void base_pump(void *ctx, struct dect_base_link *bl)
{
	struct stubd *s = ctx;
	unsigned k;

	if (bl == &s->base.main_link) {
		pump_lapc(s);
		return;
	}
	for (k = 0; k < SIDE_MAX; k++)
		if (s->side[k].bl == bl)
			side_pump(s, &s->side[k]);
}

/* dect_base's lanes(): the audio channels a new call can count on. */
static int base_lanes(void *ctx, int p)
{
	struct stubd *s = ctx;

	return lanes_available(s, p >= 0 ? &s->side[p] : NULL);
}

static void base_switched(void *ctx, const char *why);

static void base_cap_learned(void *ctx, unsigned i);

/*
 * The FRITZ!Smart devices' registration values [CR 7590AX/A-0016 §1, §5]:
 * the manufacturer code, the two fixed authentication codes (a flag of
 * unknown place in the request chooses the second, so both are tried) and
 * the contents of element 0x78 in the accept. They belong in the device
 * profile of docs/ule-layer.md, U5.
 */
static const struct dect_mm_ule_cfg ule_fritz = {
	.enabled = 1,
	.emc = { 0x0B, 0x74 },
	.n_ac = 2,
	.ac = { { 0x00, 0x00, 0x00, 0x00 }, { 0xFF, 0xFF, 0x00, 0x00 } },
	.model = { 0x0B, 0x74, 0x01 },
	.model_len = 3,
	/*
	 * In LOCATE-ACCEPT [CR 7590AX/A-0017 §1]: sub-element 03 with two values
	 * of the stock base's configuration we do not have; bit 7 of the
	 * second byte says it has no valid version (assumed).
	 */
	.prop = { 0x81, 0x0B, 0x74, 0x03, 0x04, 0x00, 0x80, 0x00, 0x00 },
	.prop_len = 9,
	.mark = 0x05,		/* [CR 7590AX/A-0021 §C] */
};

static const char *ule_path(const struct stubd *s)
{
	return s->audio.ule_store ? s->audio.ule_store : ULE_STORE_PATH;
}

/* Enter the device's PMID in the chip (0x015F). */
static int ule_pmid_mail(struct stubd *s, const struct ule_dev *d, int add)
{
	struct dect_mail m;
	uint8_t pmid[3];

	ule_dev_pmid(d, pmid);
	ule_enc_pmid(&m, pmid, add);
	return base_send(s, &m);
}

/* Nothing known of device i: at the start, and when it enrols. */
static void ule_state_clear(struct stubd *s, unsigned i)
{
	struct ule_state *st = &s->ule_state[i];

	memset(st, 0, sizeof(*st));
	st->on = st->want = st->held = st->told = -1;
	st->start_due = 1;
}

/* The wait for a commanded state ends: what the plug said last counts. */
static void ule_want_end(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];
	const int8_t held = st->held;

	st->want = st->held = -1;
	if (held >= 0 && held != st->on) {
		st->on = held;
		ctl_ule_state(s, -1, i, now);
	}
}

/* The jobs of device i that the chip still holds are dropped (0x015E). */
static int ule_drop(struct stubd *s, unsigned i, uint8_t flags)
{
	struct ule_tx *t = &s->ule_tx[i];
	struct dect_mail m;
	uint8_t pmid[3];

	ule_dev_pmid(&s->ule_tab.dev[i], pmid);
	ule_enc_drop(&m, pmid, s->ule_tab.dev[i].number, flags);
	t->open = 0;
	t->done = t->job;
	t->waiting = 0;
	return base_send(s, &m);
}

/* -a ulereg, at the start: the stored devices, and enrolment on. */
void ule_setup(struct stubd *s)
{
	const int n = ule_table_load(&s->ule_tab, ule_path(s));
	unsigned i;

	for (i = 0; i < ULE_DEV_MAX; i++)
		ule_state_clear(s, i);
	if (n < 0) {
		/* never write over a file we could not read */
		printf("ule: cannot read %s, no device enrolment\n",
		       ule_path(s));
		return;
	}
	s->base.cfg.ule = ule_fritz;
	printf("ule: %d device%s stored\n", n, n == 1 ? "" : "s");
}

/*
 * dect_base's ule_registered(): store the device with a number of the chip's
 * vendor range; the accept goes out after it.
 */
static int base_ule_registered(void *ctx, const struct dect_ule_rec *r)
{
	struct stubd *s = ctx;
	const struct ule_table old = s->ule_tab;
	struct ule_dev d;
	int i, was;

	memset(&d, 0, sizeof(d));
	if (r->id_len > sizeof(d.id))
		return -1;
	memcpy(d.id, r->id, r->id_len);
	d.id_len = r->id_len;
	memcpy(d.uak, r->uak, sizeof(d.uak));
	d.alg = r->alg;
	/* a thermostat: as the stock base starts a new one */
	d.lock = ULE_LOCK_OFF;
	was = ule_table_find(&old, d.id, d.id_len);
	d.number = was >= 0 && old.dev[was].number ? old.dev[was].number :
		   ule_table_number(&old, s->ule_caps.own_first,
				    s->ule_caps.own_count);
	if (!d.number) {
		printf("ule: no free device number (the chip's 0xF602 gave "
		       "0x%04x +%u)\n", (unsigned)s->ule_caps.own_first,
		       (unsigned)s->ule_caps.own_count);
		return -1;
	}
	i = ule_table_put(&s->ule_tab, &d);
	if (i < 0 || ule_table_save(&s->ule_tab, ule_path(s))) {
		printf("ule: cannot store the device in %s\n", ule_path(s));
		s->ule_tab = old;
		return -1;
	}
	printf("ule: device %d %s, number 0x%04x\n", i + 1,
	       was < 0 ? "stored" : "stored again", (unsigned)d.number);
	fflush(stdout);
	memset(&s->ule_sec[i], 0, sizeof(s->ule_sec[i]));	/* until it locates */
	s->ule_tx[i].waiting = 0;
	s->ule_tx[i].c.again = 0;
	memset(&s->ule_tx[i].q, 0, sizeof(s->ule_tx[i].q));
	ule_state_clear(s, (unsigned)i);
	ctl_ule_state(s, -1, (unsigned)i, mono_ms());
	s->ule_enrolled = 1;
	return 0;
}

/* dect_base's ule_find(): the TPUI for a device that locates. */
static int base_ule_find(void *ctx, const uint8_t *id, size_t id_len,
			 uint8_t tpui[3], uint8_t uak[DECT_MM_UAK_LEN],
			 uint8_t *alg)
{
	const struct stubd *s = ctx;
	const int i = ule_table_find(&s->ule_tab, id, id_len);

	if (i < 0 || !s->ule_tab.dev[i].number)
		return -1;
	ule_dev_pmid(&s->ule_tab.dev[i], tpui);
	memcpy(uak, s->ule_tab.dev[i].uak, DECT_MM_UAK_LEN);
	*alg = s->ule_tab.dev[i].alg;
	return 0;
}

/*
 * -a uledump: "<what> <hex> <hex> ...", one line. A bench aid, so a limit on
 * its length, and a failure only ends it.
 */
#define ULE_DUMP_LINES	5000u

static void ule_dump_hex(FILE *f, const uint8_t *p, size_t n)
{
	size_t i;

	fputc(' ', f);
	for (i = 0; i < n; i++)
		fprintf(f, "%02x", p[i]);
}

static FILE *ule_dump_open(struct stubd *s)
{
	FILE *f;
	int fd;

	if (!s->audio.ule_dump || s->ule_dumped >= ULE_DUMP_LINES)
		return NULL;
	s->ule_dumped++;
	fd = open(s->audio.ule_dump,
		  O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW, 0600);
	f = fd < 0 ? NULL : fdopen(fd, "a");
	if (f)
		return f;
	if (fd >= 0)
		close(fd);
	printf("ule: cannot write %s: %s\n", s->audio.ule_dump,
	       strerror(errno));
	s->ule_dumped = ULE_DUMP_LINES;
	return NULL;
}

/*
 * -a uledump: the MM messages, a device's enrolment and location
 * registration, both ways. No calls, so no numbers.
 */
void ule_dump_nwk(struct stubd *s, int side, int out, const uint8_t *msg,
		  size_t len)
{
	FILE *f;

	if (!s->audio.ule_dump || !len || (msg[0] & 0x0Fu) != DECT_PD_MM)
		return;
	f = ule_dump_open(s);
	if (!f)
		return;
	fprintf(f, "nwk %s %s", side ? "side" : "main", out ? "out" : "in");
	ule_dump_hex(f, msg, len);
	fputc('\n', f);
	fclose(f);
}

/* dect_base's nwk(): what comes in; what goes out is log_nwk_out()'s. */
static void base_nwk(void *ctx, int side, const uint8_t *msg, size_t len)
{
	ule_dump_nwk(ctx, side, 0, msg, len);
}

/* A packet of zeros, as a device sends while it is awake; 1 if it is one. */
static int ule_rx_empty(const struct stubd *s, unsigned dev, uint8_t flags,
			const uint8_t *p)
{
	size_t i;

	for (i = 0; i < ULE_PAYLOAD_LEN; i++)
		if (p[i])
			return 0;
	if (!s->audio.ule_quiet)
		printf("ule: device %u sent an empty packet (flags 0x%02x)\n",
		       dev, flags);
	return 1;
}

/*
 * A DSAA device's data: the 40 bytes are the records, without a packet header
 * [CR 7590AX/A-0021 §C], as the Control 350 does it [CR 7590AX/A-0023]. Whole
 * in the log if they are not. After it located, that one also sends packets
 * of 40 zero bytes, one a second for 10 s.
 */
static void ule_rx_plain(const struct stubd *s, unsigned dev, uint8_t flags,
			 const uint8_t *p)
{
	char line[1024];
	struct ule_rec r;
	size_t off = 0, i;

	if (ule_rec_next(p, ULE_PAYLOAD_LEN, &off, &r)) {
		if (s->audio.ule_quiet)
			return;
		(void)ule_describe_records(p, ULE_PAYLOAD_LEN, line,
					   sizeof(line));
		printf("ule: device %u says, unencrypted:%s\n", dev, line);
		return;
	}
	if (ule_rx_empty(s, dev, flags, p))
		return;
	printf("ule: device %u sent no readable records:", dev);
	for (i = 0; i < ULE_PAYLOAD_LEN; i++)
		printf(" %02x", p[i]);
	printf("\n");
}

/* The device with this PMID: its place in ule_tab, or -1. */
static int ule_by_pmid(const struct stubd *s, const uint8_t want[3])
{
	uint8_t pmid[3];
	unsigned i;

	for (i = 0; i < s->ule_tab.n; i++) {
		ule_dev_pmid(&s->ule_tab.dev[i], pmid);
		if (!memcmp(pmid, want, sizeof(pmid)))
			return (int)i;
	}
	return -1;
}

/*
 * Data to device i (0x015C), one job at a time; the chip hands it over when
 * the device reports in. what: for the log. NULL if it went to the chip, else
 * why not, as the control socket says it. flags: ULE_TX_FLAG_MORE.
 */
static const char *ule_send(struct stubd *s, unsigned i, const uint8_t *p,
			    size_t n, const char *what, uint8_t flags,
			    uint64_t now)
{
	const struct ule_dev *d = &s->ule_tab.dev[i];
	struct ule_tx *t = &s->ule_tx[i];
	const int plain = d->alg == ULE_ALG_DSAA;
	uint8_t pmid[3], pkt[ULE_PAYLOAD_LEN];
	const char *why = NULL;
	struct dect_mail m;
	unsigned k, open_jobs = 0;
	FILE *f;

	for (k = 0; k < s->ule_tab.n; k++)
		open_jobs += s->ule_tx[k].open;
	if (!s->audio.ule_send)
		why = "disabled";
	else if (t->waiting)
		why = "waiting";
	else if (!plain && !s->ule_sec[i].have_key)
		why = "no-key";
	/* two places in reserve, as the stock host [CR 7590AX/A-0013 §4] */
	else if (open_jobs + ULE_TX_RESERVE >= s->ule_caps.queue)
		why = "queue-full";
	else if (!plain && ule_sec_tx(&s->ule_sec[i], s->base.rfpi, d->number,
				      p, n, pkt))
		why = "not-sent";
	if (!why) {
		ule_dev_pmid(d, pmid);
		if (!++t->job)
			t->job = 1;
		if (ule_enc_data(&m, t->job, plain ? p : pkt,
				 plain ? n : sizeof(pkt), pmid, d->number, flags) ||
		    base_send(s, &m))
			why = "not-sent";
	}
	if (why) {
		printf("ule: %s for device %u not sent: %s\n", what, i + 1u,
		       why);
		return why;
	}
	t->waiting = 1;
	t->cmd = 0;
	t->slow = 0;
	t->pages = 0;
	t->since = now;
	t->open++;
	printf("ule: %s sent to device %u, job %u\n", what, i + 1u,
	       (unsigned)t->job);
	f = ule_dump_open(s);
	if (f) {
		fprintf(f, "tx %u %u", i + 1u, (unsigned)t->job);
		ule_dump_hex(f, p, n);
		if (!plain)
			ule_dump_hex(f, pkt, sizeof(pkt));
		fputc('\n', f);
		fclose(f);
	}
	return NULL;
}

/*
 * The deletion of device i's standby rule is over (docs/ule-layer.md). result:
 * for the page; job: for ule-job, NULL if that was said. The caller tells the
 * device's state.
 */
static void ule_clear_end(struct stubd *s, unsigned i, const char *result,
			  const char *job)
{
	struct ule_state *st = &s->ule_state[i];

	/* never later on: out of the chip */
	if (st->clearing == CLEAR_SENT) {
		s->ule_tx[i].c.again = 0;
		if (s->ule_tx[i].open &&
		    ule_drop(s, i, ULE_DROP_JOBS))
			printf("ule: device %u: its jobs not dropped\n",
			       i + 1u);
	}
	st->clearing = CLEAR_IDLE;
	st->cleared = result;
	printf("ule: device %u: deleting its standby rule: %s\n", i + 1u,
	       result);
	if (job)
		ctl_ule_job(s, i, st->clear_job, job);
}

/* A deletion that takes too long. */
static void ule_clear_due(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];

	if (st->clearing == CLEAR_IDLE || now < st->clear_until)
		return;
	if (st->clearing == CLEAR_SENT) {
		ule_clear_end(s, i, "expired", "expired");
	} else {
		/* it may be gone or not: ask again when it reports */
		st->rule = RULE_UNKNOWN;
		st->rule_tries = 0;
		st->rule_due = st->rule_at = 0;
		ule_clear_end(s, i, "unanswered", "failed");
	}
	ctl_ule_state(s, -1, i, now);
	fflush(stdout);
}

/* The order for device i's LEDs is over; the caller tells the device's state. */
static void ule_led_end(struct stubd *s, unsigned i, const char *result)
{
	struct ule_state *st = &s->ule_state[i];

	st->led_order = result;
	st->led_at = 0;
	st->leding = LED_IDLE;
	printf("ule: device %u: LED %s: %s\n", i + 1u,
	       st->led_want == ULE_FRITZ_LED_ON ? "on" : "off", result);
}

/* An order for device i's LEDs whose job is gone, or that takes too long. */
static void ule_led_due(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];
	struct ule_tx *t = &s->ule_tx[i];
	const int asked = st->leding == LED_DELIVERED ||
			  st->leding == LED_ASKED;

	if (st->leding == LED_IDLE)
		return;
	if (now < st->led_until) {
		/* not delivered, and not to be sent again by itself */
		if (st->leding == LED_SENT && !t->waiting && !t->c.again) {
			st->leding = LED_WAITS;
			st->led_at = now + ULE_ASK_MS;
		}
		return;
	}
	if (st->leding == LED_SENT) {
		/* never later on: out of the chip */
		t->c.again = 0;
		if (t->open && ule_drop(s, i, ULE_DROP_JOBS))
			printf("ule: device %u: its jobs not dropped\n",
			       i + 1u);
		ctl_ule_job(s, i, st->led_job, "expired");
	}
	/* it may have taken it all the same: ask again when it reports */
	if (st->led_went) {
		st->led = 0;
		st->led_tries = 0;
		st->led_due = 0;
	}
	ule_led_end(s, i, asked ? "unanswered" : "expired");
	ctl_ule_state(s, -1, i, now);
	fflush(stdout);
}

/* When a job not yet confirmed wakes its device again, after its start. */
static const unsigned ule_page_ms[] = { 7000u, 3000u };	/* the last first */

static void ule_page(struct stubd *s, unsigned i)
{
	struct dect_mail m;

	ule_enc_page(&m, s->ule_tab.dev[i].number);
	printf("ule: device %u paged%s\n", i + 1u,
	       base_send(s, &m) ? " -- not sent" : "");
}

/*
 * Send device i's command: once more, if the chip gave it back
 * (docs/ule-layer.md). NULL, or the reason why it did not go out.
 */
static const char *ule_cmd_send(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];
	const char *why;

	/* a new counter, so never the same cipher text again */
	why = ule_send(s, i, t->c.p, t->c.len, t->c.what, 0, now);
	if (why)
		return why;
	t->c.again = 0;
	t->cmd = 1;
	if (s->ule_state[i].clearing == CLEAR_SENT)
		s->ule_state[i].clear_job = t->job;
	if (s->ule_state[i].leding == LED_SENT)
		s->ule_state[i].led_job = t->job;
	if (t->c.page) {
		t->pages = sizeof(ule_page_ms) / sizeof(ule_page_ms[0]);
		ule_page(s, i);
	}
	return NULL;
}

/* A command of one record to device i, new. */
static const char *ule_cmd(struct stubd *s, unsigned i, uint16_t type,
			   const uint8_t *d, uint8_t n, const char *what,
			   int page, uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];
	struct ule_state *st = &s->ule_state[i];

	/* it would answer no sooner, and what goes on is in t->c */
	if (t->waiting)
		return "waiting";
	/* this one takes the place of what waits to be sent again */
	if (st->clearing == CLEAR_SENT) {
		ule_clear_end(s, i, "replaced", "replaced");
		ctl_ule_state(s, -1, i, now);
	} else if (st->clearing == CLEAR_ASKED && t->c.again) {
		st->clearing = CLEAR_DELIVERED;
		st->rule_at = now + ULE_ASK_MS;
	}
	/* the order for the LEDs is kept: after this one */
	if (st->leding == LED_SENT) {
		st->leding = LED_WAITS;
		st->led_at = 0;
	} else if (st->leding == LED_ASKED && t->c.again) {
		st->leding = LED_DELIVERED;
		st->led_at = now + ULE_ASK_MS;
	}
	memset(&t->c, 0, sizeof(t->c));
	if (ule_rec_put(t->c.p, sizeof(t->c.p), &t->c.len, type, 0, d, n))
		return "not-sent";
	t->c.what = what;
	t->c.page = page;
	t->c.until = now + ULE_CMD_WAIT_MS;
	return ule_cmd_send(s, i, now);
}

/*
 * Device i's command came back undelivered: plan to send it again after 1, 2,
 * 4 and 8 s. 0 if its time is over by then.
 */
static int ule_cmd_again(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];
	const uint64_t at = now + (1000u << (t->c.tries < 4u ? t->c.tries : 4u));

	if (at >= t->c.until)
		return 0;
	t->c.tries++;
	t->c.again = at;
	return 1;
}

/* ULE_SLOW_*, by their bit, for the log. */
static const char *const ule_slow_what[ULE_SLOW_BITS] = {
	"our version", "the time", "a query for its sensor",
	"a query for its temperatures", "its state (step 2)",
	"its temperatures, unchanged (step 3)", "the target",
	"a query for its week plan" };

static unsigned ule_slow_bit(unsigned bits)
{
	unsigned k = 0;

	while (k + 1u < ULE_SLOW_BITS && !(bits >> k & 1u))
		k++;
	return k;
}

/* How long we wait for device i, which sleeps: twice its sleep time and 1 min. */
static unsigned ule_slow_min(const struct stubd *s, unsigned i)
{
	unsigned min = s->ule_state[i].sleep_min;

	if (!min)
		min = ULE_SLEEP_MIN;
	if (min > ULE_SLEEP_MIN_MAX)
		min = ULE_SLEEP_MIN_MAX;
	return 2u * min + 1u;
}

/* Let these wait for device i. */
static void ule_slow_add(struct stubd *s, unsigned i, unsigned bits,
			 uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];
	const unsigned min = ule_slow_min(s, i);
	unsigned k;

	for (k = 0; k < ULE_SLOW_BITS; k++) {
		if (!(bits >> k & 1u))
			continue;
		t->q.until[k] = now + 60000u * (uint64_t)min;
		printf("ule: device %u: %s, up to %u min\n", i + 1u,
		       ule_slow_what[k], min);
	}
	t->q.pend |= bits;
	t->q.again = 0;
	t->q.tries = 0;
	/* never the old one after it: out of the chip */
	if (t->waiting && (t->slow & bits & ULE_SLOW_TARGET))
		t->q.redo = 1;
}

/*
 * Device i is awake: all its start records, each time it locates. If one location
 * of a round goes without, it is back after 2 minutes and not after 16
 * [CR 7590AX/A-0037]. Two sets are a second apart; the later one then waits.
 */
static void ule_slow_start(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];
	const uint64_t next = t->q.started ? t->q.started + ULE_START_MS : 0;
	const unsigned bits = ULE_SLOW_STEP1 & ~t->q.pend;

	s->ule_state[i].start_due = 0;
	if (bits)
		ule_slow_add(s, i, bits, now);
	if (now < next)
		t->q.again = next;
	t->q.started = now < next ? next : now;
}

/*
 * Which of those that wait goes first: the target after the time, as the device
 * goes by the time of the change, and before the queries, so that they bring it.
 * Then the week plan, which is asked for once and not in each round.
 */
static unsigned ule_slow_next(unsigned pend)
{
	if (!(pend & (ULE_SLOW_VERSION | ULE_SLOW_TIME))) {
		if (pend & ULE_SLOW_TARGET)
			return ULE_SLOW_TARGET;
		if (pend & ULE_SLOW_PLAN)
			return ULE_SLOW_PLAN;
	}
	return 1u << ule_slow_bit(pend);
}

/* Step 2, if the query has brought no values. */
static void ule_slow_step2(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];
	const uint64_t *conf = &s->ule_tx[i].q.conf[ule_slow_bit(ULE_SLOW_STATE)];

	if (!st->asked || now - st->asked < ULE_STEP2_MS)
		return;
	st->asked = 0;
	if (s->ule_tab.dev[i].kind != ULE_KIND_THERMO ||
	    (st->th_seen && now - st->th_seen < ULE_ONCE_MS) ||
	    (*conf && now - *conf < ULE_ONCE_MS))
		return;
	if (s->ule_tab.dev[i].lock) {
		ule_slow_add(s, i, ULE_SLOW_STATE, now);
	} else {
		st->needs_start = 1;
		printf("ule: device %u reports no values, and its key lock is "
		       "not known: ule-start step=2 would switch it off\n",
		       i + 1u);
	}
	fflush(stdout);
}

/* What became of the last target, for those who show it. */
static void ule_order(struct ule_tx *t, const char *result)
{
	t->q.order = strcmp(result, "confirmed") ? result : "taken";
	t->q.tell = 1;
}

/* 1 if the last target is still under way. */
int ule_order_open(const struct ule_tx *t)
{
	return t->q.order && (!strcmp(t->q.order, "waiting") ||
			      !strcmp(t->q.order, "delivered"));
}

/* One of them no longer waits. */
static void ule_slow_end(struct stubd *s, unsigned i, unsigned bit,
			 const char *result)
{
	struct ule_tx *t = &s->ule_tx[i];

	t->q.pend &= ~bit;
	if (bit == ULE_SLOW_TARGET)
		ule_order(t, result);
	printf("ule: device %u: %s %s\n", i + 1u,
	       ule_slow_what[ule_slow_bit(bit)], result);
	if (t->waiting && t->slow == bit) {
		(void)ule_drop(s, i, ULE_DROP_JOBS);
		ctl_ule_job(s, i, t->job, result);
	}
	/* what it did not get at the start it gets when it is back */
	if ((bit & ULE_SLOW_STEP1) && !strcmp(result, "expired"))
		s->ule_state[i].start_due = 1;
}

/* The target that was delivered: the device has it, or not. */
static void ule_target_end(struct stubd *s, unsigned i, const char *result)
{
	const unsigned job = s->ule_tx[i].q.job;

	s->ule_tx[i].q.job = 0;
	if (!job)
		return;
	ule_order(&s->ule_tx[i], result);
	ctl_ule_job(s, i, job, result);
}

/* The records of one of them; 0: there is nothing to send. */
static size_t ule_slow_put(struct stubd *s, unsigned i, unsigned bit,
			   uint8_t out[ULE_PAYLOAD_TX_MAX])
{
	static const uint8_t get[ULE_FRITZ_RTEMP_LEN] = { ULE_FRITZ_GET };
	uint8_t d[ULE_FRITZ_VERSION_LEN];
	struct dect_time dt;
	size_t len = 0;
	long off_s;
	int bad = 0;

	memset(out, 0, ULE_PAYLOAD_TX_MAX);
	memset(d, 0, sizeof(d));
	switch (bit) {
	case ULE_SLOW_VERSION:
		ule_fritz_version_set(d);
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_VERSION, 0, d,
				  ULE_FRITZ_VERSION_LEN);
		break;
	case ULE_SLOW_TIME:
		if (!clock_ahead(s->audio.timesync, 30, &dt, &off_s))
			break;
		ule_fritz_time_set(d, &dt);
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_TIME, 0, d, ULE_FRITZ_TIME_LEN);
		break;
	case ULE_SLOW_SENSOR:
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_TEMP, 0, get, 1);
		break;
	case ULE_SLOW_ASK:
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_RTEMP, 0, get, sizeof(get));
		break;
	case ULE_SLOW_PLAN:
		/* only ever the query [CR 7590AX/A-0042 §1] */
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_PLAN, 0, get, 1);
		break;
	case ULE_SLOW_STATE:
		d[0] = ULE_FRITZ_SET;
		if (s->ule_tab.dev[i].lock == ULE_LOCK_ON)
			d[1] = 0x02;
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_RSTATE, 0, d, ULE_FRITZ_RSTATE_LEN);
		break;
	default:
		ule_fritz_target_set(d, bit == ULE_SLOW_TARGET ?
				     s->ule_tx[i].q.target : ULE_FRITZ_T_KEEP,
				     bit == ULE_SLOW_TARGET ?
				     s->ule_tx[i].q.at : 0);
		bad = ule_rec_put(out, ULE_PAYLOAD_TX_MAX, &len,
				  ULE_FRITZ_RTEMP, 0, d, ULE_FRITZ_RTEMP_LEN);
		break;
	}
	return bad ? 0 : len;
}

/* The pause before the next try: 1, 2, 4 ... 60 s. */
static void ule_slow_later(struct ule_tx *t, uint64_t now)
{
	t->q.again = now + (t->q.tries < 6u ? 1000u << t->q.tries : 60000u);
	t->q.tries++;
}

/* The chip is done with the job of q: "retry" if it goes out again. */
static const char *ule_slow_conf(struct stubd *s, unsigned i, int ok,
				 uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];

	if (ok) {
		const int old = t->q.redo;

		t->q.again = 0;
		t->q.tries = 0;
		t->q.redo = 0;
		t->q.conf[ule_slow_bit(t->slow)] = now;
		if (t->slow == ULE_SLOW_ASK)
			s->ule_state[i].asked = now;
		/* unless the answer was faster than the confirmation */
		if (t->slow == ULE_SLOW_PLAN &&
		    (!s->ule_state[i].plan_at ||
		     s->ule_state[i].plan_at < t->since))
			s->ule_state[i].plan_till = now + ULE_PLAN_MS;
		if (t->slow != ULE_SLOW_TARGET) {
			t->q.pend &= ~t->slow;
			return "confirmed";
		}
		/* the old target arrived while a newer one waits already */
		if (old && (t->q.pend & ULE_SLOW_TARGET))
			return "replaced";
		t->q.pend &= ~ULE_SLOW_TARGET;
		/* whether the device took it, its next report says */
		t->q.job = t->job;
		t->q.since = now;
		t->q.end = now + 60000u * (uint64_t)ule_slow_min(s, i);
		ule_order(t, "delivered");
		return "delivered";
	}
	ule_slow_later(t, now);
	t->q.redo = 1;
	return "retry";
}

/* 1: device i's next job is one that waits for it, nothing else is due. */
static int ule_slow_due(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_tx *t = &s->ule_tx[i];
	uint8_t p[ULE_PAYLOAD_TX_MAX];
	unsigned k, bit;
	size_t n;

	if (t->q.job && now >= t->q.end) {
		printf("ule: device %u: the target was delivered, but the "
		       "device has not reported since\n", i + 1u);
		ule_target_end(s, i, "failed");
		fflush(stdout);
	}
	if (s->ule_state[i].plan_till && now >= s->ule_state[i].plan_till) {
		s->ule_state[i].plan_till = 0;
		printf("ule: device %u: %s its week plan came within %u s\n",
		       i + 1u, s->ule_state[i].plan_half ?
		       "only the first part of" : "no answer about",
		       ULE_PLAN_MS / 1000u);
		s->ule_state[i].plan_half = 0;
		fflush(stdout);
	}
	ule_slow_step2(s, i, now);
	if (!t->q.pend)
		return 0;
	for (k = 0; k < ULE_SLOW_BITS; k++)
		if ((t->q.pend >> k & 1u) && now >= t->q.until[k])
			ule_slow_end(s, i, 1u << k, "expired");
	if (!t->q.pend || (t->waiting && !t->slow) || t->c.again)
		return 0;
	if (t->waiting) {
		if (!t->q.redo &&
		    !(t->slow == ULE_SLOW_TIME &&
		      now - t->since >= ULE_TIME_OLD_MS))
			return 1;
	} else if (now < t->q.again) {
		return 1;
	}
	if (t->waiting || t->q.redo)
		(void)ule_drop(s, i, ULE_DROP_JOBS | ULE_DROP_MORE);
	t->q.redo = 0;
	bit = ule_slow_next(t->q.pend);
	n = ule_slow_put(s, i, bit, p);
	if (!n) {
		ule_slow_end(s, i, bit, "not sent: our clock is not set");
	} else if (ule_send(s, i, p, n, ule_slow_what[ule_slow_bit(bit)],
			    t->q.pend & ~bit ? ULE_TX_FLAG_MORE : 0, now)) {
		ule_slow_later(t, now);
	} else {
		t->slow = bit;
		if (bit == ULE_SLOW_TARGET)
			t->q.sent = t->q.target;
	}
	fflush(stdout);
	return 1;
}

/* The device a command names, by its number (id=) or its place: 0 or -1. */
static int ule_which(const struct stubd *s, const struct dect_ctl_msg *m,
		     unsigned *i)
{
	const char *id = dect_ctl_get(m, "id");
	char have[8];
	unsigned k;

	if (!id) {
		if (dect_ctl_get_uint(m, "device", 1, ULE_DEV_MAX, &k) ||
		    k > s->ule_tab.n)
			return -1;
		*i = k - 1u;
		return 0;
	}
	for (k = 0; k < s->ule_tab.n; k++) {
		snprintf(have, sizeof(have), "%04x",
			 (unsigned)s->ule_tab.dev[k].number);
		if (!strcmp(have, id)) {
			*i = k;
			return 0;
		}
	}
	return -1;
}

/*
 * The control socket's ule-forget: out of the file first, then out of the chip
 * (docs/ule-stub-mails.md §4). NULL, or the reason why not.
 */
const char *ule_forget(struct stubd *s, const struct dect_ctl_msg *m)
{
	struct ule_table old;
	struct ule_dev d;
	unsigned i, n, number;

	if (!s->audio.ule_reg)
		return "disabled";
	if (s->sess.state != DECT_SESS_UP || !s->ule_restored)
		return "not-ready";
	if (ule_which(s, m, &i))
		return "bad-device";
	old = s->ule_tab;
	d = old.dev[i];
	number = d.number;
	ule_table_del(&s->ule_tab, i);
	if (ule_table_save(&s->ule_tab, ule_path(s))) {
		s->ule_tab = old;
		return "not-stored";
	}
	s->ule_tab = old;
	n = (unsigned)ule_drop(s, i, ULE_DROP_JOBS) |
	    (unsigned)ule_pmid_mail(s, &d, 0);
	printf("ule: device %u (number 0x%04x) removed%s\n", i + 1u,
	       (unsigned)d.number, n ? " -- the chip was not told" : "");
	fflush(stdout);
	ule_table_del(&s->ule_tab, i);
	n = s->ule_tab.n;
	memmove(&s->ule_sec[i], &s->ule_sec[i + 1u],
		(n - i) * sizeof(s->ule_sec[0]));
	memset(&s->ule_sec[n], 0, sizeof(s->ule_sec[0]));
	memmove(&s->ule_tx[i], &s->ule_tx[i + 1u],
		(n - i) * sizeof(s->ule_tx[0]));
	memset(&s->ule_tx[n], 0, sizeof(s->ule_tx[0]));
	memmove(&s->ule_state[i], &s->ule_state[i + 1u],
		(n - i) * sizeof(s->ule_state[0]));
	ule_state_clear(s, n);
	memset(&old, 0, sizeof(old));
	memset(&d, 0, sizeof(d));
	ctl_ule_gone(s, number);
	return NULL;
}

/* What ule-query can ask for, as the stock base does [CR 7590AX/A-0022]. */
static const struct ule_ask {
	const char *what;
	uint16_t type;
	uint8_t  n;			/* the rest of the n bytes is 0 */
	uint8_t  d[5];
} ule_asks[] = {
	{ "switch",	 ULE_FRITZ_SWITCH,	2,  { 0x01, 0x02 } },
	{ "temperature", ULE_FRITZ_TEMP,	1,  { 0x01 } },
	/* its answer is only logged: ule_stored() */
	{ "default",	 ULE_FRITZ_DEFAULT,	2,  { 0x01, 0x02 } },
	{ "lock",	 ULE_FRITZ_LOCK,	5,  { 0x01, 0, 0, 0, 0x02 } },
	{ "standby",	 ULE_FRITZ_STANDBY,	24, { 0x01, 0, 0, 0, 0x14 } },
	{ "countdown",	 ULE_FRITZ_COUNTDOWN,	24, { 0x01, 0, 0, 0, 0x01 } },
	{ "schedules",	 ULE_FRITZ_SCHEDULES,	4,  { 0x01 } },
	{ "led",	 ULE_FRITZ_LED,		ULE_FRITZ_LED_LEN, { 0x01 } },
};
#define ULE_ASK_STORED	2u		/* from here on */
#define ULE_ASKS	(sizeof(ule_asks) / sizeof(ule_asks[0]))

/*
 * The control socket's ule-led (docs/ule-layer.md): the order is kept until no
 * other job of the device is open. NULL, or the reason why not.
 */
const char *ule_led_command(struct stubd *s, const struct dect_ctl_msg *m,
			    uint64_t now)
{
	const char *state = dect_ctl_get(m, "state");
	struct ule_state *st;
	unsigned i;

	if (!s->audio.ule_send)
		return "disabled";
	if (s->sess.state != DECT_SESS_UP || !s->ule_restored)
		return "not-ready";
	if (ule_which(s, m, &i))
		return "bad-device";
	if (!state || (strcmp(state, "on") && strcmp(state, "off")))
		return "bad-state";
	if (s->ule_tab.dev[i].kind != ULE_KIND_PLUG)
		return "no-switch";
	st = &s->ule_state[i];
	if (st->leding == LED_IDLE)
		st->led_went = 0;
	st->led_want = !strcmp(state, "on") ? ULE_FRITZ_LED_ON :
					      ULE_FRITZ_LED_OFF;
	st->led_until = now + ULE_CMD_WAIT_MS;
	st->led_order = "waiting";
	/* a job at the chip goes on, one to be sent again does not */
	if (st->leding != LED_SENT || s->ule_tx[i].c.again) {
		if (st->leding == LED_SENT)
			s->ule_tx[i].c.again = 0;
		st->leding = LED_WAITS;
		st->led_at = 0;
	}
	printf("ule: device %u: LED %s ordered\n", i + 1u, state);
	ctl_ule_state(s, -1, i, now);
	fflush(stdout);
	return NULL;
}

/*
 * The control socket's ule-query and ule-switch (docs/ule-layer.md). NULL and
 * the job's id (0: it waits for a device that sleeps), or the reason why not.
 */
const char *ule_command(struct stubd *s, const struct dect_ctl_msg *m,
			uint64_t now, unsigned *job)
{
	const int set = !strcmp(m->verb, "ule-switch");
	const int clear = !strcmp(m->verb, "ule-standby-clear");
	const char *state = dect_ctl_get(m, "state"), *why;
	uint8_t d[ULE_FRITZ_ASK_MAX];
	uint16_t type = ULE_FRITZ_SWITCH;
	uint8_t n = ULE_FRITZ_SWITCH_LEN;
	const char *what;
	struct dect_time dt;
	unsigned i, k, page;
	long off_s;
	int on = -1;

	if (!s->audio.ule_send)
		return "disabled";
	if (s->sess.state != DECT_SESS_UP || !s->ule_restored)
		return "not-ready";
	if (ule_which(s, m, &i))
		return "bad-device";
	if (set) {
		if (!state || (strcmp(state, "on") && strcmp(state, "off")))
			return "bad-state";
		on = !strcmp(state, "on");
		/* never a switch command to a device that is no switch */
		if (s->ule_tab.dev[i].kind != ULE_KIND_PLUG)
			return "no-switch";
	}
	if (clear && s->ule_tab.dev[i].kind != ULE_KIND_PLUG)
		return "no-switch";
	if (clear && s->ule_state[i].clearing != CLEAR_IDLE)
		return "waiting";
	what = clear ? NULL : dect_ctl_get(m, "what");
	/* one that sleeps gets its queries when it reports in */
	if (!set && (s->ule_tab.dev[i].kind == ULE_KIND_THERMO ||
		     (what && !strcmp(what, "thermostat")))) {
		if (s->ule_tab.dev[i].kind == ULE_KIND_PLUG ||
		    s->ule_tab.dev[i].kind == ULE_KIND_CONTACT)
			return "no-thermostat";
		if (what && strcmp(what, "thermostat") &&
		    strcmp(what, "temperature"))
			return "bad-what";
		ule_slow_add(s, i, ULE_SLOW_SENSOR | ULE_SLOW_ASK, now);
		fflush(stdout);
		*job = 0;
		return NULL;
	}
	/* a plug is woken, as at the stock base [CR 7590AX/A-0026 §3] */
	page = s->ule_tab.dev[i].kind == ULE_KIND_PLUG ? 1u : 0u;
	(void)dect_ctl_get_uint(m, "page", 0, 1, &page);
	memset(d, 0, sizeof(d));
	ule_fritz_switch_set(d, on);
	if (clear) {
		type = ULE_FRITZ_STANDBY;
		n = ULE_FRITZ_STANDBY_LEN;
		ule_fritz_standby_clear(d);
	}
	if (!set && what) {
		for (k = 0; k < ULE_ASKS && strcmp(what, ule_asks[k].what); k++)
			;
		if (k == ULE_ASKS)
			return "bad-what";
		if (k >= ULE_ASK_STORED &&
		    s->ule_tab.dev[i].kind != ULE_KIND_PLUG)
			return "no-switch";
		if (ule_asks[k].type == ULE_FRITZ_SCHEDULES &&
		    !clock_now(s->audio.timesync, &dt, &off_s))
			return "no-clock";
		type = ule_asks[k].type;
		n = ule_asks[k].n;
		memset(d, 0, sizeof(d));
		memcpy(d, ule_asks[k].d, sizeof(ule_asks[k].d));
	}
	/* a switch command replaces one to be sent again, a query does not */
	if (!set && s->ule_tx[i].c.again)
		return "waiting";
	why = ule_cmd(s, i, type, d, n, clear ? "clear its standby rule" :
		      on < 0 ? "a query" : on ? "switch on" : "switch off", (int)page, now);
	if (why)
		return why;
	if (set) {
		s->ule_state[i].want = (int8_t)on;
		s->ule_state[i].held = -1;
		s->ule_state[i].want_until = now + ULE_CMD_WAIT_MS;
	}
	if (clear) {
		s->ule_state[i].clearing = CLEAR_SENT;
		s->ule_state[i].cleared = "waiting";
		s->ule_state[i].clear_job = s->ule_tx[i].job;
		s->ule_state[i].clear_until = now + ULE_CMD_WAIT_MS;
		ctl_ule_state(s, -1, i, now);
	}
	fflush(stdout);
	*job = s->ule_tx[i].job;
	return NULL;
}

/* A temperature or target of a radiator controller for the log. */
static const char *ule_celsius(char *buf, size_t cap, int known, int v)
{
	if (known)
		snprintf(buf, cap, "%s%d.%d C", v < 0 ? "-" : "",
			 abs(v) / 10, abs(v) % 10);
	else
		snprintf(buf, cap, "unknown");
	return buf;
}

static const char *ule_target_text(char *buf, size_t cap, uint8_t target)
{
	return target == ULE_FRITZ_T_OFF ? "off" :
	       target == ULE_FRITZ_T_ON ? "always on" :
	       ule_celsius(buf, cap, 1, 5 * target);
}

/*
 * mode=off or heat for radiator controller i: *target is what to order, 0:
 * nothing to do. NULL, or why not (docs/ule-layer.md, "Off, and on again").
 */
static const char *ule_thermo_mode(struct stubd *s, unsigned i,
				   const char *mode, uint8_t *target)
{
	const struct ule_tx *t = &s->ule_tx[i];
	struct ule_state *st = &s->ule_state[i];
	const int open = ule_order_open(t);

	*target = 0;
	if (!strcmp(mode, "off")) {
		/* what would hold without it */
		if (open && t->q.target != ULE_FRITZ_T_OFF)
			st->resume = t->q.target;
		*target = ULE_FRITZ_T_OFF;
		return NULL;
	}
	if (strcmp(mode, "heat"))
		return "bad-mode";
	/* any target that waits switches it on */
	if (open && t->q.target != ULE_FRITZ_T_OFF)
		return NULL;
	if (!open && st->last != ULE_FRITZ_T_OFF)
		return st->last ? NULL : "not-known";
	*target = st->resume;
	if (!*target && (st->th.known & ULE_FRITZ_HAS_COMFORT))
		*target = st->th.comfort;
	return *target < ULE_FRITZ_T_MIN || *target > ULE_FRITZ_T_MAX ?
	       "no-target" : NULL;
}

/*
 * The control socket's ule-start, ule-target and ule-plan: NULL, or why not.
 * *queued 0: there was nothing to do.
 */
const char *ule_thermo_command(struct stubd *s, const struct dect_ctl_msg *m,
			       uint64_t now, unsigned *queued)
{
	static const unsigned steps[3] = {
		ULE_SLOW_STEP1, ULE_SLOW_STATE, ULE_SLOW_KEEP };
	struct dect_time dt;
	long off_s;
	unsigned i, v;
	uint8_t kind, target;
	const char *mode, *why;
	char text[16];

	*queued = 1;
	if (!s->audio.ule_send)
		return "disabled";
	if (s->sess.state != DECT_SESS_UP || !s->ule_restored)
		return "not-ready";
	if (ule_which(s, m, &i))
		return "bad-device";
	kind = s->ule_tab.dev[i].kind;
	if (!strcmp(m->verb, "ule-start")) {
		if (kind && kind != ULE_KIND_THERMO)
			return "no-thermostat";
		if (dect_ctl_get_uint(m, "step", 1, 3, &v))
			return "bad-step";
		ule_slow_add(s, i, steps[v - 1u], now);
	} else if (!strcmp(m->verb, "ule-plan")) {
		if (kind != ULE_KIND_THERMO)
			return "no-thermostat";
		ule_slow_add(s, i, ULE_SLOW_PLAN, now);
	} else {
		if (kind != ULE_KIND_THERMO)
			return "no-thermostat";
		mode = dect_ctl_get(m, "mode");
		if (mode) {
			if (dect_ctl_get(m, "temp"))
				return "bad-mode";
			why = ule_thermo_mode(s, i, mode, &target);
			if (why)
				return why;
			if (!target) {
				*queued = 0;
				return NULL;
			}
		} else {
			if (dect_ctl_get_uint(m, "temp", 5u * ULE_FRITZ_T_MIN,
					      5u * ULE_FRITZ_T_MAX, &v) ||
			    v % 5u)
				return "bad-temp";
			target = (uint8_t)(v / 5u);
		}
		/* the device goes by the time of the change */
		if (!clock_now(s->audio.timesync, &dt, &off_s))
			return "no-clock";
		ule_target_end(s, i, "replaced");
		s->ule_tx[i].q.at = ule_fritz_local_s(&dt);
		s->ule_tx[i].q.target = target;
		printf("ule: device %u: target %s\n", i + 1u,
		       ule_target_text(text, sizeof(text), target));
		s->ule_tx[i].q.ordered = now;
		ule_order(&s->ule_tx[i], "waiting");
		ule_slow_add(s, i, ULE_SLOW_TARGET, now);
	}
	fflush(stdout);
	return NULL;
}

/* 0x015D: the chip is done with a job of ours. */
void ule_conf_mail(struct stubd *s, const struct dect_mail *m, uint64_t now)
{
	struct ule_conf c;
	const char *res = NULL;
	int i;

	if (ule_conf_decode(m, &c))
		return;
	i = ule_by_pmid(s, c.pmid);
	if (i < 0) {
		printf("ule: a job confirmed for a device we do not hold\n");
	} else {
		struct ule_tx *t = &s->ule_tx[i];
		struct ule_state *st = &s->ule_state[i];

		/*
		 * Every status frees a place; dropped: all of the device's.
		 * Not one for a job we have dropped ourselves.
		 */
		if ((int16_t)(c.job - t->done) > 0) {
			res = c.status ? "failed" : "confirmed";
			if (c.status & ULE_CONF_DROPPED)
				t->open = 0;
			else if (t->open)
				t->open--;
			if (!t->open)
				t->done = t->job;
			if (!t->open || c.job == t->job) {
				if (t->slow && t->waiting) {
					res = ule_slow_conf(s, (unsigned)i,
							    !c.status, now);
				} else if (c.status && t->cmd && t->waiting) {
					if (ule_cmd_again(s, (unsigned)i, now))
						res = "retry";
					else
						ule_want_end(s, (unsigned)i,
							     now);
				}
				t->waiting = 0;
			}
			/* delivered is not deleted: ask it */
			if (st->clearing == CLEAR_SENT &&
			    c.job == st->clear_job && !c.status) {
				res = "delivered";
				st->clearing = CLEAR_DELIVERED;
				st->clear_until = now + ULE_CLEAR_MS;
				st->rule_at = now + ULE_ASK_MS;
			}
			if (st->leding == LED_SENT && c.job == st->led_job &&
			    !c.status) {
				res = "delivered";
				if (st->led_out == st->led_want) {
					st->leding = LED_DELIVERED;
					st->led_until = now + ULE_CLEAR_MS;
					st->led_at = now + ULE_ASK_MS;
				} else {
					st->leding = LED_WAITS;
					st->led_at = 0;
				}
			}
			ctl_ule_job(s, (unsigned)i, c.job, res);
			if (st->clearing == CLEAR_SENT &&
			    c.job == st->clear_job && !strcmp(res, "failed")) {
				ule_clear_end(s, (unsigned)i, "expired", NULL);
				ctl_ule_state(s, -1, (unsigned)i, now);
			}
		}
		printf("ule: device %d, job %u %s (status 0x%02x)\n", i + 1,
		       (unsigned)c.job, c.status ? "not delivered" :
		       res && !strcmp(res, "delivered") ? res : "confirmed",
		       (unsigned)c.status);
	}
	fflush(stdout);
}

/* The state of a switch or contact for the log; quiet: only if it is new. */
static void ule_tell(struct stubd *s, unsigned i, int state, const char *what)
{
	struct ule_state *st = &s->ule_state[i];

	if (!s->audio.ule_quiet || st->told != state)
		printf("ule: device %u: %s\n", i + 1u, what);
	st->told = (int8_t)state;
}

/*
 * Radiator controller i has reported: was is what it said before; temps: its
 * temperatures were among it.
 */
static void ule_thermo_told(struct stubd *s, unsigned i,
			    const struct ule_fritz_thermo *was, int temps,
			    uint64_t now)
{
	const struct ule_fritz_thermo *th = &s->ule_state[i].th;
	struct ule_tx *t = &s->ule_tx[i];
	struct ule_fritz_thermo now_th = *th;
	char room[16], target[16];

	now_th.changed = was->changed;
	if (!s->audio.ule_quiet || memcmp(was, &now_th, sizeof(now_th))) {
		printf("ule: device %u: %s, target %s", i + 1u,
		       ule_celsius(room, sizeof(room),
				   th->known & ULE_FRITZ_HAS_ROOM, th->temp),
		       !(th->known & ULE_FRITZ_HAS_TARGET) ? "unknown" :
		       ule_target_text(target, sizeof(target), th->target));
		if (th->known & ULE_FRITZ_HAS_CHARGE)
			printf(", battery %u %%", th->battery);
		if (th->known & ULE_FRITZ_HAS_LOCK)
			printf("%s, keys %slocked%s", th->low ? " (low)" : "",
			       th->lock ? "" : "not ", th->confirm ?
			       ", wants an answer (not sent)" : "");
		if (th->known & ULE_FRITZ_HAS_VALVE)
			printf(", valve %u %%", th->valve);
		if ((th->known & ULE_FRITZ_HAS_LOCK) && th->fault)
			printf(", valve status %u", th->fault);
		printf("\n");
	}
	if (!temps || !(th->known & ULE_FRITZ_HAS_TARGET))
		return;
	if (t->q.job && th->target == t->q.sent) {
		printf("ule: device %u: has taken the target\n", i + 1u);
		ule_target_end(s, i, "confirmed");
	} else if (t->q.job) {
		printf("ule: device %u: the target %s was delivered, but it "
		       "reports another\n", i + 1u,
		       ule_target_text(target, sizeof(target), t->q.sent));
		/* what comes at once may be from before the delivery */
		if (now - t->q.since >= ULE_TAKEN_MS)
			ule_target_end(s, i, "failed");
	}
	if (!(t->q.pend & ULE_SLOW_TARGET))
		return;
	if (t->waiting && t->slow == ULE_SLOW_TARGET && !t->q.redo &&
	    th->target == t->q.target)
		ule_slow_end(s, i, ULE_SLOW_TARGET, "confirmed");
	else if (th->changed ? th->changed > t->q.at &&
			       th->target != t->q.target :
		 (was->known & ULE_FRITZ_HAS_TARGET) &&
		 th->target != was->target && th->target != t->q.sent)
		/* somebody turned its wheel: that is newer */
		ule_slow_end(s, i, ULE_SLOW_TARGET, "replaced");
}

/*
 * A readable message of device i: its last readings, and what kind of device
 * it is. A plug's state is held back while a command waits for the other one:
 * a report that crosses it still has the old state [CR 7590AX/A-0027].
 */
static void ule_readings(struct stubd *s, unsigned i, const uint8_t *p,
			 size_t n, uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];
	struct ule_dev *d = &s->ule_tab.dev[i];
	uint8_t kind = d->kind, lock = d->lock;
	const struct ule_fritz_thermo was = st->th;
	struct ule_rec r;
	uint32_t power, secs;
	unsigned got, recs = 0, sleep = 0;
	size_t off = 0;
	int on, thermo = 0, temps = 0;

	while (ule_rec_next(p, n, &off, &r)) {
		recs++;
		if (r.type == ULE_FRITZ_SLEEP && r.len >= 2u) {
			sleep = 1;
			st->sleep_min = (unsigned)(r.data[0] << 8 | r.data[1]);
			continue;
		}
		if (ule_fritz_firmware(&r, &st->fw_major, &st->fw_minor))
			continue;
		if ((!kind || kind == ULE_KIND_THERMO) &&
		    ule_fritz_thermo(&st->th, &r)) {
			kind = ULE_KIND_THERMO;
			thermo = 1;
			temps |= r.type == ULE_FRITZ_RTEMP;
			continue;
		}
		if (!kind && ule_fritz_is_radiator(&r)) {
			kind = ULE_KIND_THERMO;
			continue;
		}
		on = ule_fritz_switch_state(&r);
		if (on >= 0) {
			ule_tell(s, i, on, on ? "switch on" : "switch off");
			/* what is not encrypted turns no contact into a plug */
			if (!kind || d->alg == ULE_ALG_DSAA2)
				kind = ULE_KIND_PLUG;
			if (st->want >= 0 && on != st->want) {
				st->held = (int8_t)on;
			} else {
				st->on = (int8_t)on;
				st->want = st->held = -1;
			}
			continue;
		}
		on = ule_fritz_standby(&r, &power, &secs);
		if (on >= 0) {
			st->rule = on ? RULE_SET :
				   power || secs ? RULE_REST : RULE_NONE;
			st->rule_power = power;
			st->rule_s = secs;
			/* only what it says when asked after it counts */
			if (st->clearing == CLEAR_ASKED)
				ule_clear_end(s, i, st->rule == RULE_NONE ?
					      "done" : "failed",
					      st->rule == RULE_NONE ?
					      "confirmed" : "failed");
			else if (st->clearing == CLEAR_IDLE && st->cleared &&
				 !strcmp(st->cleared, "unanswered"))
				st->cleared = st->rule == RULE_NONE ?
					      "done" : "failed";
			if (st->clearing == CLEAR_IDLE)
				st->rule_at = 0;
			continue;
		}
		on = ule_fritz_led(&r);
		if (on >= 0) {
			st->led = (uint8_t)on;
			/* as with the rule */
			if (st->leding == LED_ASKED)
				ule_led_end(s, i, on == st->led_want ?
					    "done" : "failed");
			else if (st->leding == LED_IDLE && st->led_order &&
				 !strcmp(st->led_order, "unanswered"))
				st->led_order = on == st->led_want ?
						"done" : "failed";
			if (st->leding == LED_IDLE)
				st->led_at = 0;
			continue;
		}
		got = (unsigned)ule_fritz_read(&st->v, &r);
		if (got == ULE_FRITZ_HAS_TEMP) {
			st->temp_due = now + ULE_TEMP_MS;
			st->temp_tries = 0;
			st->ask_at = 0;
		}
		if (got == ULE_FRITZ_HAS_CONTACT) {
			if (!kind)
				kind = ULE_KIND_CONTACT;
			if (kind == ULE_KIND_CONTACT)
				ule_tell(s, i, st->v.open, st->v.open ?
					 "contact open" : "contact closed");
		}
	}
	if (thermo) {
		st->th_seen = now;
		st->needs_start = 0;
		if (st->th.known & ULE_FRITZ_HAS_LOCK)
			lock = st->th.lock ? ULE_LOCK_ON : ULE_LOCK_OFF;
		ule_thermo_told(s, i, &was, temps, now);
		/* without one, as while a window is open, the last one counts */
		if (temps && (st->th.known & ULE_FRITZ_HAS_TARGET)) {
			/* the old one again while "off" waits: not news */
			if (st->th.target < ULE_FRITZ_T_OFF &&
			    (st->th.target != st->last ||
			     !ule_order_open(&s->ule_tx[i])))
				st->resume = st->th.target;
			st->last = st->th.target;
		}
	}
	/*
	 * One that only says how long it sleeps has not had its start records
	 * [CR 7590AX/A-0034]; a contact says more [CR 7590AX/A-0023].
	 */
	if (s->audio.ule_send && st->start_due &&
	    (kind == ULE_KIND_THERMO || (!kind && sleep && recs == 1u))) {
		ule_slow_start(s, i, now);
	}
	if (!st->temp_due)
		st->temp_due = now + ULE_TEMP_MS;
	/* it has just reported, so it is there to be asked */
	if (kind == ULE_KIND_PLUG && s->audio.ule_send && !st->ask_at &&
	    now >= st->temp_due) {
		if (st->temp_tries < ULE_TEMP_TRIES)
			st->ask_at = now + ULE_ASK_MS;
		else
			st->v.known &= ~ULE_FRITZ_HAS_TEMP;
	}
	if (kind == ULE_KIND_PLUG && s->audio.ule_send && !st->rule &&
	    !st->rule_at && now >= st->rule_due &&
	    st->rule_tries < ULE_RULE_TRIES)
		st->rule_at = now + ULE_ASK_MS;
	/* after the rule: one of these queries at a time */
	if (kind == ULE_KIND_PLUG && s->audio.ule_send && !st->led &&
	    st->leding == LED_IDLE && !st->led_at && now >= st->led_due &&
	    st->led_tries < ULE_LED_TRIES &&
	    (st->rule || (st->rule_tries >= ULE_RULE_TRIES &&
			  now >= st->rule_due)))
		st->led_at = now + ULE_ASK_MS;
	st->heard = 1;
	st->seen = now;
	if (kind != d->kind || lock != d->lock) {
		d->kind = kind;
		d->lock = lock;
		if (ule_table_save(&s->ule_tab, ule_path(s)))
			printf("ule: cannot store the kind of device %u\n",
			       i + 1u);
	}
	s->ule_tx[i].q.tell = 0;
	ctl_ule_state(s, -1, i, now);
}

/*
 * What a plug has stored, after a query for it, and what a radiator controller
 * says: raw, as not all of its meaning is known.
 */
static void ule_stored(unsigned i, const uint8_t *p, size_t n)
{
	struct ule_rec r;
	size_t off = 0;
	unsigned k;

	while (ule_rec_next(p, n, &off, &r)) {
		switch (r.type) {
		case ULE_FRITZ_DEFAULT:
		case ULE_FRITZ_LED:
		case ULE_FRITZ_LOCK:
		case ULE_FRITZ_STANDBY:
		case ULE_FRITZ_COUNTDOWN:
		case ULE_FRITZ_SCHEDULES:
		case ULE_FRITZ_VERSION:
		case ULE_FRITZ_RSTATE:
		case ULE_FRITZ_RTEMP:
			break;
		default:
			continue;
		}
		printf("ule: device %u, record 0x%04x, %u bytes:", i + 1u,
		       (unsigned)r.type, (unsigned)r.len);
		for (k = 0; k < r.len; k++)
			printf(" %02x", r.data[k]);
		printf("\n");
	}
}

/*
 * The answer to the query for the week plan: a checksum, which only tells
 * whether there is one [CR 7590AX/A-0042 §6].
 */
static void ule_plan_sum(struct stubd *s, unsigned i, const struct ule_rec *r,
			 uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];
	uint16_t sum = 0;
	const int is = ule_fritz_plan_sum(r, &sum);
	unsigned k;

	if (!is)
		return;
	printf("ule: device %u, record 0x%04x, %u bytes:", i + 1u,
	       (unsigned)r->type, (unsigned)r->len);
	for (k = 0; k < r->len; k++)
		printf(" %02x", r->data[k]);
	printf("\n");
	if (is < 0)
		printf("ule: device %u: an answer about its week plan that we "
		       "do not know\n", i + 1u);
	else if (!sum)
		printf("ule: device %u holds no week plan\n", i + 1u);
	else if (sum == ULE_FRITZ_PLAN_EMPTY)
		printf("ule: device %u holds a week plan without switching "
		       "times\n", i + 1u);
	else
		printf("ule: device %u holds a week plan, checksum 0x%04x; "
		       "it does not say what is in it\n", i + 1u,
		       (unsigned)sum);
	st->plan_till = 0;
	st->plan_at = now;
}

/*
 * The week plan in a message of device i, for the log: raw, whatever its
 * layout, and in words if we know that (docs/ule-layer.md).
 */
static void ule_plan(struct stubd *s, unsigned i, const uint8_t *p, size_t n,
		     uint64_t now)
{
	static const char *const day[7] = { "Mon", "Tue", "Wed", "Thu", "Fri",
					    "Sat", "Sun" };
	struct ule_state *st = &s->ule_state[i];
	char text[ULE_FRITZ_PLAN_DAY_TEXT];
	const uint8_t *d;
	struct ule_rec r;
	unsigned k, first, days, times;
	size_t off = 0;
	int part;

	while (ule_rec_next(p, n, &off, &r)) {
		ule_plan_sum(s, i, &r, now);
		part = ule_fritz_plan(&r, &first, &days, &d);
		if (!part)
			continue;
		printf("ule: device %u, record 0x%04x, %u more, %u bytes:",
		       i + 1u, (unsigned)r.type, (unsigned)r.extra,
		       (unsigned)r.len);
		for (k = 0; k < r.len; k++)
			printf(" %02x", r.data[k]);
		printf("\n");
		if (part < 0) {
			printf("ule: device %u: a week plan of a layout we do "
			       "not know\n", i + 1u);
			st->plan_till = 0;
			st->plan_at = now;
			st->plan_half = 0;
			continue;
		}
		times = 0;
		for (k = 0; k < days; k++) {
			times += ule_fritz_plan_day(
				d + k * ULE_FRITZ_PLAN_DAY, text, sizeof(text));
			printf("ule: device %u: week plan, day %u (%s): %s\n",
			       i + 1u, first + k, day[first + k], text);
		}
		if (part == 1) {
			st->plan_half = 1;
			st->plan_times = times;
			continue;
		}
		if (!st->plan_half)
			printf("ule: device %u: the first part of its week "
			       "plan is missing\n", i + 1u);
		else if (st->plan_times + times)
			printf("ule: device %u: its week plan has %u switching "
			       "times\n", i + 1u, st->plan_times + times);
		else
			printf("ule: device %u: its week plan has no switching "
			       "times\n", i + 1u);
		st->plan_till = 0;
		st->plan_at = now;
		st->plan_half = 0;
	}
	/* one that does not fit: its length or the packet's end is wrong */
	if (off + 4u <= n && p[off] &&
	    (p[off + 1u] << 8 | p[off + 2u]) == (int)ULE_FRITZ_PLAN) {
		printf("ule: device %u, record 0x%04x, not readable, with its "
		       "header:", i + 1u, ULE_FRITZ_PLAN);
		for (; off < n; off++)
			printf(" %02x", p[off]);
		printf("\n");
	}
}

/* A readable message of device i: its question for the time. */
static void ule_answer(struct stubd *s, unsigned i, const uint8_t *p,
		       size_t n, uint64_t now)
{
	uint8_t out[ULE_PAYLOAD_TX_MAX], d[ULE_FRITZ_TIME_LEN];
	struct dect_time dt;
	struct ule_rec r;
	size_t off = 0, len = 0;
	long off_s;
	int trusted;

	if (!s->audio.ule_send)
		return;
	trusted = clock_now(s->audio.timesync, &dt, &off_s);
	while (ule_rec_next(p, n, &off, &r)) {
		if (r.type != ULE_FRITZ_TIME)
			continue;
		if (!trusted) {
			printf("ule: device %u's date-time not answered: our "
			       "clock is not set\n", i + 1u);
			return;
		}
		switch (ule_fritz_time_check(&r, &dt)) {
		case ULE_FRITZ_TIME_NONE:
			break;
		case ULE_FRITZ_TIME_GOOD:
			printf("ule: device %u asks for the time, its clock "
			       "is right\n", i + 1u);
			break;
		case ULE_FRITZ_TIME_DUE:
			if (s->ule_tx[i].q.pend ||
			    s->ule_tab.dev[i].kind == ULE_KIND_THERMO) {
				const uint64_t had = s->ule_tx[i].q.conf[
					ule_slow_bit(ULE_SLOW_TIME)];

				if (!(s->ule_tx[i].q.pend & ULE_SLOW_TIME) &&
				    (!had || now - had >= ULE_TIME_ONCE_MS))
					ule_slow_add(s, i, ULE_SLOW_TIME, now);
				return;
			}
			/* rounds to the minute [CR 7590AX/A-0024 §1] */
			if (!clock_ahead(s->audio.timesync, 30, &dt, &off_s))
				return;
			ule_fritz_time_set(d, &dt);
			memset(out, 0, sizeof(out));
			if (!ule_rec_put(out, sizeof(out), &len,
					 ULE_FRITZ_TIME, 0, d, sizeof(d)))
				(void)ule_send(s, i, out, len, "the time", 0,
					       now);
			return;
		}
	}
}

/* A 0x0152 of an enrolled device: decrypt it, log and answer it. */
void ule_rx_mail(struct stubd *s, const struct dect_mail *m, uint64_t now)
{
	char line[1024];
	struct ule_rx r;
	unsigned i;
	size_t n = 0, off;
	struct ule_rec rec;
	FILE *f;
	int k;

	if (ule_rx_decode(m, &r))
		return;
	k = ule_by_pmid(s, r.pmid);
	if (k < 0) {
		printf("ule: data from a device we do not hold\n");
		return;
	}
	i = (unsigned)k;
	f = ule_dump_open(s);
	if (f) {
		fprintf(f, "rx %u %02x", i + 1u, r.flags);
		ule_dump_hex(f, r.payload, ULE_PAYLOAD_LEN);
		fputc('\n', f);
		fclose(f);
	}
	if (s->ule_tab.dev[i].alg == ULE_ALG_DSAA) {
		ule_rx_plain(s, i + 1u, r.flags, r.payload);
		off = 0;
		if (ule_rec_next(r.payload, ULE_PAYLOAD_LEN, &off, &rec))
			ule_readings(s, i, r.payload, ULE_PAYLOAD_LEN, now);
		ule_stored(i, r.payload, ULE_PAYLOAD_LEN);
		ule_plan(s, i, r.payload, ULE_PAYLOAD_LEN, now);
		ule_answer(s, i, r.payload, ULE_PAYLOAD_LEN, now);
		fflush(stdout);
		return;
	}
	if (r.flags & ULE_RX_CONTROL)
		return;		/* not analysed [CR 7590AX/A-0019 §B.1] */
	if (ule_rx_empty(s, i + 1u, r.flags, r.payload)) {
		fflush(stdout);
		return;
	}
	switch (ule_sec_rx(&s->ule_sec[i], s->base.rfpi,
			   s->ule_tab.dev[i].number, r.payload, &n)) {
	case ULE_SEC_MSG:
		(void)ule_describe_records(s->ule_sec[i].buf, n, line,
					   sizeof(line));
		if (!s->audio.ule_quiet)
			printf("ule: device %u says, %u bytes:%s\n", i + 1u,
			       (unsigned)n, line);
		ule_readings(s, i, s->ule_sec[i].buf, n, now);
		ule_stored(i, s->ule_sec[i].buf, n);
		ule_plan(s, i, s->ule_sec[i].buf, n, now);
		ule_answer(s, i, s->ule_sec[i].buf, n, now);
		break;
	case ULE_SEC_MIC:
		printf("ule: device %u: wrong MIC, message dropped (%u in a "
		       "row)\n", i + 1u, s->ule_sec[i].bad);
		break;
	case ULE_SEC_FORM:
		/*
		 * An Energy 200 sends plain records right after its enrolment
		 * [CR 7590AX/A-0027]. For the log only: anyone could send them.
		 */
		off = 0;
		if (ule_rec_next(r.payload, ULE_PAYLOAD_LEN, &off, &rec)) {
			(void)ule_describe_records(r.payload, ULE_PAYLOAD_LEN,
						   line, sizeof(line));
			printf("ule: device %u, unencrypted, not used:%s\n",
			       i + 1u, line);
			break;
		}
		printf("ule: device %u: malformed message dropped\n", i + 1u);
		break;
	case ULE_SEC_NO_KEY:
		printf("ule: device %u: no key yet, it has to locate first\n",
		       i + 1u);
		break;
	case ULE_SEC_MORE:
		break;
	}
	fflush(stdout);
}

/*
 * -a ulekey: the first 8 bytes of the key to the chip (0x0208), as the stock
 * host does when a device locates [CR 7590AX/A-0020 §1]. It does so before
 * LOCATE-ACCEPT, we right after it. The two PIN bytes at the end stay 0, as
 * in dect_base_chip_key(). A bench option: the Energy 200 does not need it.
 */
static void ule_chip_key(struct stubd *s, const struct dect_ule_loc *l)
{
	struct dect_mail m;

	memset(&m, 0, sizeof(m));
	m.src = DECT_TASK_PCM;
	m.dst = DECT_TASK_CONTACT_DST;
	m.prim = 0x0208u;
	m.param[0] = l->handle;
	memcpy(&m.param[1], l->key, 8);
	m.param[24] = 0xFFu;
	m.param[25] = 0xFFu;
	m.param_len = 28;
	printf("ule: link key to the chip (0x0208)%s\n",
	       base_send(s, &m) ? " -- not sent" : "");
	memset(&m, 0, sizeof(m));
}

/*
 * dect_base's ule_located(): the key of its data, and its PMID for the chip
 * [CR 7590AX/A-0017, A-0019].
 */
static void base_ule_located(void *ctx, const struct dect_ule_loc *l)
{
	struct stubd *s = ctx;
	const int i = ule_table_find(&s->ule_tab, l->id, l->id_len);
	FILE *f;

	if (i < 0)
		return;
	/* the stock base sends an open job again too [CR 7590AX/A-0026 §1] */
	if (s->ule_tx[i].slow && s->ule_tx[i].waiting)
		s->ule_tx[i].q.redo = 1;
	s->ule_state[i].start_due = 1;
	if (s->ule_tab.dev[i].kind == ULE_KIND_THERMO && s->audio.ule_send) {
		s->ule_tx[i].q.again = 0;
		ule_slow_start(s, (unsigned)i, mono_ms());
	}
	if (l->alg == DECT_MM_ULE_DSAA2) {
		ule_sec_key(&s->ule_sec[i], l->key);
		/* what the chip still holds is under the old key */
		if (s->ule_tx[i].open) {
			const int was = s->ule_tx[i].waiting;

			printf("ule: device %d has a new key, its open jobs "
			       "dropped%s\n", i + 1,
			       ule_drop(s, (unsigned)i, ULE_DROP_JOBS) ?
			       " -- not sent" : "");
			if (was && s->ule_tx[i].cmd &&
			    ule_cmd_again(s, (unsigned)i, mono_ms())) {
				ctl_ule_job(s, (unsigned)i, s->ule_tx[i].job,
					    "retry");
			} else if (was && !s->ule_tx[i].slow) {
				ule_want_end(s, (unsigned)i, mono_ms());
				ctl_ule_job(s, (unsigned)i, s->ule_tx[i].job,
					    "failed");
			}
		}
	}
	/* after a power cut a plug reports no temperature until it is asked */
	s->ule_state[i].temp_due = 1;
	s->ule_state[i].temp_tries = 0;
	s->ule_state[i].ask_at = 0;
	/* and it may have been at another base meanwhile */
	s->ule_state[i].rule = RULE_UNKNOWN;
	s->ule_state[i].rule_tries = 0;
	s->ule_state[i].rule_due = 0;
	if (s->ule_state[i].clearing == CLEAR_IDLE) {
		s->ule_state[i].rule_at = 0;
		s->ule_state[i].cleared = NULL;
	}
	s->ule_state[i].led = 0;
	s->ule_state[i].led_tries = 0;
	s->ule_state[i].led_due = 0;
	if (s->ule_state[i].leding == LED_IDLE) {
		s->ule_state[i].led_at = 0;
		s->ule_state[i].led_order = NULL;
	}
	if (s->audio.ule_key)
		ule_chip_key(s, l);
	f = ule_dump_open(s);
	if (f) {
		fprintf(f, "auth %d %04x", i + 1,
			(unsigned)s->ule_tab.dev[i].number);
		ule_dump_hex(f, s->base.rfpi, sizeof(s->base.rfpi));
		ule_dump_hex(f, s->ule_tab.dev[i].uak, ULE_UAK_LEN);
		ule_dump_hex(f, l->rs, sizeof(l->rs));
		ule_dump_hex(f, l->rand_f, sizeof(l->rand_f));
		ule_dump_hex(f, l->rand_p, sizeof(l->rand_p));
		ule_dump_hex(f, l->key, sizeof(l->key));
		fputc('\n', f);
		fclose(f);
	}
	if (ule_pmid_mail(s, &s->ule_tab.dev[i], 1))
		printf("ule: could not send device %d's PMID\n", i + 1);
	else
		printf("ule: device %d located, its PMID entered in the "
		       "chip\n", i + 1);
	fflush(stdout);
}

/* A query of ours for what plug i has stored. */
static const char *ule_ask_stored(struct stubd *s, unsigned i, uint16_t type,
				  const char *what, uint64_t now)
{
	uint8_t d[ULE_FRITZ_ASK_MAX];
	unsigned k;

	for (k = 0; ule_asks[k].type != type; k++)
		;
	memset(d, 0, sizeof(d));
	memcpy(d, ule_asks[k].d, sizeof(ule_asks[k].d));
	return ule_cmd(s, i, type, d, ule_asks[k].n, what, 1, now);
}

/* The order for device i's LEDs goes out: 1, or 0 if there is none. */
static int ule_led_send(struct stubd *s, unsigned i, uint64_t now)
{
	struct ule_state *st = &s->ule_state[i];
	uint8_t d[ULE_FRITZ_LED_LEN];

	if (st->leding != LED_WAITS || now < st->led_at)
		return 0;
	ule_fritz_led_set(d, st->led_want);
	if (ule_cmd(s, i, ULE_FRITZ_LED, d, sizeof(d), st->led_want ==
		    ULE_FRITZ_LED_ON ? "LED on" : "LED off", 1, now)) {
		st->led_at = now + ULE_ASK_MS;
		return 1;
	}
	/* its time runs from the command */
	s->ule_tx[i].c.until = st->led_until;
	st->leding = LED_SENT;
	st->led_out = st->led_want;
	st->led_job = s->ule_tx[i].job;
	st->led_went = 1;
	return 1;
}

/* What is due for device i: its command once more, the LEDs, a query. */
static void ule_due(struct stubd *s, unsigned i, uint64_t now)
{
	static const uint8_t get[1] = { ULE_FRITZ_GET };
	struct ule_state *st = &s->ule_state[i];
	struct ule_tx *t = &s->ule_tx[i];
	const char *why;

	if (t->c.again) {
		if (now >= t->c.until) {
			t->c.again = 0;
			printf("ule: device %u: %s expired after %u s\n",
			       i + 1u, t->c.what, ULE_CMD_WAIT_MS / 1000u);
			ctl_ule_job(s, i, t->job, "expired");
		} else if (now >= t->c.again && !t->waiting) {
			/* as the stock base [CR 7590AX/A-0024 §2] */
			(void)ule_drop(s, i, ULE_DROP_JOBS | ULE_DROP_MORE);
			why = ule_cmd_send(s, i, now);
			if (why && !ule_cmd_again(s, i, now))
				t->c.again = t->c.until;	/* expires */
		}
		fflush(stdout);
		return;
	}
	if (t->waiting)
		return;
	if (ule_led_send(s, i, now)) {
		fflush(stdout);
		return;
	}
	if ((!st->ask_at || now < st->ask_at) &&
	    (!st->rule_at || now < st->rule_at)) {
		if (!st->led_at || now < st->led_at || st->leding == LED_WAITS)
			return;
		why = ule_ask_stored(s, i, ULE_FRITZ_LED,
				     "a query for the LEDs", now);
		st->led_tries++;
		st->led_due = now + ULE_TEMP_MS;
		st->led_at = 0;
		if (st->leding == LED_DELIVERED && why)
			st->led_at = now + ULE_ASK_MS;
		else if (st->leding == LED_DELIVERED)
			st->leding = LED_ASKED;
		fflush(stdout);
		return;
	}
	if (!st->ask_at || now < st->ask_at) {
		why = ule_ask_stored(s, i, ULE_FRITZ_STANDBY,
				     "a query for the standby rule", now);
		st->rule_tries++;
		st->rule_due = now + ULE_TEMP_MS;
		st->rule_at = 0;
		if (st->clearing == CLEAR_DELIVERED && why)
			st->rule_at = now + ULE_ASK_MS;
		else if (st->clearing == CLEAR_DELIVERED)
			st->clearing = CLEAR_ASKED;
		fflush(stdout);
		return;
	}
	/* it has located: the one we know may be from before a power cut */
	if (st->temp_due == 1)
		st->v.known &= ~ULE_FRITZ_HAS_TEMP;
	(void)ule_cmd(s, i, ULE_FRITZ_TEMP, get, sizeof(get),
		      "a query for the temperature", 1, now);
	st->temp_due = now + ULE_TEMP_MS;
	st->temp_tries++;
	st->ask_at = 0;
	fflush(stdout);
}

/* -a ulereg, every loop pass. */
void ule_tick(struct stubd *s, uint64_t now)
{
	unsigned i;

	if (s->sess.state != DECT_SESS_UP || s->xmail_idx < s->n_xmail)
		return;
	/* the chip keeps no PMID over a restart [CR 7590AX/A-0013 §3] */
	if (!s->ule_restored) {
		s->ule_restored = 1;
		for (i = 0; i < s->ule_tab.n; i++)
			(void)ule_pmid_mail(s, &s->ule_tab.dev[i], 1);
		if (s->ule_tab.n)
			printf("ule: %u stored PMID%s entered in the chip\n",
			       s->ule_tab.n, s->ule_tab.n == 1 ? "" : "s");
	}
	for (i = 0; i < s->ule_tab.n; i++) {
		struct ule_tx *t = &s->ule_tx[i];

		if (s->ule_state[i].want >= 0 &&
		    now >= s->ule_state[i].want_until)
			ule_want_end(s, i, now);
		ule_clear_due(s, i, now);
		ule_led_due(s, i, now);
		{
			const int slow = ule_slow_due(s, i, now);

			if (t->q.tell) {
				t->q.tell = 0;
				ctl_ule_state(s, -1, i, now);
			}
			if (slow)
				continue;
		}
		ule_due(s, i, now);
		if (t->waiting && t->cmd) {
			/* late, a command would do harm: out of the chip */
			if (now >= t->c.until) {
				printf("ule: device %u, job %u expired after "
				       "%u s, dropped%s\n", i + 1u,
				       (unsigned)t->job, ULE_CMD_WAIT_MS / 1000u,
				       ule_drop(s, i, ULE_DROP_JOBS) ?
				       " -- not sent" : "");
				ctl_ule_job(s, i, t->job, "expired");
				fflush(stdout);
			} else if (t->pages &&
				   now - t->since >= ule_page_ms[t->pages - 1u]) {
				t->pages--;
				ule_page(s, i);
				fflush(stdout);
			}
			continue;
		}
		if (!t->waiting || now - t->since < ULE_TX_WAIT_MS)
			continue;
		t->waiting = 0;		/* it still counts as open */
		printf("ule: device %u, job %u: not confirmed after "
		       "%u s, the chip may still hold it\n", i + 1u, (unsigned)t->job,
		       ULE_TX_WAIT_MS / 1000u);
		ctl_ule_job(s, i, t->job, "expired");
	}
	/* one window, one device, as for a handset; once its link is gone */
	if (s->ule_enrolled && !s->base.main_link.active) {
		s->ule_enrolled = 0;
		if (s->base.reg_open)
			reg_window(s, 0, 0, now, "ULE device enrolled");
	}
}

const struct dect_base_ops base_ops = {
	.save = base_save, .send = base_send, .random = base_random,
	.log = base_log, .install = base_install, .event = base_event,
	.pump = base_pump, .lanes = base_lanes, .forget = base_forget,
	.mask = base_mask, .clock = base_clock, .named = base_named,
	.wall = base_wall, .switched = base_switched, .link_up = base_link_up,
	.side_down = base_side_down, .registered = base_registered,
	.call_up = base_call_up, .side_call = base_side_call,
	.swapped = base_swapped, .cap_learned = base_cap_learned,
	.call_down = base_call_down,
	.ule_registered = base_ule_registered,
	.ule_find = base_ule_find, .ule_located = base_ule_located,
	.nwk_in = base_nwk,
};

/* Load the stored subscription, if any. Returns 1 when a record was adopted. */
int sub_load(struct stubd *s)
{
	struct sub_record r;
	int fd;
	ssize_t n;

	if (!s->sub_path)
		return 0;
	fd = open(s->sub_path, O_RDONLY);
	if (fd < 0)
		return 0;
	n = read(fd, &r, sizeof(r));
	close(fd);
	/*
	 * Two sizes are valid: the original record, and the current one that
	 * adds the call identities. Checking the size against the matching
	 * magic keeps an old file loading instead of being discarded, which
	 * would silently lose the subscription.
	 */
	if (!((n == (ssize_t)sizeof(struct sub_record_v1) &&
	       r.magic == SUB_MAGIC) ||
	      (n == (ssize_t)sizeof(r) && r.magic == SUB_MAGIC2)) ||
	    r.port_id_len > DECT_MM_PORTID_MAX)
		return 0;
	memcpy(s->base.rec.uak, r.uak, DECT_MM_UAK_LEN);
	s->base.rec.uak_valid = 1;
	/*
	 * The record has always carried the MM portable identity and we have
	 * never restored it, so the identity gate in on_locate_request() could
	 * not fire: measured 2026-10-23, a handset we hold no record for had
	 * its location registration accepted anyway.
	 */
	if (r.port_id_len && r.port_id_len <= DECT_MM_PORTID_MAX) {
		memcpy(s->base.rec.port_id, r.port_id, r.port_id_len);
		s->base.rec.port_id_len = r.port_id_len;
	}
	if (r.magic == SUB_MAGIC2 && r.cc_port_id_len <= DECT_CC_ID_MAX &&
	    r.cc_fixed_id_len <= DECT_CC_ID_MAX) {
		memcpy(s->base.rec.cc_port_id, r.cc_port_id, sizeof(s->base.rec.cc_port_id));
		s->base.rec.cc_port_id_len = r.cc_port_id_len;
		memcpy(s->base.rec.cc_fixed_id, r.cc_fixed_id, sizeof(s->base.rec.cc_fixed_id));
		s->base.rec.cc_fixed_id_len = r.cc_fixed_id_len;
		/*
		 * Older records carry no MM identity -- sub_save() stores
		 * reg.mm.port_id, which is empty unless the handset registered
		 * in this session, so every stored file has port_id_len = 0.
		 * The CC portable identity is the same handset and the same
		 * bytes: the A540's record holds 80 a8 02 de ad 00 01 and that
		 * is exactly what its {LOCATE-REQUEST} puts in
		 * <<PORTABLE-IDENTITY>>. Use it so the gate has something to
		 * compare against.
		 */
		if (!s->base.rec.port_id_len && r.cc_port_id_len &&
		    r.cc_port_id_len <= DECT_MM_PORTID_MAX) {
			memcpy(s->base.rec.port_id, r.cc_port_id, r.cc_port_id_len);
			s->base.rec.port_id_len = r.cc_port_id_len;
		}
		/*
		 * Call identities that are not the subscribed handset's were
		 * learned from another handset's call (see the learning gate
		 * where they are kept) and would address every incoming call
		 * to it. GAP table 10 makes a PT's {CC-SETUP} carry its IPUI,
		 * the identity it registered with, so the two must agree.
		 * Drop them; the handset's next call teaches the right pair.
		 */
		if (s->base.rec.cc_port_id_len &&
		    (s->base.rec.cc_port_id_len != s->base.rec.port_id_len ||
		     memcmp(s->base.rec.cc_port_id, s->base.rec.port_id,
			    s->base.rec.port_id_len))) {
			memset(s->base.rec.cc_port_id, 0, sizeof(s->base.rec.cc_port_id));
			memset(s->base.rec.cc_fixed_id, 0, sizeof(s->base.rec.cc_fixed_id));
			s->base.rec.cc_port_id_len = 0;
			s->base.rec.cc_fixed_id_len = 0;
			printf("sub: *** stored call identities belong to "
			       "ANOTHER handset *** -- dropped; they are "
			       "relearned from this handset's next call\n");
		}
	}
	printf("sub: identity gate %s (%zu bytes)\n",
	       s->base.rec.port_id_len ? "armed" : "DISABLED -- no stored identity",
	       s->base.rec.port_id_len);
	/*
	 * Honour the slot the record was saved with, unless -a subslot=N said
	 * otherwise. Without this a handset enrolled in slot 3 came back as
	 * slot 1 on the next run, taking another handset's UAK slot and TPUI
	 * with it.
	 */
	if ((!s->audio.sub_slot || s->base.cur != 0) &&
	    r.slot >= 1u && r.slot <= DECT_MM_MAX_SLOT)
		s->base.rec.slot = r.slot;	/* subslot= is the ring target's only */
	printf("sub: restored subscription for slot %u from %s%s\n",
	       r.slot, s->sub_path,
	       s->base.rec.cc_fixed_id_len ? " (with call identities)" : "");
	return 1;
}

/*
 * holdback=MS (docs/journals/multicell-experiments.md, test M2): every store but the
 * first stays out of the chip until MS after start, as if a controller
 * pushed it then. The host still holds them; only the chip lacks the key.
 */
static int held_back(const struct stubd *s, unsigned i)
{
	if (s->audio.no_chip_keys)	/* every slot cleared, no key at all */
		return 1;
	if (i < s->base.n_hs && s->base.remote[i] && !s->base.fetched[i])
		return 1;		/* a roamer: not in this cell's chip */
	return s->audio.holdback_ms && !s->holdback_done && i != 0;
}

static void install_subscription(struct stubd *s, uint8_t slot,
				 const uint8_t uak[DECT_MM_UAK_LEN]);

/* The controller's answer: hold the fetched record on the main link. */
static void fetch_keep(struct stubd *s)
{
	if (s->fetch_idx < 0)
		return;
	s->base.fetched[s->fetch_idx] = 1;	/* the next link holds it from hs[] */
	if (s->base.main_link.active)
		(void)dect_mm_hold(&s->base.main_link.link.mm,
				   s->base.hs[s->fetch_idx].port_id,
				   s->base.hs[s->fetch_idx].port_id_len,
				   (uint8_t)s->base.hs[s->fetch_idx].slot, NULL,
				   s->fetch_idx);
}

/*
 * Test M4 (docs/journals/multicell-experiments.md): play the controller for a
 * roamer. MM holds a {LOCATE-REQUEST} from an identity this link does not
 * know; if it is the remote= store's, its record "arrives" fetchdelay ms
 * after the request, and the request is answered. Times are from the
 * request, so the handset's patience is measured, not ours.
 */
void fetch_tick(struct stubd *s, uint64_t now)
{
	const uint8_t *id;
	size_t len;
	unsigned i, delay;
	int r, setup;

	if (!s->audio.remote_path)
		return;
	/* a held LOCATE-REQUEST, or a held CC-SETUP from a roamer that did
	 * not locate (same location area) */
	if (s->base.main_link.active &&
	    dect_mm_locate_pending(&s->base.main_link.link.mm, &id, &len))
		setup = 0;
	else if (s->base.main_link.active &&
		 dect_link_setup_pending(&s->base.main_link.link, &id, &len))
		setup = 1;
	else {
		/*
		 * The handset stopped waiting (a list access it closed after
		 * 1.7 s, M4-15000-063617), or its link went down. The
		 * controller's answer arrives anyway and is kept: dropping it
		 * left the roamer unknown, and every later attempt was turned
		 * away as a stranger. The fetch belongs to the handset, not
		 * the link: a new link does not cancel it (M4-15000-063907).
		 */
		if (!s->fetch_req_ms || now < s->fetch_at)
			return;
		fetch_keep(s);
		printf("fetch: record arrived at +%llu ms after the request; "
		       "the handset had stopped waiting -- kept for its next "
		       "attempt\n",
		       (unsigned long long)(now - s->fetch_req_ms));
		fflush(stdout);
		s->fetch_req_ms = 0;
		s->fetch_at = 0;
		return;
	}
	if (!s->fetch_req_ms) {
		s->fetch_req_ms = now;
		s->fetch_idx = -1;
		for (i = 0; i < s->base.n_hs; i++)
			if (s->base.remote[i] && s->base.hs[i].port_id_len == len &&
			    !memcmp(s->base.hs[i].port_id, id, len))
				s->fetch_idx = (int)i;
		/*
		 * A record fetched earlier this run is here already: a
		 * {CC-SETUP} held behind the {LOCATE-REQUEST} that fetched
		 * it is served at once. Waiting again let the A540's
		 * <CC.03> (20 s) run out (M4-30000-x-054928).
		 */
		delay = s->fetch_idx < 0 ? 0u :
			s->base.fetched[s->fetch_idx] ? 0u :
			s->audio.fetch_delay_ms;
		s->fetch_at = now + delay;
		printf("fetch: %s from a handset this cell does not hold -- %s "
		       "(simulated, %u ms)\n",
		       setup ? "CC-SETUP" : "LOCATE-REQUEST",
		       s->fetch_idx < 0 ? "unknown to the controller too" :
		       s->base.fetched[s->fetch_idx] ? "record already fetched" :
						     "asking the controller",
		       delay);
	}
	if (s->base.main_link.link.mm.stats.locate_retrans != s->fetch_retrans_seen) {
		s->fetch_retrans_seen = s->base.main_link.link.mm.stats.locate_retrans;
		printf("fetch: the handset repeated its LOCATE-REQUEST at +%llu "
		       "ms\n", (unsigned long long)(now - s->fetch_req_ms));
	}
	if (now < s->fetch_at)
		return;
	fetch_keep(s);
	r = setup ? dect_link_setup_resume(&s->base.main_link.link, now)
		  : dect_mm_locate_resume(&s->base.main_link.link.mm);
	printf("fetch: %s at +%llu ms after the request\n",
	       setup ? (r > 0 ? "CC-SETUP served" : "CC-SETUP turned away")
		     : (r > 0 ? "LOCATE-ACCEPT sent" : "LOCATE-REJECT sent"),
	       (unsigned long long)(now - s->fetch_req_ms));
	fflush(stdout);
	s->fetch_req_ms = 0;
	s->fetch_at = 0;
	dect_link_drain(&s->base.main_link.link, now);
	pump_lapc(s);
}

/*
 * A handset's capability as it last reported it, kept beside its store as
 * <store>.cap ("part3 0|1" and "ng 0|1"): a handset reports it only with a
 * location registration, which it may not repeat for hours after the base
 * restarts, and without it an A540 rings with no number and no line.
 */
static void cap_save(const struct stubd *s, unsigned i)
{
	char path[256];
	FILE *f;

	snprintf(path, sizeof(path), "%s.cap", s->hs[i].path);
	f = fopen(path, "w");
	if (!f)
		return;
	fprintf(f, "part3 %d\nng %d\n", s->base.cap[i].part3, s->base.cap[i].ng);
	fclose(f);
}

void cap_load(struct stubd *s, unsigned i)
{
	char path[256], key[8];
	int v, got = 0;
	FILE *f;

	snprintf(path, sizeof(path), "%s.cap", s->hs[i].path);
	f = fopen(path, "r");
	if (!f)
		return;
	while (fscanf(f, "%7s %d", key, &v) == 2) {
		if (!strcmp(key, "part3"))
			s->base.cap[i].part3 = v != 0, got |= 1;
		else if (!strcmp(key, "ng"))
			s->base.cap[i].ng = v != 0, got |= 2;
	}
	fclose(f);
	if (got != 3)
		return;
	s->base.cap[i].known = 1;
	printf("cap: %s reported %s (remembered)\n", s->hs[i].path,
	       s->base.cap[i].part3 ? "NG-DECT Part 3" :
	       s->base.cap[i].ng ? "NG-DECT Part 1" : "GAP only");
}

/*
 * Learn each handset's <<TERMINAL-CAPABILITY>> from whichever link carried
 * its {LOCATE-REQUEST}, matched by the IPUI that link adopted, log it once
 * and keep it beside its store (cap_save()).
 */
void cap_tick(struct stubd *s, struct dect_link *l)
{
	dect_base_cap_tick(&s->base, l);
	fflush(stdout);
}

/* dect_base's cap_learned(): beside the store, for the next start. */
static void base_cap_learned(void *ctx, unsigned i)
{
	cap_save(ctx, i);
}

/*
 * Say so, once, when LAPC gave up after N250 retransmissions and released
 * the link (EN 300 175-4 §9.2.3.6; new 2026-10-28). Loud on purpose: the
 * corpus does not count retransmissions, so whether a working link ever
 * needs more than three is unmeasured, and a false release must show.
 */
void lapc_failed_note(struct stubd *s, struct dect_link *l,
			     const char *which)
{
	dect_base_lapc_note(&s->base, l, which);
	fflush(stdout);
}

/* -a nlr: the release after a call is the library's (dect_base.h, S3u). */
void nlr_tick(struct stubd *s, uint64_t now)
{
	dect_base_registration_tick(&s->base, now);
	dect_base_nlr_tick(&s->base, now);
	fflush(stdout);
}

/* The main link's call rings: the name, or infoie= (dect_base.h, S3r). */
void info_tick(struct stubd *s, uint64_t now)
{
	dect_base_info_tick(&s->base, now);
}

/* Authenticate first (dect_base_call_auth_ok(), S3p). */
int call_auth_ok(const struct stubd *s, const struct dect_link *l)
{
	return dect_base_call_auth_ok(&s->base, l);
}

/*
 * Overlap receiving: accept a handset-placed call once its digits have
 * been quiet for dialwait ms. Stands in for a dial plan or the
 * controller, which would decide on the number instead.
 */
void dial_tick(struct stubd *s, uint64_t now)
{
	dect_base_main_dial_tick(&s->base, now);
	fflush(stdout);
}

/* alertms / bindfirst: send the CONNECT once its conditions hold. */
void connect_tick(struct stubd *s, uint64_t now)
{
	dect_base_connect_tick(&s->base, now);
}

void holdback_tick(struct stubd *s, uint64_t now)
{
	unsigned i;

	if (!s->audio.holdback_ms || s->holdback_done || !s->sub_restored ||
	    now - g_start < s->audio.holdback_ms)
		return;
	s->holdback_done = 1;
	for (i = 1; i < s->base.n_hs; i++) {
		const uint8_t *uak = i == s->base.cur ? s->base.rec.uak : s->base.hs[i].uak;
		int valid = i == s->base.cur ? s->base.rec.uak_valid : s->base.hs[i].uak_valid;

		if (!s->base.loaded[i] || !valid)
			continue;
		install_subscription(s, (uint8_t)hs_slot(s, i), uak);
		printf("sub: holdback over: %s installed in chip slot %u at "
		       "t=%llu ms\n", s->hs[i].path, hs_slot(s, i),
		       (unsigned long long)(now - g_start));
	}
	send_subscription_tail(s);	/* the mask now includes them */
	fflush(stdout);
}

/* Does any handset we hold have a key to put in the chip? */
int any_uak(const struct stubd *s)
{
	unsigned i;

	if (s->base.rec.uak_valid)
		return 1;
	for (i = 0; i < s->base.n_hs; i++)
		if (i != s->base.cur && s->base.loaded[i] && s->base.hs[i].uak_valid)
			return 1;
	return 0;
}

/*
 * Clear every subscription slot we do not own.
 *
 * The chip keeps a subscription table of its own and it SURVIVES our daemon:
 * we only ever write one slot, so a handset enrolled in an earlier session
 * stays reachable in another slot for ever. Measured 2026-10-23:
 *
 *   vF426  slot 1 = handset A, slots 2..6 untouched -> 51 connections, every
 *          one of them from handset B, which our store did not contain
 *   vF427  slot 1 = handset A, slots 2..6 cleared   -> 0 connections, no
 *          C-plane traffic at all
 *
 * So the base was accepting a handset it had no record of, which is wrong
 * under GAP -- an FP serves subscribed handsets -- and it made every identity
 * question this week ambiguous, because the store said one thing and the air
 * another. [CR A-0065] decodes 0x0247 as {slot, op (0 = clear, 1 = set),
 * flag}, which is what makes the fix a three-byte mail per slot.
 */
static uint8_t live_slot_mask(const struct stubd *s);

static void clear_foreign_slots(struct stubd *s, uint8_t keep,
				unsigned keep_mask)
{
	dect_base_slot_clear(&s->base, keep_mask);
	/*
	 * ...and now check it actually happened. The clear is 0x0247, which
	 * has no reply and no error path, so until today "cleared" meant
	 * "asked". vF426 is what asking without checking looks like.
	 */
	dect_base_slot_audit(&s->base, keep, live_slot_mask(s), mono_ms());
}

/*
 * Every handset we hold goes into its chip slot, the current one last so its
 * read-back is the one outstanding; only slots no store uses are cleared.
 * With one store loaded this is what it always was.
 */
void send_subscription(struct stubd *s)
{
	uint8_t slot = stubd_sub_slot(s);
	unsigned keep = s->base.rec.uak_valid && !held_back(s, s->base.cur) ? 1u << slot : 0u;
	unsigned i;

	for (i = 0; i < s->base.n_hs; i++) {
		unsigned hsl = hs_slot(s, i);

		if (i != s->base.cur && s->base.loaded[i] && s->base.hs[i].uak_valid &&
		    hsl >= 1u && hsl <= DECT_MM_MAX_SLOT && !held_back(s, i))
			keep |= 1u << hsl;
	}
	clear_foreign_slots(s, slot, keep);
	for (i = 0; i < s->base.n_hs; i++) {
		unsigned hsl = hs_slot(s, i);

		if (i != s->base.cur && s->base.loaded[i] && s->base.hs[i].uak_valid &&
		    hsl >= 1u && hsl <= DECT_MM_MAX_SLOT && hsl != slot &&
		    !held_back(s, i)) {
			install_subscription(s, (uint8_t)hsl, s->base.hs[i].uak);
			printf("sub: %s installed in chip slot %u\n",
			       s->hs[i].path, hsl);
		}
	}
	if (s->base.rec.uak_valid && !held_back(s, s->base.cur)) {
		install_subscription(s, slot, s->base.rec.uak);
		/* [CR A-0085] the only check */
		dect_base_uak_verify(&s->base, slot, mono_ms());
	}
	if (s->audio.install_dummy) {	/* A-0134 bench test: the install mask without a key */
		char spec[40];

		snprintf(spec, sizeof(spec), "0x22:0x02:0x0247:%02x0100",
			 s->audio.install_dummy);
		if (!send_mail_spec(s, spec))
			printf("sub: slot %u installed with 0x0247 and NO key "
			       "(installdummy)\n", s->audio.install_dummy);
	}
	send_subscription_tail(s);
}

/*
 * Put a handset into its chip slot so it holds standby and is reachable:
 * 0x0247 {slot, op 1, flag} then 0x020A {slot, UAK[16], config}, to STUB
 * task 0x02, in that order [CR A-0026]. send_subscription_tail() follows
 * with 0x017C.
 */
static void install_subscription(struct stubd *s, uint8_t slot,
				 const uint8_t uak[DECT_MM_UAK_LEN])
{
	(void)dect_base_slot_install(&s->base, slot, uak);	/* the log masks the UAK */
}

/*
 * The slots holding a live 0x020A record, as 0x017c wants them
 * [CR A-0129]: the same set send_subscription() installs.
 */
static uint8_t live_slot_mask(const struct stubd *s)
{
	unsigned i, mask = 0;

	for (i = 0; i < s->base.n_hs; i++) {
		unsigned sl = hs_slot(s, i);
		int valid = i == s->base.cur ? s->base.rec.uak_valid
					: s->base.loaded[i] && s->base.hs[i].uak_valid;

		if (valid && sl >= 1u && sl <= DECT_MM_MAX_SLOT &&
		    !held_back(s, i))
			mask |= 1u << (sl - 1u);
	}
	return (uint8_t)mask;
}

void send_subscription_tail(struct stubd *s)
{
	uint8_t mask = s->audio.slot_mask_fixed ? s->audio.slot_mask
						: live_slot_mask(s);

	/*
	 * 0x017C {00, mask}: the handsets locked in (see audio_cfg.slot_mask,
	 * [CR A-0129]). Stock sends it right after the 0x020A records and
	 * after every deregistration.
	 */
	dect_base_slot_mask(&s->base, mask);
	if (s->audio.slot_mask_fixed && !s->audio.no_slot_cfg)
		printf("sub: the mask is pinned by slotmask=\n");
}

void park_record(const char *how)
{
	FILE *f = fopen_private(PARK_RECORD);

	if (!f || fprintf(f, "%s\n", how) < 0 || fclose(f))
		fprintf(stderr, "reg: %s not written\n", PARK_RECORD);
}

static void park_read(struct stubd *s, uint32_t addr)
{
	chip_mem_read(s, addr, 1);
}

/* After the park mails are out: read the park back, where we know how. */
int park_check_start(struct stubd *s, uint64_t now)
{
	if (strcmp(s->stub_name, DECT_STUB_0688) || s->tx_slot < 0)
		return 0;
	s->park_radio = s->park_timer = -1;
	s->park_check_at = now;
	park_read(s, PARK_0688_RADIO);
	park_read(s, PARK_0688_TIMER);
	return 1;
}

static void park_check_reply(struct stubd *s, uint32_t addr, uint8_t v)
{
	if (addr == PARK_0688_RADIO)
		s->park_radio = v;
	else if (addr == PARK_0688_TIMER)
		s->park_timer = v;
}

/*
 * Both answers in, or given up: say what the chip holds. Returns 1 then.
 * A missing answer is asked for once more: one service stop of six on
 * 2026-10-29 got none within 1 s, for no reason we could find.
 */
int park_check_done(struct stubd *s, uint64_t now)
{
	if ((s->park_radio < 0 || s->park_timer < 0) &&
	    now - s->park_check_at < PARK_CHECK_MS)
		return 0;
	if ((s->park_radio < 0 || s->park_timer < 0) &&
	    !s->park_check_retried) {
		s->park_check_retried = 1;
		s->park_check_at = now;
		printf("reg: park read-back: no answer within %u ms, asking "
		       "again\n", PARK_CHECK_MS);
		if (s->park_radio < 0)
			park_read(s, PARK_0688_RADIO);
		if (s->park_timer < 0)
			park_read(s, PARK_0688_TIMER);
		return 0;
	}
	if (s->park_radio == 0 && s->park_timer == 0) {
		printf("reg: park verified on the chip: radio switch "
		       "0x%04X = 00, beacon timer cancelled (0x%04X = 00)\n",
		       PARK_0688_RADIO, PARK_0688_TIMER);
		park_record("verified");
	} else if (s->park_radio < 0 || s->park_timer < 0)
		printf("reg: PARK NOT VERIFIED -- no read-back from the chip "
		       "within %u ms\n", PARK_CHECK_MS);
	else
		printf("reg: PARK NOT VERIFIED -- radio switch 0x%04X = %02x, "
		       "beacon timer 0x%04X = %02x (both should be 00)\n",
		       PARK_0688_RADIO, (unsigned)s->park_radio,
		       PARK_0688_TIMER, (unsigned)s->park_timer);
	return 1;
}

/*
 * -a memdump: print the bytes of a reply whose range lies outside the
 * subscription tables (key table and identity block, 0x9518..0x95E3; the
 * masks after them are readable), so a probe of chip RAM can be read without -p. -p also shows box identity
 * data in other mails; this line shows only what the probe asked for.
 */
static void mem_probe_log(struct stubd *s, const struct dect_mail *m,
			  uint32_t addr)
{
	uint32_t n = m->param_len - 7u, i;

	if (!s->audio.n_memdump || !n)
		return;
	if (addr < 0x95E4u && addr + n > SUB_UAK_BASE)
		return;
	printf("[%5llu] mem: probe 0x%05x len %u:",
	       (unsigned long long)(mono_ms() - g_start), addr, n);
	for (i = 0; i < n && 7u + i < sizeof(m->param); i++)
		printf(" %02x", m->param[7u + i]);
	printf("\n");
}

/*
 * A 0xFFF1 answer from the chip: our own park's read-back, then the
 * library's subscription read-back and slot audit (S2.2b).
 */
void mem_reply(struct stubd *s, const struct dect_mail *m)
{
	uint32_t addr;

	if (m->param_len < 7u || m->param[0] != 0x08u)
		return;
	addr = (uint32_t)m->param[1] | ((uint32_t)m->param[2] << 8)
	     | ((uint32_t)m->param[3] << 16) | ((uint32_t)m->param[4] << 24);
	if (s->park_check_at && m->param_len > 7u)
		park_check_reply(s, addr, m->param[7]);
	mem_probe_log(s, m, addr);
	dect_base_mem_reply(&s->base, m);
	fflush(stdout);
}
