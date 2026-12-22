/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * DSAA2, the AES-128 based DECT authentication, as far as a key allocation
 * with an authentication code and a device's authentication need it. Used for ULE devices only
 * (docs/ule-layer.md, step U4); handsets run DSAA (dect_dsaa.h).
 *
 * The computation is the one the stock base does [CR 7590AX/A-0016, A-0019]; it has
 * not been compared with the text of EN 300 175-7. AES-128 is FIPS 197. All
 * values are byte arrays in the order of the information elements: nothing
 * is reversed. No I/O.
 */
#ifndef OPENDECTCELL_DECT_DSAA2_H
#define OPENDECTCELL_DECT_DSAA2_H

#include <stdint.h>

#define DECT_DSAA2_KEY_LEN	16u	/* K, KS, UAK */
#define DECT_DSAA2_RS_LEN	16u
#define DECT_DSAA2_RAND_LEN	8u
#define DECT_DSAA2_RES_LEN	4u

/* One AES-128 block, encryption only. */
void dect_aes128(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

/* E_K(E_K(RS)): KS from the RS of KEY-ALLOCATE, the UAK from a fresh RS. */
void dect_dsaa2_ks(const uint8_t k[DECT_DSAA2_KEY_LEN],
		   const uint8_t rs[DECT_DSAA2_RS_LEN],
		   uint8_t ks[DECT_DSAA2_KEY_LEN]);

/* RES: the first 4 bytes of E_KS(rand_a | rand_b). */
void dect_dsaa2_res(const uint8_t ks[DECT_DSAA2_KEY_LEN],
		    const uint8_t rand_a[DECT_DSAA2_RAND_LEN],
		    const uint8_t rand_b[DECT_DSAA2_RAND_LEN],
		    uint8_t res[DECT_DSAA2_RES_LEN]);

/*
 * An authentication with the UAK: RES, and the 16-byte derived cipher key.
 * T = E_KS(rand_f | rand_p); RES its first 4 bytes; the key E_KS(T with the
 * lowest bit of its last byte inverted) [CR 7590AX/A-0019 §C].
 */
void dect_dsaa2_auth(const uint8_t uak[DECT_DSAA2_KEY_LEN],
		     const uint8_t rs[DECT_DSAA2_RS_LEN],
		     const uint8_t rand_f[DECT_DSAA2_RAND_LEN],
		     const uint8_t rand_p[DECT_DSAA2_RAND_LEN],
		     uint8_t res[DECT_DSAA2_RES_LEN],
		     uint8_t dck[DECT_DSAA2_KEY_LEN]);

#endif
