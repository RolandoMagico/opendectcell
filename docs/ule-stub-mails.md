# ULE at the STUB's mail interface

What the STUB offers a host for ULE (DECT Ultra Low Energy, ETSI TS 102 939)
devices, and what the host must do itself. Source: the clean room's analysis
of the vendor's host side for the FRITZ!Box 7590 AX, firmware 08.25
[CR 7590AX/A-0013]. Everything here is *analysed* unless marked *observed*; the registration, the
location registration and incoming data have been seen with one device (§15,
§16). Whether other boxes'
08.25 builds have the same primitives is not known.

Notation as in [stub-api.md](stub-api.md): `P<n>` is parameter byte n, the
chip side is task `0x02`, and 16-bit parameter fields are little-endian
unless marked otherwise.

## 1. The split

**The STUB does the radio and the MAC. The host does everything above it:**
- the network layer (access rights, authentication, key allocation);
- the DLC, including ULE's LU10 service;
- ULE's AES-CCM encryption with its DLC counters.

Above that, the vendor's host runs a device manager. It tells HAN-FUN devices
(ULE Alliance) apart from devices with a vendor format, which use a TPUI range
of their own. The FRITZ!Smart devices use the vendor format (manufacturer
code `0x0B74`, section 7).

So ULE needs only a few new STUB primitives; the rest is host software after
public standards (TS 102 939-1/-2, HAN-FUN).

## 2. Capabilities in `0xF602`

The 23-byte `0xF602` (contact answer and status) carries the STUB's ULE
figures:

| Bytes | Meaning |
|---|---|
| P2 | DECT state |
| P12 bit 5 | security state |
| P13-P14 | size of the STUB's ULE data queue (entries) |
| P15-P16, P17-P18 | first TPUI and count: devices with the vendor format |
| P19-P20, P21-P22 | first TPUI and count: ETSI ULE devices |

The host hands out device numbers from these ranges in turn. No other
ULE-specific configuration mail at start-up was found.

## 3. Primitives

| Prim | Dir | Length | Fields | Purpose |
|---|---|---|---|---|
| `0x015F` | H→C | 4 | P0-P2 PMID (20 bits), P3 `1` add / `0` remove | Enter a device's PMID in the STUB; at registration and for each stored device after start (as `0x020A` is for handsets) |
| `0x015C` | H→C | 53 | P0 `0`; P1-P2 job id; P3-P6 not set (meaning open); **P7-P46 payload, 40 bytes**; P47-P49 PMID; P50-P51 device number; P52 flags (bit 2: also page, cleared before sending) | Short data to a device, queued in the STUB until the device reports in |
| `0x015D` | C→H | | P1 status (`0` delivered, else not: §19); P2-P3 job id; P4-P6 PMID | Confirms a `0x015C`, frees a queue entry |
| `0x0152` | C→H | | P1 flags; **P2-P41 payload, 40 bytes**; P42-P43 16-bit field (an id); P44-P46 PMID | Short data from a device; the host finds the device by PMID |
| `0x0159` | H→C | 66 | P0 link number; P1 counter per link; P2-P65 LU10 PDU, 64 bytes, rest filled with `0xF0` | LU10 (long messages, device firmware updates) |
| `0x015A` | C→H | | P0 link number; P1 counter/id; from P2 the PDU | LU10 from a device |
| `0x0300` | H→C | 3 or 7 | P0 `0x0A` (ULE paging); P1-P2 device number, **big-endian**; long form P3-P6 a 32-bit value (meaning open) | Wake a sleeping device |
| `0x015E` | H→C | 8 | P0-P2 PMID; P3 flags (§19), here `0x08` drop queued data; P4-P5 `0`; P6-P7 device number. PMID and number `0`: all devices | Before removing a device |

The 40-byte payload is the already encrypted frame, for the vendor-format
devices too (§16). Its first bytes carry counter bits, from which the host
advances the DLC counter. The
host keeps the number of open `0x015C` jobs two below the queue size from
`0xF602`. When the queue is full it rejects the job and sends `0x015E`.

ULE uses no speech channel: everything travels as mails on the control
channel.

## 4. Sequences

- **Registration:** the network-layer procedures as for a handset (access
  rights, authentication, key allocation), through the host's DLC. Then the
  host:
  1. assigns a 16-bit device number from the matching TPUI range;
  2. stores a subscription record;
  3. sends `0x015F` with P3 = `1`.

  What marks a ULE device is the authentication type (section 8).
- **Start-up:** for each stored ULE record, `0x015F` with P3 = `1`. The records
  live in the host; none was found in chip RAM. Their order relative to
  `0x015B` is open.
- **To a sleeping device:**
  1. `0x015C` queues the data;
  2. with flag bit 2, `0x0300` also pages the device;
  3. the STUB delivers the data when the device reports in and confirms with
     `0x015D`.

  The vendor's device manager also keeps a queue per device; time limits
  are open.
- **Removal:** `0x015E`, then `0x015F` with P3 = `0`, then the host deletes the
  record.

## 5. Subscription record (vendor host)

48 bytes for vendor-format devices, 64 for ETSI ULE:

| Offset | Field |
|---|---|
| 2 | device number (16 bits) |
| 4 | IPUI (5 bytes) |
| 9 | PMID (3 bytes) |
| 16 | a further 16-bit field |
| 40, 44 | ETSI ULE only: the two 32-bit DLC counters (transmit, receive), stored when they change |

The record also holds key material (position open) and a device-type byte.
openDECTcell need not copy this layout; it shows what a host must keep.

## 6. What it means for openDECTcell

- **The ULE work is host software.** ULE DLC and LU10 (TS 102 939-1), the
  CCM encryption with its counters, and HAN-FUN above it are standards work.
  `libopendectcell` has none of it today. Under AGENTS.md §1b.3 the library
  changes only by its owner; where ULE goes is the maintainer's decision.
- **The mail layer is small:** the primitives above, in `dect-stubd`, keyed
  on the build that offers them.
