# ULE layer: design

How openDECTcell is to serve ULE devices (DECT ULE, ETSI TS 102 939): the
FRITZ!Smart Energy 200, Thermo 301 and Control 350 first. The facts at the
chip's mail level are in [ule-stub-mails.md](ule-stub-mails.md)
[CR 7590AX/A-0013, A-0014]; this page says where the code goes and in which
steps it comes.

## Decision

**A layer of its own in `dect-stubd`, on top of `libopendectcell`, not inside
it** (maintainer, 2026-12-21). Under AGENTS.md §1b.3 the library changes only
by its owner. It is shared by every box and by the controller, and it holds
the standard. The FRITZ!Smart payload is a vendor format; under AGENTS.md §1a
it belongs in a device profile, not in the general library.

So:

| Piece | Where |
|---|---|
| ULE primitives (encode, decode) and the payload records | `src/stubd/ule_mail.[ch]`: no I/O, no `struct stubd`, tested on its own (`tests/test_ule.c`), like `ssc_align.[ch]` |
| What the daemon does with them (log, later the device table, the store, the queue) | `dect-stubd`, behind the `-a ule` option |
| Switching it on | the board key `ule=1`, which the init script turns into `-a ule` |
| What the FRITZ!Smart records mean | a device profile, later; the mail layer only splits records and names the types |
| Registration, authentication | the library's, as long as it serves the devices; see U3 and U4 |

**Off by default.** Without `-a ule` the daemon behaves as before on every box
(AGENTS.md §1b). Nothing ULE-specific is sent until a step below says so.

## Steps

**U1: listen (no radio change, nothing sent).** With `-a ule` the daemon:
- logs the ULE figures of every `0xF602` (queue size, the two TPUI ranges);
- decodes and logs every `0x0152`, `0x015D` and `0x015A` from the chip;
- splits a `0x0152` payload into records (length, type and its name, data).

The encoders for `0x015F`, `0x015C`, `0x015E` and `0x0300` come with tests
but are not called yet.

**U2: watch a device register (radio on, the maintainer's agreement).** The
base opens registration with `-a ule`, and one device (the Energy 200 first:
mains-powered, never asleep) tries to enrol. Already in the library's log
(`reg: it proposed DSAA` or `DSAA2`) is:
- which algorithm the device asks for: the open DSAA/DSAA2 question of
  A-0014;
- how far the library's GAP registration gets with it.

This decides U3 or U4.

**U3, if the devices accept DSAA:** the library registers them as it
registers a handset. The layer:
- tells a ULE record from a handset's (by the PMID that `0x0152` carries, or
  the registration's terminal capability, whichever the bench shows);
- enters the PMID with `0x015F` after the registration and after each start;
- sends `0x0208` with the PMID, if the chip needs it;
- removes a device with `0x015E` and `0x015F`.

Its store sits next to the handset stores. Short data goes both ways
(`0x015C`, `0x015D`, `0x0152`), with the queue limit from `0xF602`. A sleeping
device gets paged with `0x0300`.

**U4, if they need DSAA2:** DSAA2 (AES-based authentication) and ULE's CCM
encryption with the DLC counters are standards work (EN 300 175-7, TS 102
939-1). The authentication runs inside the library's mobility management,
which the layer cannot replace from outside. U4 is therefore an issue for the
library's owner, with the bench evidence of U2.

**U5: the devices themselves.** A device profile for manufacturer code
`0x0B74` gives the records their meaning: switch state and meter readings,
temperatures and set-points, button presses. It is confirmed field by field
on the bench (A-0014 §6). The data reaches the user through the control
socket and `state.json`, so LuCI or a home-automation bridge can use it.

## U2 result (observed 2026-12-21 [CR 7590AX/A-0015])

The FRITZ!Smart Energy 200, freed from its stock box, tried twice in one
window. Each time:
- the C-plane came up, and the library began a handset enrolment;
- **`reg: it proposed DSAA2 with the authentication code 8`**;
- the base rejected the registration;
- no ULE mail followed (`0x0152`, `0x015D`, `0x015A` none); no store file was
  written.

The chip's `0xF602` read **queue 20, vendor TPUI `0x0010` +390, ETSI TPUI
`0x0196` +40**, secure 1, state `0x02`, then `0x01`. The park at the end was
confirmed.

What follows:
- **U4, not U3.** The device asks for DSAA2. The library answers every
  enrolment with a DSAA key allocation and checks RES1 by DSAA, so the
  device's answer cannot match. TS 102 939-1 makes DSAA2 the ULE algorithm,
  so it is needed in any case.
- **A second, independent cause is possible:** the PIN. The base checks
  against its own random registration PIN; a device without a keypad cannot
  know it. Which authentication code the stock base uses for such devices is
  asked of the clean room (Q-0013). The log does not show which of the two
  failed: it has no reject reason or RES length.
- So the next steps are DSAA2 in the library's key allocation and
  authentication (the owner's, AGENTS.md §1b.3), and the device's code.

**After A-0016** ([ule-stub-mails.md](ule-stub-mails.md) §11-14): both
causes hold.
- The stock base computes DSAA2 itself, with AES-128.
- For a `0x0B74` device it uses the fixed **AC `00 00 00 00`**; our base used
  its random PIN.

U4 therefore needs, in the library's mobility management:
- DSAA2 key allocation and authentication (16-byte RS, AES, the AUTH-TYPE
  `0x48` check, AUTHENTICATION-REPLY with RS′);
- the AC chosen from the manufacturer code in ACCESS-RIGHTS-REQUEST;
- an ACCESS-RIGHTS-ACCEPT without terminal capabilities, with element `0x78`
  `0B 74 01`.

Then the layer does its part: `0x015F` before the ACCEPT, the ULE record with
its 16-byte UAK, and the restore after each start.

## Not planned

- HAN-FUN (ETSI devices): none of the user's devices need it.
- LU10 beyond logging, and device firmware updates.
