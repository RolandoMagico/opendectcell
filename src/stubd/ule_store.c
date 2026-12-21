/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The ULE device table and its file: see ule_store.h. */
#include "ule_store.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The file: "DUL1", then per device 43 bytes: id_len, id[20], uak[16],
 * pmid[3], number (big-endian), 0.
 */
#define MAGIC		"DUL1"
#define MAGIC_LEN	4u
#define REC_LEN		43u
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
	int i;

	if (!d->id_len || d->id_len > ULE_ID_MAX)
		return -1;
	i = ule_table_find(t, d->id, d->id_len);
	if (i < 0) {
		if (t->n >= ULE_DEV_MAX)
			return -1;
		i = (int)t->n++;
	} else if (!number) {
		number = t->dev[i].number;
	}
	t->dev[i] = *d;
	t->dev[i].number = number;
	return i;
}

int ule_table_load(struct ule_table *t, const char *path)
{
	uint8_t buf[FILE_MAX + 1u];
	size_t len = 0, off;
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
	if (len < MAGIC_LEN || len > FILE_MAX || memcmp(buf, MAGIC, MAGIC_LEN) ||
	    (len - MAGIC_LEN) % REC_LEN)
		return -1;
	for (off = MAGIC_LEN; off < len; off += REC_LEN) {
		const uint8_t *p = buf + off;
		struct ule_dev *d = &t->dev[t->n];

		if (!p[0] || p[0] > ULE_ID_MAX) {
			memset(t, 0, sizeof(*t));
			return -1;
		}
		d->id_len = p[0];
		memcpy(d->id, p + 1, ULE_ID_MAX);
		memcpy(d->uak, p + 21, ULE_UAK_LEN);
		memcpy(d->pmid, p + 37, 3);
		d->number = (uint16_t)(p[40] << 8 | p[41]);
		t->n++;
	}
	return (int)t->n;
}

int ule_table_save(const struct ule_table *t, const char *path)
{
	uint8_t buf[FILE_MAX];
	char tmp[256], dir[256], *slash;
	size_t len = MAGIC_LEN;
	unsigned i;
	int fd, ok;

	if ((size_t)snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= sizeof(tmp))
		return -1;
	memset(buf, 0, sizeof(buf));
	memcpy(buf, MAGIC, MAGIC_LEN);
	for (i = 0; i < t->n && i < ULE_DEV_MAX; i++, len += REC_LEN) {
		const struct ule_dev *d = &t->dev[i];
		uint8_t *p = buf + len;

		p[0] = d->id_len;
		memcpy(p + 1, d->id, ULE_ID_MAX);
		memcpy(p + 21, d->uak, ULE_UAK_LEN);
		memcpy(p + 37, d->pmid, 3);
		p[40] = (uint8_t)(d->number >> 8);
		p[41] = (uint8_t)d->number;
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

int ule_pmid_is_default(const uint8_t pmid[3], const uint8_t *id, size_t len)
{
	/* contents: the type, the length in bits, then the IPUI */
	if (len < 4u || pmid[1] != id[len - 2u] || pmid[2] != id[len - 1u])
		return 0;
	return (pmid[0] & 0x0Fu) == 0x0Eu ? 1 : 2;
}
