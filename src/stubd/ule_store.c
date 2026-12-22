/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The ULE device table and its file: see ule_store.h. */
#define _POSIX_C_SOURCE 200809L	/* fchmod() */
#include "ule_store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The file: "DUL4", then per device 42 bytes: id_len, id[20], uak[16],
 * number (big-endian), algorithm, kind, lock. "DUL3" has no lock, and is still
 * written if there is no thermostat; "DUL2" had no kind, "DUL1" no algorithm
 * either: all DSAA2.
 */
#define MAGIC		"DUL4"
#define MAGIC_3		"DUL3"
#define MAGIC_2		"DUL2"
#define MAGIC_1		"DUL1"
#define MAGIC_LEN	4u
#define REC_LEN		42u
#define REC_LEN_3	41u
#define REC_LEN_2	40u
#define REC_LEN_1	39u
#define FILE_MAX	(MAGIC_LEN + ULE_DEV_MAX * REC_LEN)

int ule_table_find(const struct ule_table *t, const uint8_t *id, size_t len)
{
	unsigned i;

	for (i = 0; i < t->n; i++)
		if (len && t->dev[i].id_len == len &&
		    !memcmp(t->dev[i].id, id, len))
			return (int)i;
	return -1;
}

uint16_t ule_table_number(const struct ule_table *t, uint16_t first,
			  uint16_t count)
{
	unsigned k, i;

	if (!first)
		return 0;
	for (k = 0; k < count && first + k <= 0xFFFFu; k++) {
		for (i = 0; i < t->n && t->dev[i].number != first + k; i++)
			;
		if (i == t->n)
			return (uint16_t)(first + k);
	}
	return 0;
}

int ule_table_put(struct ule_table *t, const struct ule_dev *d)
{
	uint16_t number = d->number;
	uint8_t kind = d->kind;
	int i;

	if (!d->id_len || d->id_len > ULE_ID_MAX)
		return -1;
	i = ule_table_find(t, d->id, d->id_len);
	if (i < 0) {
		if (t->n >= ULE_DEV_MAX)
			return -1;
		i = (int)t->n++;
	} else {
		if (!number)
			number = t->dev[i].number;
		if (!kind)
			kind = t->dev[i].kind;
	}
	t->dev[i] = *d;
	t->dev[i].number = number;
	t->dev[i].kind = kind;
	return i;
}

const char *ule_kind_name(uint8_t kind)
{
	return kind == ULE_KIND_PLUG ? "plug" :
	       kind == ULE_KIND_CONTACT ? "contact" :
	       kind == ULE_KIND_THERMO ? "thermostat" : NULL;
}

void ule_table_del(struct ule_table *t, unsigned i)
{
	if (i >= t->n)
		return;
	t->n--;
	memmove(&t->dev[i], &t->dev[i + 1u],
		(t->n - i) * sizeof(t->dev[0]));
	memset(&t->dev[t->n], 0, sizeof(t->dev[0]));
}

int ule_table_load(struct ule_table *t, const char *path)
{
	uint8_t buf[FILE_MAX + 1u];
	size_t len = 0, off, rec;
	ssize_t r;
	int fd;

	memset(t, 0, sizeof(*t));
	fd = open(path, O_RDONLY);
	if (fd < 0)
		return errno == ENOENT ? 0 : -1;
	while (len < sizeof(buf) &&
	       (r = read(fd, buf + len, sizeof(buf) - len)) > 0)
		len += (size_t)r;
	close(fd);
	if (len < MAGIC_LEN || len > FILE_MAX)
		return -1;
	rec = !memcmp(buf, MAGIC, MAGIC_LEN) ? REC_LEN :
	      !memcmp(buf, MAGIC_3, MAGIC_LEN) ? REC_LEN_3 :
	      !memcmp(buf, MAGIC_2, MAGIC_LEN) ? REC_LEN_2 :
	      !memcmp(buf, MAGIC_1, MAGIC_LEN) ? REC_LEN_1 : 0u;
	if (!rec || (len - MAGIC_LEN) % rec ||
	    (len - MAGIC_LEN) / rec > ULE_DEV_MAX)
		return -1;
	for (off = MAGIC_LEN; off < len; off += rec) {
		const uint8_t *p = buf + off;
		struct ule_dev *d = &t->dev[t->n];

		const uint8_t alg = rec > REC_LEN_1 ? p[39] : ULE_ALG_DSAA2;
		const uint8_t kind = rec > REC_LEN_2 ? p[40] : ULE_KIND_NONE;
		const uint8_t lock = rec > REC_LEN_3 ? p[41] : ULE_LOCK_UNKNOWN;

		if (!p[0] || p[0] > ULE_ID_MAX ||
		    (alg != ULE_ALG_DSAA && alg != ULE_ALG_DSAA2) ||
		    kind > ULE_KIND_THERMO || lock > ULE_LOCK_ON) {
			memset(t, 0, sizeof(*t));
			return -1;
		}
		d->id_len = p[0];
		memcpy(d->id, p + 1, ULE_ID_MAX);
		memcpy(d->uak, p + 21, ULE_UAK_LEN);
		d->number = (uint16_t)(p[37] << 8 | p[38]);
		d->alg = alg;
		d->kind = kind;
		d->lock = lock;
		t->n++;
	}
	return (int)t->n;
}

int ule_table_save(const struct ule_table *t, const char *path)
{
	uint8_t buf[FILE_MAX];
	char tmp[256], dir[256], *slash;
	size_t len = MAGIC_LEN, rec = REC_LEN_3;
	unsigned i;
	int fd, ok;

	if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= sizeof(tmp))
		return -1;
	memset(buf, 0, sizeof(buf));
	for (i = 0; i < t->n && i < ULE_DEV_MAX; i++)
		if (t->dev[i].kind == ULE_KIND_THERMO)
			rec = REC_LEN;
	memcpy(buf, rec == REC_LEN ? MAGIC : MAGIC_3, MAGIC_LEN);
	for (i = 0; i < t->n && i < ULE_DEV_MAX; i++, len += rec) {
		const struct ule_dev *d = &t->dev[i];
		uint8_t *p = buf + len;

		p[0] = d->id_len;
		memcpy(p + 1, d->id, ULE_ID_MAX);
		memcpy(p + 21, d->uak, ULE_UAK_LEN);
		p[37] = (uint8_t)(d->number >> 8);
		p[38] = (uint8_t)d->number;
		p[39] = d->alg;
		p[40] = d->kind;
		if (rec == REC_LEN)
			p[41] = d->lock;
	}
	snprintf(dir, sizeof(dir), "%s", path);
	slash = strrchr(dir, '/');
	if (slash && slash != dir) {
		*slash = '\0';
		(void)mkdir(dir, 0700);		/* there already: fine */
	}
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (fd < 0)
		return -1;
	ok = fchmod(fd, 0600) == 0 && write(fd, buf, len) == (ssize_t)len &&
	     fsync(fd) == 0;
	if (close(fd) != 0)
		ok = 0;
	if (!ok || rename(tmp, path) != 0) {
		unlink(tmp);
		return -1;
	}
	if (slash && slash != dir) {
		fd = open(dir, O_RDONLY);
		if (fd >= 0) {
			(void)fsync(fd);
			close(fd);
		}
	}
	return 0;
}

void ule_dev_pmid(const struct ule_dev *d, uint8_t pmid[3])
{
	pmid[0] = 0;
	pmid[1] = (uint8_t)(d->number >> 8);
	pmid[2] = (uint8_t)d->number;
}
