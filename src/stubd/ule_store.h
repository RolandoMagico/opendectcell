/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * The ULE devices this base holds, and their file (docs/ule-layer.md, U4).
 * They are no handsets: no chip slot, no file of the handsets' kind. No
 * mails, no daemon state; tested by tests/test_ule.c.
 */
#ifndef OPENDECTCELL_ULE_STORE_H
#define OPENDECTCELL_ULE_STORE_H

#include <stddef.h>
#include <stdint.h>

#define ULE_DEV_MAX	32u
#define ULE_ID_MAX	20u	/* DECT_MM_PORTID_MAX */
#define ULE_UAK_LEN	16u
#define ULE_STORE_PATH	"/etc/opendectcell/ule/devices"

struct ule_dev {
	uint8_t  id[ULE_ID_MAX];	/* <<PORTABLE-IDENTITY>> contents */
	uint8_t  id_len;
	uint8_t  uak[ULE_UAK_LEN];
	uint8_t  pmid[3];		/* in mail order */
	uint16_t number;		/* its device number (TPUI), 0: none */
};

struct ule_table {
	struct ule_dev dev[ULE_DEV_MAX];
	unsigned n;
};

/* The device with this identity: its index, or -1. */
int ule_table_find(const struct ule_table *t, const uint8_t *id, size_t len);

/*
 * The lowest number of first .. first + count - 1 that no device has, or 0
 * if there is none (or first is 0: the chip named no range).
 */
uint16_t ule_table_number(const struct ule_table *t, uint16_t first,
			  uint16_t count);

/*
 * Add d, or replace the device with its identity, which keeps its number
 * unless d has one. The index, or -1 if d is invalid or the table is full.
 */
int ule_table_put(struct ule_table *t, const struct ule_dev *d);

/*
 * Read the file: the number of devices, 0 if there is no file, -1 if it
 * cannot be read or is no such file; t is empty then.
 */
int ule_table_load(struct ule_table *t, const char *path);

/*
 * Write it, mode 0600, to a temporary file that then replaces path; makes
 * path's directory if it is missing. 0, or -1 with the old file untouched.
 */
int ule_table_save(const struct ule_table *t, const char *path);

/*
 * Is pmid the default individual TPUI of this identity: E and the low 16
 * bits of its IPUI (EN 300 175-6)? 1: all 20 bits; 2: the low 16 only;
 * 0: no. For the log: where the PMID comes from is not known for sure.
 */
int ule_pmid_is_default(const uint8_t pmid[3], const uint8_t *id, size_t len);

#endif
