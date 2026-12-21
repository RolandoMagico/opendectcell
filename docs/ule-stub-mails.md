# ULE at the STUB's mail interface

What the STUB offers a host for ULE (DECT Ultra Low Energy, ETSI TS 102 939)
devices, and what the host must do itself. Source: the clean room's analysis
of the vendor's host side for the FRITZ!Box 7590 AX, firmware 08.25
[CR 7590AX/A-0013]. Everything here is *analysed*: nothing has been seen on the
wire, and no ULE device has talked to openDECTcell yet. Whether other boxes'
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
of their own. Which of the two the FRITZ!Smart devices use is still open.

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
| `0x015D` | C→H | | P1 status (bit 3: error/discarded, *assumed*); P2-P3 job id; P4-P6 PMID | Confirms a `0x015C`, frees a queue entry |
| `0x0152` | C→H | | P1 flags; **P2-P41 payload, 40 bytes**; P42-P43 16-bit field (an id); P44-P46 PMID | Short data from a device; the host finds the device by PMID |
| `0x0159` | H→C | 66 | P0 link number; P1 counter per link; P2-P65 LU10 PDU, 64 bytes, rest filled with `0xF0` | LU10 (long messages, device firmware updates) |
| `0x015A` | C→H | | P0 link number; P1 counter/id; from P2 the PDU | LU10 from a device |
| `0x0300` | H→C | 3 or 7 | P0 `0x0A` (ULE paging); P1-P2 device number, **big-endian**; long form P3-P6 a 32-bit value (meaning open) | Wake a sleeping device |
| `0x015E` | H→C | 8 | P0-P2 PMID; P3 `0x08` (*assumed*: drop queued data); P4-P5 `0`; P6-P7 device number. PMID and number `0`: all devices | Before removing a device |

For ETSI ULE the 40-byte payload is the already encrypted frame. Its first
bytes carry counter bits, from which the host advances the DLC counter. The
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

  Which element of the registration marks a ULE device is open.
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
- **Still open** (clean room, next answer):
  - the payload format of the three FRITZ!Smart devices;
  - which registration element marks a ULE device;
  - where the key sits in the record;
  - the meaning of `0x015C` P3-P6 and of the long paging value.