- **Vendor-format devices** fall under AGENTS.md §1a: a device profile, not
  the general library.
- **Still open:** see section 10.

## 7. Payload of the vendor-format devices

Facts in sections 7 to 10 are from [CR 7590AX/A-0014], *analysed*. Unlike the
STUB parameters, multi-byte fields inside the payload are **big-endian**.

A decrypted message (§16) holds a sequence of records, the same in both
directions:

| Byte | Content |
|---|---|
| 0 | data length L (at most 34) |
| 1-2 | data type (16 bits) |
| 3 | extra byte (`0` when sending so far; meaning open) |
| 4 … 3+L | data `D0 … D(L-1)` |

The next record follows directly. The sequence ends at type `0`, at a length
over 34, or at the end of the 40 bytes. A host fills at most 38 bytes. ETSI
devices (device numbers in the ETSI range) carry HAN-FUN instead.

The vendor's device manager knows these devices by manufacturer code
`0x0B74`. Data types relevant to the three devices (the full list is in
A-0014):

| Type | Meaning |
|---|---|
| `0x02`, `0x06`, `0x07`, `0x0A`, `0x0D` | device state, firmware version, interface version, product name, device name |
| `0x20` | temperature reading |
| `0x23` | meter readings |
| `0x40` | 230 V switch |
| `0x90`, `0x92` | radiator controller: state, temperatures |
| `0x11` | device data; the Control 350's contact |
| `0x95` | push-button state |
| `0x97`, `0x99`, `0x9A` | push-button display |

Per device. The mapping is *assumed* from the types; it is to be confirmed by
observation (section 9).

**FRITZ!Smart Energy 200**
- Switch it: type `0x40`, L 2, `D0` `0x02`, `D1` `1` on / `0` off (bytes
  `02 00 40 00 02 0s`).
- It reports its state the same way.
- Type `0x23` holds five 32-bit values: power, current, voltage and two more
  (energy, *assumed*). The units are open.

- *Observed* [CR 7590AX/A-0021 §A]:
  - type `0x40`, L 2: `D1` `01` is on, `00` off; `D0` was `00`;
  - type `0x23`, five values, see §21;
  - both come every 2 minutes, and `0x40` at each change;
  - type `0x03`, L 6, `01 00 00 01 01 00`, twice after the start: it asks for
    the time (§19).

**FRITZ!Smart Thermo 301**
- Type `0x20`: `D0-D3` the reading (unit open; the host adds a set offset).
- Temperatures `0x92` and state `0x90`: §22. An earlier layout of `0x92` here was one
  byte off from `D1` on.

**FRITZ!Smart Control 350**: a door and window contact without keys
[CR 7590AX/A-0023]; earlier text here took it for a push-button. *Observed*:
- Type `0x11`, L 7: `D6` `00` closed, `01` open. `D0-D5` were always
  `00 80 00 00 00 00`, meaning open.
- Type `0x02`, L 2, in the same message: `D0` was `5A`, later `64`, *assumed*
  the battery in percent.
- One message per change, not repeated, although we answer nothing.
- After it locates: type `0x04` with `00 1E` (sleep time, unit open), and type
  `0x03`, which asks for the time (§19).
- Then 10 packets of 40 zero bytes, one a second, flags `0x08`. They come
  after every location registration, whether we answer or not
  [CR 7590AX/A-0025]: it stays awake for about 10 s.
- It locates again by itself, with the stored key: after a restart of the base,
  and at a change after some minutes of rest (seen after 5 1/2 min; after pauses
  up to about 40 s mostly not). The report then comes about 1 s later
  [CR 7590AX/A-0025].
- It takes a time sent with `0x015C` (status `0x00`), and then asks no more.
- **It reports by itself about every 32 minutes** without a change (32:05 to 32:32 minutes, two
  devices), with its whole state: `0x11`, `0x02` and the sleep time `0x04` `00 1E`, so 30
  minutes [CR 7590AX/A-0040 §1]. One such report did not come; cause open. After a restart of
  the base one device reported at its usual time without registering its location again.

**Push-buttons**, none at hand: type `0x95` (§19) and the display types `0x97`,
`0x99`, `0x9A` (layout open).

Under AGENTS.md §1a this format belongs in a device profile, not in the
general library.

## 8. ULE device or handset

The host reads the **AUTH-TYPE** element (EN 300 175-5) in the
authentication and stores its first content byte (the algorithm) as the
device-type byte:
- **`2` (DSAA2)** gives the 64-byte record with the CCM counters (ETSI ULE);
  any other value gives the 48-byte one.
- With DSAA2 the host checks the key type in the second byte (upper nibble
  `1` or `4`) and takes RAND, RES and RS (16 bytes) from the message's
  elements.

Which part of the registration selects the vendor or the ETSI number range
is open. So is whether the three devices use DSAA or DSAA2.

## 9. Keys and `0x0208`

- **The authentication key** (16 bytes per device) is not in the subscription
  record. The host keeps it in a store of its own, next to the IPUI (5 bytes)
  and one byte of extra data.
- **After a successful authentication** the host holds the 16-byte derived key
  (DSAA2). It sends the result to the STUB with **`0x0208`**: the same mail as
  for a handset's cipher key ([stub-api.md §2.1](stub-api.md)), with these
  fields:

  | Bytes | Content |
  |---|---|
  | P0 | `1` |
  | P1-P8 | cipher key |
  | P9-P12 | derivation result |
  | P13-P20 | RAND |
  | **P21-P23** | **the device's PMID**; a handset's carry `00 00 00` |
  | P24-P25 | `FF FF` |
  | P26-P27 | from the base configuration |
  | P28-P30 (optional) | `0x40`, then two bytes from AUTH-TYPE, when its first content byte has bit 6 set |

  What each field means to the STUB is *assumed* (the MAC cipher key).

  **This is not the normal case** [CR 7590AX/A-0020 §0]: the host fills the
  mail so only where it listens in on another device's messages. At a
  location registration at its own base it is as in §17.

