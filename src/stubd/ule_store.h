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
#define ULE_ALG_DSAA	1u
#define ULE_ALG_DSAA2	2u
#define ULE_KIND_NONE	0u
#define ULE_KIND_PLUG	1u
#define ULE_KIND_CONTACT 2u
#define ULE_KIND_THERMO	3u
#define ULE_LOCK_UNKNOWN 0u
#define ULE_LOCK_OFF	1u
#define ULE_LOCK_ON	2u
#define ULE_STORE_PATH	"/etc/opendectcell/ule/devices"

struct ule_dev {
	uint8_t  id[ULE_ID_MAX];	/* <<PORTABLE-IDENTITY>> contents */
	uint8_t  id_len;
	uint8_t  uak[ULE_UAK_LEN];
	uint16_t number;		/* its device number, 0: none */
	uint8_t  alg;			/* 2 DSAA2: encrypted data; 1 DSAA: plain */
	uint8_t  kind;			/* ULE_KIND_*, from what it has reported */
	uint8_t  lock;			/* ULE_LOCK_*, a thermostat's keys */
};

struct ule_table {
	struct ule_dev dev[ULE_DEV_MAX];
	unsigned n;
};

/* "plug", "contact", "thermostat", or NULL. */
const char *ule_kind_name(uint8_t kind);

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
 * and its kind unless d has one. The index, or -1 if d is invalid or the table is full.
 */
int ule_table_put(struct ule_table *t, const struct ule_dev *d);

/* Remove device i; those behind it move up. */
void ule_table_del(struct ule_table *t, unsigned i);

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
 * The TPUI the base assigns the device, which is also its PMID: 00 and its
 * number [CR 7590AX/A-0017 §1].
 */
void ule_dev_pmid(const struct ule_dev *d, uint8_t pmid[3]);

#endif