## 10. Confirming it, and what is open

**Confirming the assumed fields** needs one device registered at the own base
(radio on, the maintainer's agreement). Each `0x0152` is split into records
and logged. Then:
- switching the plug and changing its load maps `0x40` and `0x23`;
- turning the radiator controller maps `0x20` and `0x92`;
- the Control 350's contact maps `0x11` (done, §7).

**Open:**
- the units of the readings;
- the byte layout of `0x92`, `0x90` and the display types;
- the range choice at registration, and DSAA or DSAA2 per device;
- the time limits for sleeping devices;
- the meaning of `0x015C` P3-P6 and of the long paging value.

## 11. Registration at the stock base

Sections 11 to 14 are from [CR 7590AX/A-0016], *analysed* (FRITZ!OS 08.25
host side). Element and message codes follow EN 300 175-5; `‖` is
concatenation. Whether each point matches EN 300 175-7 is still to be
checked here.

**The authentication code (AC)** is 4 bytes, and K = AC ‖ AC ‖ AC ‖ AC
(16 bytes).
- For a device with manufacturer code `0x0B74`: **AC = `00 00 00 00`**,
  fixed, the same for every device. A flag in the device's vendor data
  makes it `FF FF 00 00` (§15).
- For all others (handsets included): AC = `FF FF` ‖ two bytes of the
  base's system PIN.
- The device's button only opens the window; it is not part of the code.
- Thermo 301 and Control 350: the same, if they send `0x0B74` (*assumed*).

**The manufacturer code** comes from ACCESS-RIGHTS-REQUEST: in
ESCAPE-TO-PROPRIETARY (`0x7B`, discriminator `0x81`, then the 2-byte code) or
IWU-TO-IWU (`0x77`, discriminator `0x81`). For `0x0B74` the rest of
ESCAPE-TO-PROPRIETARY is the device's vendor data, where the flag above sits.

## 12. Key allocation with DSAA2

The base takes the algorithm the device proposes in AUTH-TYPE. If the key
type (upper nibble of the second byte) is `1` (UAK), the device registers
without key allocation.

1. **FT → PT: KEY-ALLOCATE** (`0x42`):
   - ALLOCATION-TYPE (`0x0B`): the algorithm (`0x02` DSAA2, `0x01` DSAA),
     then `0x88` (UAK number 8 and AC number 8, *assumed*);
   - RAND (`0x0C`): 8 random bytes, RAND_F;
   - RS (`0x0E`): **16 random bytes** for DSAA2, 8 for DSAA.

   The base waits 10 s for the answer.
2. **PT → FT: AUTHENTICATION-REQUEST** (`0x40`), with three elements, each
   required (if one is missing: AUTHENTICATION-REJECT, cause `0x60`):
   - AUTH-TYPE (`0x0A`): first byte `1` or `2` (else cause `0x12`), second
     byte exactly `0x48` (else cause `0x13`);
   - RAND (`0x0C`): 8 bytes, RAND_P;
   - RES (`0x0D`): 4 bytes.
3. **The check.** E_K is one AES-128 block under key K:
   - KS = E_K(E_K(RS));
   - XRES = the first 4 bytes of E_KS(RAND_F ‖ RAND_P);
   - if RES differs from XRES: AUTHENTICATION-REJECT, cause `0x10`.
4. **FT → PT: AUTHENTICATION-REPLY** (`0x41`). The base draws a fresh RS′
   (16 bytes) and RAND_F′ (8 bytes):
   - **UAK = E_K(E_K(RS′))**, stored whole (16 bytes);
   - RES′ = the first 4 bytes of E_UAK(RAND_P ‖ RAND_F′);
   - the message carries RAND (RAND_F′), RES (RES′) and RS (RS′).
5. The host stores the record, sends **ACCESS-RIGHTS-ACCEPT**, then keeps
   the link for about 10.5 s (§15). No `0x015F` here: that comes after LOCATE-ACCEPT (§15;
   A-0017 §0 corrects A-0016 §6).

Further points:
- **Byte order:** no byte is reversed; RAND, RS and RES enter and leave AES
  as they stand in the elements.
- **AES:** that the routine is standard AES-128 is *assumed* (no test
  vector).
- **What is dropped:** the second 16-byte output of each RES computation (in a
  later authentication it is the data's key, §17).
- **`0x0208`** is not part of this flow; it follows the authentication at the
  location registration (§17).
- **DSAA:** for DSAA the host does not compute. It hands K, RAND and RS to
  the STUB, which returns the result.

## 13. ACCESS-RIGHTS-ACCEPT for a `0x0B74` device

| Element | Content |
|---|---|
| PORTABLE-IDENTITY (`0x05`) | `80 A8` and the device's 5-byte IPUI; no TPUI |
| FIXED-IDENTITY (`0x06`) | `A0 A5` and 5 bytes of the base's identity (PARK) |
| `0x78` | `0B 74 01` (only for `0x0B74`) |
| CODEC-LIST | only if the device sent one |

There are no terminal capabilities and no CAT-iq elements. The device number
is not in the ACCEPT; it stays in the host's record.

## 14. DSAA or DSAA2

The base does not refuse a device for proposing DSAA, and it never changes a
proposal. Whether a device that proposed DSAA2 would accept a DSAA
KEY-ALLOCATE cannot be read from the base side. The Energy 200 proposed DSAA2
twice [CR 7590AX/A-0015], so the base is *assumed* to need DSAA2.

Still open:
- how the host picks the number range;
- an AES test vector;
- whether Thermo 301 and Control 350 send `0x0B74`.

## 15. After the registration: location registration and the PMID

From [CR 7590AX/A-0017], *analysed* except where noted.

**The PMID is the TPUI the base assigns.** It comes neither from a STUB mail
of the link nor from the device's IPUI. The order (*observed* with the Energy
200, except for the hold's length [CR 7590AX/A-0019 §A]):
1. After ACCESS-RIGHTS-ACCEPT the base **keeps the link**, for 10500 timer
   units (*assumed* 1 ms each, so about 10.5 s). If no procedure runs when the
   timer expires, it clears the link; if one does, the link stays
   [CR 7590AX/A-0018 §A, correcting A-0017 §4].
2. The device sends **LOCATE-REQUEST** (`0x54`) on the same link.
3. The base authenticates the device (§17), then answers **LOCATE-ACCEPT** (`0x55`) and stores the TPUI in it as
   the device's PMID.
4. Then it sends `0x015F` with that PMID and `1`. That this holds for every
   ULE record is open.

LOCATE-ACCEPT for a `0x0B74` device:

| Element | Content |
|---|---|
| PORTABLE-IDENTITY (`0x05`) | `A0 94`, then `00` and the device number (2 bytes, big-endian); a handset gets `00 11 <number>` |
| LOCATION-AREA (`0x07`) | `64` |
| ESCAPE-TO-PROPRIETARY (`0x7B`) | `81 0B 74`, then sub-element `03` with 4 bytes: 2 + 2 bytes of the base's configuration (*assumed*: its version). Bit 7 of the second byte is set while the base has no valid version |
| CODEC-LIST | only if the device sent one |

**Byte order of the PMID:** in `0x015F` P0 carries the top four bits (0 for an
assigned TPUI), P1 the middle byte, P2 the low byte, as in LOCATE-ACCEPT.
`0x015C` P47-P49 is the same; `0x0152` P44-P46 is *assumed* the same.

**The device's vendor data** (after `81 0B 74` in ESCAPE-TO-PROPRIETARY of
ACCESS-RIGHTS-REQUEST) is a list of `[id][length][data]`. Sub-element `05`, at
least 4 bytes, is a little-endian 32-bit value; **bit 0 of its first byte
selects AC = `FF FF 00 00`**. Sub-elements `01` (2 bytes), `03` (4) and
`06` (2): meaning open.

**A refused key allocation** (any AUTHENTICATION-REJECT, or 10 s without an
answer) ends in ACCESS-RIGHTS-REJECT with cause `0x10`, and the link is
cleared.

**Another path, not used here:** the STUB can report a PMID itself with
`0x020B` (P1-P3 PMID, P4-P19 a key, P20 one byte). The DSAA2 registration does
not use it.

**Two kinds of release request** go from the host's MM to its link layer
[CR 7590AX/A-0018 §A]: kind 0 ends the procedure, and the link is cleared if
nothing else runs or holds it; kind 1 ends the procedure and holds the link as
in step 1. ACCESS-RIGHTS-ACCEPT uses kind 1, also with DSAA2.

**Observed** with a FRITZ!Smart Energy 200 [CR 7590AX/A-0018 §B]: the DSAA2
computation and the fixed code `00 00 00 00` are right (its RES matched). With
the link cleared at once it did not locate, neither then nor after being
unplugged. With the link held it located a second later, confirmed its TPUI,
cleared the link itself, and sent data; after a restart of the service it
located again by itself [CR 7590AX/A-0019 §A].

Still open: which STUB mail the link release is (`0x0202` *assumed*).

## 16. Short data: packets and encryption

From [CR 7590AX/A-0019 §B], *analysed*, and confirmed for the receive
direction on the Energy 200: 14 messages, every MIC right [CR 7590AX/A-0021
§A]. Devices that registered with DSAA are different, see §18.

**One packet** is the 40-byte payload of `0x0152` or `0x015C`:

| Byte | Content |
|---|---|
| 0, and 1 bit 7 | sequence number, 9 bits (bit 7 of byte 1 is its bit 8) |
| 1, bits 6-1 | data bytes in this packet, 0-36 (the host drops more) |
| 1, bit 0 | `1`: another packet of the same message follows |
| 2 … | data |

This holds if bit 4 of the mail's flags (`0x0152` P1) is clear; otherwise it
is a control packet (meaning open). A message is the data of all its packets
in a row; its last 4 bytes are the MIC. The host decrypts it as a whole.

**AES-128-CCM**: 4-byte MIC, 2-byte length, no associated data. The 13-byte
nonce:

| Byte | Content |
|---|---|
| 0 | `00` |
| 1-6 | the 48-bit counter, big-endian |
| 7 | (R3 << 1) or (R4 >> 7); R0-R4 is the base's identity (*assumed*: the RFPI) |
| 8 | the low 8 bits of (R4 and `F8`) << 1 |
| 9-10 | device number, big-endian (the PMID's low 16 bits) |
| 11 | `07` base to device, `87` device to base |
| 12 | `00` |

**The counters:** one per direction and device; the sequence number is the low
9 bits. Each packet counts one; a message is encrypted with the counter of its
**first** packet. If a sequence number does not fit, the host moves to the
nearest counter that does. After a wrong MIC it drops the message and puts the
counter back. A successful authentication sets both counters to 0.

**Wrong MICs** [CR 7590AX/A-0020 §6]: after a start or a location registration
the host lets 3 wrong messages pass; from the first right one on, every wrong
one triggers a reset. For a vendor-format device that is **`0x015E`** with the
PMID, **P3 = `0x20`** and the device number (P6-P7), and nothing else. What the
STUB then sends is open; *assumed*: it makes the device locate again, which
gives a new key and counters from 0.

## 17. The key: authentication at each location registration

From [CR 7590AX/A-0019 §C], *analysed*, and confirmed on the Energy 200
[CR 7590AX/A-0021 §A]. The data's 16-byte key serves both
directions. It is not the UAK: it comes from the authentication of the device
when it locates, and is new each time.

1. PT → FT: LOCATE-REQUEST of a known device. The host authenticates it if the
   message came on link number 0, *assumed* the normal case for a ULE device;
   on others it accepts at once [CR 7590AX/A-0020 §0].
2. FT → PT: **AUTHENTICATION-REQUEST** with AUTH-TYPE `02 18 18` (DSAA2; UAK
   number 8; store the cipher key as number 8), RAND (8 bytes, RAND_F) and RS
   (16 bytes). AUTH-TYPE is `02 18 58` and a 16-bit index, little-endian, if
   both hold [CR 7590AX/A-0020 §5]:
   - `0xF602` has P12 bit 5 set (it is on the 7590 AX v2);
   - in the device's TERMINAL-CAPABILITY (`0x63`), after the first octet group
     (it ends with bit 7 set), the 7th octet has bit 4 set. Neither the
     Energy 200 nor the Control 350 sets it [CR 7590AX/A-0021 §B].

   The index counts up with each such authentication, from 1 to `0xFEFF`.
3. PT → FT: AUTHENTICATION-REPLY with RAND (RAND_P) and RES.
4. The check and the key:
   - KS = E_UAK(E_UAK(RS));
   - T = E_KS(RAND_F ‖ RAND_P); RES must be its first 4 bytes;
   - **key = E_KS(T with bit 0 of its last byte inverted)**.
5. FT → PT: LOCATE-ACCEPT (§15).

**`0x0208`** goes to the STUB after the check of RES and **before**
LOCATE-ACCEPT [CR 7590AX/A-0020 §1-3]:

| Bytes | Content |
|---|---|
| P0 | link number (with an index: the device's place in the host + 1) |
| P1-P8 | the first 8 bytes of the key |
| P9-P23 | all `0`: no RES, no RAND, no PMID |
| P24-P27 | `FF FF` and the base's PIN (2 bytes), so the base's AC |
| P28-P30 | only with an index: `0x40`, then the index, big-endian |

It is *assumed* to be the key for ciphering the link itself (MAC), not needed
for ULE data: the host encrypts those, with all 16 bytes. Data from the device
arrived without it (*observed*); for sending nothing is observed yet.

**A failed authentication** [CR 7590AX/A-0020 §4]: a wrong or missing RES, a
missing RAND, AUTHENTICATION-REJECT and 10 s of silence all end in
LOCATE-REJECT with cause `0x10`; the link is then held as in §15. In some
cases the host also prepares to deregister the device (the condition looks
accidental). A second LOCATE-REQUEST during the authentication gets
LOCATE-REJECT with cause `0x30`.

## 18. Devices that register with DSAA

From [CR 7590AX/A-0021]. The FRITZ!Smart Control 350 proposes DSAA
(*observed*); what the stock base does with it is *analysed*.

**What the Control 350 sends** in ACCESS-RIGHTS-REQUEST: AUTH-TYPE `01 48 00`,
MODEL-IDENTIFIER `0B 74 06` (the Energy 200: `0B 74 07`), and in
ESCAPE-TO-PROPRIETARY, after `81 0B 74`, sub-element `05` with `10 00 40 00`
and sub-element `03` with `0D 06 3A 03`. Its RAND_P was 8 zero bytes.

**How the stock base knows a ULE device:** manufacturer code `0x0B74` in
ESCAPE-TO-PROPRIETARY and sub-element `05` with at least 4 bytes. The algorithm
does not matter. The AC is the one of §11; for the 350 `00 00 00 00`, which its
RES confirms.

**The registration** is a handset's, with that AC for the PIN: KEY-ALLOCATE
`01 88` with 8 bytes each of RAND and RS, AUTHENTICATION-REPLY with RES alone.
The UAK is stored. ACCESS-RIGHTS-ACCEPT, the hold of the link and the device
number are as with DSAA2.

**The location registration:** AUTHENTICATION-REQUEST with `01 18 18` and 8
bytes each of RAND and RS; then LOCATE-ACCEPT and `0x015F` as in §15.

**The data:** the record of such a device has no room for a CCM key or
counters. The host reads the 40 bytes of `0x0152` directly as the records of
§7, without the packet header of §16 and unencrypted.

*Observed* on the Control 350 [CR 7590AX/A-0023]: it registers and locates this
way, its data is as described, and it comes without `0x0208`. That every DSAA
device does the same is *assumed*.

## 19. What the stock base sends to the devices

From [CR 7590AX/A-0022], *analysed* except where noted. Records as in §7, the
extra byte always `0`, multi-byte values big-endian.

**D0 is the direction** for many types (*assumed* as a rule; not for `0x07`):
`00` a report of the device, `01` a query, `02` set to the value that follows.

**Time, type `0x03`:** the device's `01 …` is a query and carries its own
clock. The base answers with 6 bytes: `02`, minute, hour, day, month (1-12),
year - 2000, in **local time**, plain binary (not BCD). The base fills it in
when it hands the job to the STUB, from its clock plus 30 s, which rounds to
the minute [CR 7590AX/A-0024 §1]. It answers only if its own clock is set, D0 is
not `0`, and the device's clock is more than 120 s off.

**After a location registration** the base queues these; the same runs after a
`0x0152` from a device that counted as away, at most once every 1-2 s.

| Device | Type | Data |
|---|---|---|
| all | `0x07` interface version | L 15: `01 01 0C 00 FF FF FF`, D7 the base's language (values open), rest 0 |
| all | `0x03` time | as above, only if the clock is set |
| plug | `0x81` schedules | `01 00 00 00`, only if the clock is set |
| plug | `0x40` switch | `01 02` |
| plug | `0x20` temperature | `01`, only with a sensor |
| plug | `0x50` default state | `01 02` |
| plug | `0x52` lock | `01 00 00 00 02` |
| plug | `0x51` LED | `01 00 00 00 00` |
| plug | `0x60` standby-off | L 24: `01 00 00 00 14`, rest 0 |
| plug | `0x61` countdown | L 24: `01 00 00 00 01`, rest 0 |
| plug | `0x62` sound rule | L 28: `01`, rest 0; only with a sensor |
| Control 350 | `0x0D` device name | only if one is stored |
| Control 350 | `0x95` button state | L 9: `01`, rest 0 |
| Control 350 | `0x29` environment | `01` |

**A socket went off by itself** [CR 7590AX/A-0030 §2]: "on" at about 0.28 W, after
some 4.7 W earlier that day, then a report "off" with no switch job from us in the
log. Asked for what it has stored (`ule-query what=…`, [ule-layer.md](ule-layer.md)),
it answered [CR 7590AX/A-0030 §3], D0 `00`:

| Type | Answer | Reading, *assumed* |
|---|---|---|
| `0x50` | `00 02` | open |
| `0x52` | `00 00 00 00 00` | no lock |
| `0x60` | `00 00 00 00 14 00 05 00 00 00 C8 00 00 07 08 00 00 00 0F`, rest 0 | off after 30 min below 2 W: D7-D10 power in 0.01 W, D11-D14 time in s |
| `0x61` | `00 00 00 00 01 00 03 00 00 00 00 00 00 00 00 00 00 00 0F`, rest 0 | no countdown, times 0 |
| `0x81` | `00 00 00 00` | no schedules |

**So the socket's own standby rule explains it**: the load had been below 0.3 W for at
least 25 min. The rule survived the enrolment at our base; where it came from is not
known.

`0x60` in the answer [CR 7590AX/A-0031]: D0 `00`; D1-D4 the kind of rule, always `0x14`;
D7-D10 the power in 0.01 W and D11-D14 the time in seconds (units *analysed*, their
places *assumed* from the one answer observed). **No rule is active when power or time is
0 or `0xFFFF`** (*analysed*). D5-D6 `0005`, D15-D18 `0000000F`, D19-D23 0 are fixed
[CR 7590AX/A-0046 §2].

**To delete the rule** [CR 7590AX/A-0046 §2] the same record is set with power 0 and time 0; the stock
base has no command of its own for it:
`02 00 00 00 14 00 05 00 00 00 00 00 00 00 00 00 00 00 0F 00 00 00 00 00`. D0 `02` is
*assumed* from the other records, and so is the answer: the same with D0 `00`.
*Observed*: a socket that went off about 4 s after each "on" held 5.00 W with time 0; two others,
which do not, held 0 and 0. That it takes this as "below 5 W off at once" is *assumed*.

**`0x51`, the LEDs at the socket's keys** [CR 7590AX/A-0047], L 5: D0 `01` asks, `02` sets, `00` is the socket's
report (`02` and `00` *assumed*, as with `0x40` and `0x60`); D1-D2 the number of the LED, the stock base always
says 0; D3-D4 **2 is on, 3 is off** (*analysed*), other values open. On: `02 00 00 00 02`, off: `02 00 00 00 03`.
The socket stores it, not the base; whether it survives a power cut is not known. Not yet seen at a device.

So it sets nothing about the switching, it only asks. (With metering it also
looks at the statistics and the firmware version; not analysed. The Control
350's rows were found on the assumption that it is a push-button. It is a
contact, so whether it gets `0x95` is open [CR 7590AX/A-0023].)

**Switching:** type `0x40`, L 2: `02 01` on, `02 00` off.

**No answer** goes out to `0x40`, `0x23` or `0x95`; of the types seen so far
only `0x03` gets one. Nothing found explains why the Energy 200 switched
itself off [CR 7590AX/A-0021 §A]; a fault of the device is *assumed*.

**Button report `0x95`**, as far as the base reads it: D1-D2 the key or event
(`0` none); D3 bit 7 and D4 *assumed* battery low and charge; D5 a time in
seconds, or, from L 7 on, D6 x 10 ms if D6 is not 0; D7 and D8 (from L 9)
open.

**`0x015C`** (completes §3):
- P3-P6: the host does not write them; `0` (*assumed* fine);
- P1-P2: a running number per device, only to match the confirmation;
- P52 bit 0: more jobs for this device are waiting. Bit 2 is cleared before
  sending, paging goes separately. For a single job `0`;
- before it: `0x015F`, as after the location registration. For a DSAA2 device
  the payload is encrypted (§16). Several records fit into one payload, at
  most 38 bytes.

**The confirmation `0x015D`** [CR 7590AX/A-0024 §2, correcting A-0013 §4]:
every status frees a place in the queue. Only `0x00` means delivered.

| P1 | Meaning | The stock base then |
|---|---|---|
| `0x00` | delivered | sends the next job |
| bit 2 | not delivered | `0x015E` with P3 `0x09`, the same job again |
| bit 3 | jobs discarded | takes the device's open jobs as gone, `0x015E` with P3 `0x08`, starts over |
| bit 4 | another error | `0x015E` with P3 `0x01` or `0x09`, the same job again |

*Observed* once: status `0x04`, at once, for the third switch job within a
second, sent and paged while the plug was awake. The job was not carried out
[CR 7590AX/A-0029].

It looks at bits 2 and 4 only if the job id is that of the device's oldest open
job. What causes them is open.

**P3 of `0x015E`** [CR 7590AX/A-0024 §4]: bit 0 more jobs follow, the device
shall go on reporting (*assumed*); bit 2 with paging (*assumed*); bit 3 discard
the device's open jobs; bit 5 reset. After the last confirmed job, or after more
than 25 empty packets in a row, the base usually sends it with bit 0 clear.

**Jobs we drop** (`0x015E`, P3 `0x08`) are answered at once with a `0x015D`,
status `0x10` (bit 4), and stay dropped: *observed* twice over the next two
regular reports, and once with the plug unplugged [CR 7590AX/A-0028].

**Without a `0x015D`** [CR 7590AX/A-0024 §3] there is no plain time limit. The
base counts the packets that come from the device meanwhile. From the 21st (with
paging the 101st), or from the 11th if the job is older than 30 s (the unit is
*assumed*), it sends `0x015E` with P3 `0x09` and the same job with a new id. No way
was found to take back a single job, only all jobs of one device. A job
with the time is replaced after about 60 s by one with the new time
(*assumed*).

## 20. Sending to a plug: waking, retries, models

From [CR 7590AX/A-0026], *analysed* except where noted.

**Waking.** The stock base wakes an Energy 200 for each job: `0x015C`, then at
once `0x0300` (§3). Not if the device was in contact less than 3 s ago
(the unit is *assumed*, here and below); it then sends without waking and sets a
timer of 7 s. Without a confirmation it wakes again after 3, 7, 10, 13 and then
every 15 s, with `0x015E` (P3 bit 2) and `0x0300`; the job stays in the STUB.
Without waking a job may lie there for up to 2 minutes: the base reckons with a
reporting interval of 120 s for these plugs, which fits what was *observed*
(§7).

**Sending again.** The host's queue holds the plain text. A job sent again is
encrypted again, with a new id and the send counter of that moment; the same
cipher text never goes out twice.

**A new key while a job is open:** once the device has located, the base sends
`0x015E` with P3 `0x09` and the job again. *Assumed*: after the `0x015F`; no need
for that order was found.

**Before switching** the base demands nothing. In practice the device has got
`0x07` and mostly `0x03` by then (§19). Whether the device itself needs them is
open.

**The device's report `0x40`:** the base looks at D1 only, not at D0. What D0 is
in an answer to a query is open.

**Models.** The base goes by a 16-bit device type:

| Type | Device | Woken |
|---|---|---|
| `0x0701`, `0x0702`, `0x0704` | FRITZ!Smart Energy 230, 200, 210 | always |
| `0x060E` | FRITZ!Smart Energy 250 | only if it reported a wake interval |
| `0x0703` | FRITZ!DECT Repeater 100 | always |
| `0x0606`, `0x0607` | FRITZ!Smart Thermo 301 | only if it reported a wake interval |
| `0x060D` | Control 350 | only if it reported a wake interval |

*Assumed*, from two devices: the high byte is the third byte of
MODEL-IDENTIFIER, and the whole type stands little-endian at the start of
sub-element `03` in ESCAPE-TO-PROPRIETARY. What can be switched follows from the
functions a device reports, not from its type.

## 21. An Energy 200 switched, and its readings

*Observed* on a second Energy 200 with a lamp of about 5 W
[CR 7590AX/A-0027].

**It decrypts what we send**, answers a query and switches.
- With waking (`0x0300` right after `0x015C`) the job is done within 1 s;
  without it, it waits for the 2-minute report (109 and 113 s).
- After waking it first sends type `0x0001`, L 0 ("stay awake").
- It answers a query and a command with `0x40`, D0 `00`, D1 the state. After
  "off" type `0x23` follows at once, after "on" about 5 s later with `0x20`.
- If a job crosses the regular report, that report still holds the **old** state,
  the next one the new.
- Once, after a query, `0x50` with `00 02` came twice (default state).

**Type `0x23`**, five 32-bit values, big-endian:

| Value | Meaning | Unit |
|---|---|---|
| 1 | power | 0.01 W |
| 2 | current | 0.1 mA |
| 3 | voltage | 1 mV |
| 4 | total energy (*assumed*) | 1 Wh (*assumed*) |
| 5 | power factor | 0.001 |

Value 5 agrees with P / (U x I) of the same message. Switched off it keeps its
last value until the next regular report.

**Type `0x20`**, D0-D3: temperature, 0.1 degrees Celsius (*assumed*).

**The temperature stops after a power cut** [CR 7590AX/A-0029]: until then every
regular report held `0x23`, `0x40` and `0x20`; after it, over hours, restarts of the
base and switching, only the first two. Asked with `0x20` `01`, as the stock base does
after each location registration (§19), it answers at once, but does not go back to
reporting it by itself [CR 7590AX/A-0029 §4].

**After it is plugged in** [CR 7590AX/A-0028] the first `0x23` has 0 for power,
current, voltage and factor, but the right total; the true values follow about
6 s later. It came back "on" after a power cut, as it was before; how it
starts after "off" is not tested. About 5 s after switching on, one power value
can be too high (6 W instead of 4.7 W).

**Unencrypted at first:** right after its enrolment the device sent three packets
of plain records without the 2 header bytes; from the fourth on all is
encrypted. Everything in them came again encrypted.

**Empty packets** (40 zero bytes, flags `0x08`) come from encrypted devices too.

## 22. The Thermo 301

[CR 7590AX/A-0034]. *Analysed* (FRITZ!OS 08.25) unless marked otherwise.

**Observed** (firmware 5.35, 2026-12-22): it registers with DSAA and sends its data
unencrypted, like the Control 350. After each location registration came one empty packet
and **only** `[0004: 00 0f]`, the sleep time; the unit is minutes (the maintainer's word). Then
nothing, also when its wheel was turned, and it did not ask for the time. *Assumed*: it
reports only after the base has sent it the records below.

**What the stock base sends after the location registration**, in this order:

| Type | L | Data | |
|---|---|---|---|
| `0x07` | 15 | `01 01 0C 00 FF FF FF`, D7 the language, rest 0 | as to all (§19) |
| `0x03` | 6 | the time, set | only if the clock is set |
| `0x20` | 1 | `01` | query, if it reported a temperature sensor |
| `0x0D` | ? | its name | only if one is stored |
| `0x90` | 10 | `02`, D1 flags, rest 0 | sets the key lock |
| `0x9B` | 1 | `01` or `00` | adaptive heating |
| `0x9D` | 4 | `02`, lock, lower, upper limit | only devices that can |
| `0x92` | 12 | `02 00`, target, … | target `FF`: leave it as it is |
| `0x91`, `0x93` | | week plan, holidays | the query of `0x91` and its answer: below; the rest is not described |

There is also a plain query of `0x92`: L 12, `01`, rest 0. Which of these the device needs
at least is open.

**`0x92`, temperatures**, unit 0.5 °C:

| Byte | Base to device (D0 `02`) | Device to base |
|---|---|---|
| D1 | `00` | the measured temperature, `FD`-`FF` none |
| D2 | target: `FD` off, `FE` always on, `FF` leave | the target |
| D3, D4 | economy and comfort temperature, `FF` leave | the same |
| D5 | offset, sign inverted, `80` leave | the same |
| D6, D7 | open-window detection: sensitivity, minutes (*assumed*), `80` leave | the same |
| D8-D11 | a time, 32 bits, local, s since 1970, `0` none | the last change, `0` in the answer to a query |

- The temperature shown is D1 plus the base's offset, so D1 - D5.
- The device's record can be shorter: D6, D7 only from 8 bytes on, D8-D11 from 12.
- Seen from three devices: D3 `20` (16 °C), D4 `2a` (21 °C), D6 `08`, D7 `0a` [CR 7590AX/A-0040 §3].
- To change the target alone: `02 00 <target> FF FF 80 80 80`, then in D8-D11 **the time of the
  change**, always, as the stock base does [CR 7590AX/A-0034 §8]. `0` stands there only with
  D2 `FF`. *Observed*: with `0` the device confirmed 19.0 °C and stayed at 18.0 °C.
  *Assumed*: it discards a target that is older than its own last change, so a later turn of
  its wheel wins.

- **"Off" is no record of its own** but D2 `FD` in this one, with D8-D11 as for a target; `FE` is always on,
  not "heat again as before" [CR 7590AX/A-0045 §1]. *Assumed*: the device then reports D2 `FD`.
- *Observed*: while it takes a window for open, the device reports D2 `FF`, no target at the moment, with
  bit 4 set in D1 of `0x90`; afterwards the old target again. That is not "off". It locates out of
  turn when it notices, about 2 minutes after the opening, and at the end [CR 7590AX/A-0044].

**`0x90`, state, device to base:** D1 bit 0 it wants an answer (`0x90`, L 10, `02`, D1 with bit 1
only), bit 1 the key lock, bit 7 battery low; D4 the battery in percent, or, if it reported
an interface version below `0x0105`, its voltage in 50 mV. D2 is a counter for statistics, not the
valve [CR 7590AX/A-0034 §4] [CR 7590AX/A-0039 §3]; D5 is open. The rest [CR 7590AX/A-0039]:

| Byte | Meaning | |
|---|---|---|
| D3 | state of the valve drive: `0` no fault, `1` cannot adapt, `2` the valve's travel is too short, `3` the valve does not move, `4` prepares for mounting, `5` ready to be mounted, `6` adapts to the valve | *analysed*; which of `4` and `5` is which is *assumed* |
| D6-D7 | motor steps, a counter | *analysed* |
| D8 | valve movements, a counter | *analysed* |
| D9 | **valve position**: `00` closed, above it open | *analysed*, *observed*; that it is percent is *assumed* |

- D6 to D9 only count in a record of 10 bytes from a radiator controller.
- D9 seen: `00` to `51`, and `fd`: the device has not adapted to the valve, or has not moved it since.
  So above 100 it is no position. One device kept `fd` with D3 `0` while its target was 3 °C above the
  room for 18 minutes and the radiator stayed cold; after it was made to adapt (its menu for
  mounting, then a long press of OK) it was normal [CR 7590AX/A-0041 §6]. So `fd` long after the
  mounting is a sign that the adaptation is missing, without a fault being reported. The value of a
  fully open valve has not been seen.
- D8 is no reliable counter while D9 is `fd`: one device sent 21, then 17 again within a second
  [CR 7590AX/A-0039 §7].
- D3 was `5` before a device was mounted, then `0`.
- It comes once per round, at the first location, and once more about a minute after the
  valve has moved for a new target (*observed* once).

**`0x91`, week plan** [CR 7590AX/A-0042], *analysed* unless marked otherwise.
- The query, base to device: L 1, `01`. *Observed*: three devices confirmed it and answered at once, not
  with `0x91` but with a checksum in `0x08`, **data check**, L 5: `00 91 00 00 00`.

| Byte of `0x08` | Meaning |
|---|---|
| D0-D1 | the type it is about: `0x0091` week plan, `0x0093` holidays |
| D2 | not looked at by the stock base |
| D3-D4 | the checksum, 16 bits, big-endian: the negative sum of all data bytes of both parts below, a D0 of `02` included |

- A plan of the layout below never has the checksum 0; one without switching times has `C836`. So `0` means
  *(assumed)* that the device holds no plan. The query tells **whether** there is a plan, not what is in it.
- The stock base sends its own plan again if the checksum is not that of its own.
- A device can also send the plan itself; when it does is open, none has so far. It comes in two
  records; the fourth header byte counts how many are still to come:

| Part | Header byte 4 | L | Data |
|---|---|---|---|
| 1 | `01` | 33 | D0, which the stock base does not look at, then days 0 to 3, 8 bytes each |
| 2 | `00` | 24 | days 4 to 6, 8 bytes each, **no** D0 |

- A day is up to four pairs: bytes 0, 2, 4, 6 are switching times of kind 1, bytes 1, 3, 5, 7 of kind 0,
  in quarters of an hour since midnight (`00` to `5F`); `FF` is not used. *Assumed*: kind 1 is the
  comfort, kind 0 the economy temperature, day 0 is Monday.
- *Observed*: the rest of a packet can look like a record of length 0, once with type `0x91`. That is no plan.

**`0x06`, firmware version, device to base** [CR 7590AX/A-0040 §3]: D0 the minor, D1 the major number,
binary, the minor with two digits (*assumed*). `23 05` is 5.35.

**`0x07`, interface version, device to base** [CR 7590AX/A-0034 §6]: D1-D2 the version, D3-D6 function
bits: `0x40` radiator controller, `0x100` temperature sensor. The Thermo 301 said `01 0a` and
`00 00 01 40`.

**How the stock base sends them** [CR 7590AX/A-0035], *analysed*:
- One record per job, and one job at a time in the chip; the next after status `0x00`.
- At each location registration all of them again, unless the last was at most about 1 s ago.
  One that still waits in the host's queue is replaced by a new one of its type.
- No query for `0x90` was found. It takes over the key lock from the device's `0x90`, stores it
  and sends it back at the next location registration. For a new device it is off.
