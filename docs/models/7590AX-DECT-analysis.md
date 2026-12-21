# FRITZ!Box 7590 AX v2: DECT facts

The 7590 AX v2 is an Intel/Lantiq GRX550 box (OpenWrt target `intel-mips/xrx500`,
Linux 6.18) without the FPGA of the v1. Its user wants DECT ULE devices (smart
home), not telephony, so the first aim is stage 1: `dect-fwload` loads the chip
over the firmware UART and the chip reports its build stamp.

Every fact here comes from the clean-room record of this box and is cited as
`[CR 7590AX/A-NNNN]`; the kind of each fact (from the vendor's published GPL
source, analysed, observed, assumed) is the record's. No AVM code, device-tree
source or firmware is reproduced. Firmware is named by SHA-256 only.

## 1. Board identity

| Item | Value | Source |
|---|---|---|
| `board_name` / DT `compatible` | `avm,fritz7590ax-v2` (second entry `intel,xrx500`) | observed, OpenWrt r39646 [CR 7590AX/A-0001] |
| GPIO chips | label `gpiochip0`: pins 0-31 (sysfs base 512); `gpiochip1`: pins 32-63 (base 544); both under the Equilibrium pinctrl `16c80000.pinctrl` | observed [CR 7590AX/A-0001] |
| Pins in use by OpenWrt | `gpiochip0` 1, 2 (buttons), `gpiochip1` 0 (DECT button), `gpiochip1` 11 (LED enable, hog). Free: 0, 7, 28-31, 35 | observed [CR 7590AX/A-0001] |

## 2. Chip control

| Function | Line | Notes | Source |
|---|---|---|---|
| Firmware UART | `/dev/ttyLTQ1` (the SoC's second ASC, `asc1`, 0x16700000) | Enabled as `serial1` from the OpenWrt branch `dect-ule`; the console stays on `/dev/ttyLTQ0`. No pinmux setting of its own. Whether it receives from the chip: not yet observed | GPL source [CR 7590AX/A-0001] |
| Reset | `gpiochip0` line 0 (pin 0), output | **Low = reset** (the vendor's loader drives it low, analysed [CR 7590AX/A-0005]); the upload works with the module's polarity (observed [CR 7590AX/A-0007]) | GPL source / analysed [CR 7590AX/A-0002, A-0005] |
| Boot strap ("rd") | `gpiochip1` line 3 (pin 35), output, GPIO function (mux 0), pull-up | A pin of its own, **not** a UART pin: nothing to hand back after the strap | GPL source [CR 7590AX/A-0002] |
| FPGA load lines | `gpiochip0` 15, 17, 18; `gpiochip1` 4, 10 | Belong to the v1's FPGA; the v2 has none. Not used | GPL source / assumed [CR 7590AX/A-0002] |

The openDECTcell kernel module (`kernel/opendectcell_lantiq.c`) takes reset and
strap from this table; userspace sees neither.

The vendor's loader, for mode `0x111` (analysed [CR 7590AX/A-0005]): no clock
line is switched before the reset (the v2 has none). Strap high; in the slow
start mode strap low; reset low for 10 ms; the UART set to the first-stage
rate; reset released, 15 ms; strap high again, before the first stage is
sent. Mode bit 1 clear: slow mode first (first stage at 9600 Bd), the fast one
(115200 Bd) after more than 5 failures; with mode bits 1 and 2 both set
19200 Bd. Second stage after a 50 ms pause at the rate the first-level name
selects (230400 Bd here), 8N1. Mode bit 3 set: the strap is not touched.
Afterwards the vendor's driver reads nothing more from this UART; the control
channel runs over PCM.

**Stage 1 passed** (observed 2026-12-21, OpenWrt r39648 [CR 7590AX/A-0007]):
`dect-fwload --mode 0x111` loaded both stages on the first attempt (first
stage at 9600 Bd, second at 230400 Bd, about 4.3 s), without `clkout1`. The
chip then sent nothing on the UART in 10 s, but clocked the PCM bus: DCL
toggles, FSC pulses, DI carries data, DO stays low.

## 3. Mode word and firmware

| Item | Value | Source |
|---|---|---|
| Mode word (v2, no FPGA) | `0x111` from FRITZ!OS 8.00 (`0x101` up to 7.81; v1 with FPGA: `0x110`) | GPL source, 7.x observed [CR 7590AX/A-0003] |
| PCM link parameter of the vendor's driver | `0x8003` (v2), `0x8103` (v1) | GPL source [CR 7590AX/A-0003] |
| Firmware family | 441, two stages (first level, second level), Intel HEX | observed [CR 7590AX/A-0003] |

Files in `FRITZ.Box_7590_AX-08.25`, `/lib/firmware/` [CR 7590AX/A-0003]:

| File | SHA-256 | Kept by openDECTcell as |
|---|---|---|
| `dectfw_firstlevel_441.hex` | `ba060e73d2674c95cc29c5a514e1d0260387acf56e9bc5b233a465ce70aff5fd` | `dectfw_firstlevel_441-08.25-7590ax.hex` |
| `dectfw_secondlevel_441.hex` | `c0344f67ec62888188a467c466682a3e4375d72bc2b80a1a242ded9c86e3ba54` | `dectfw_secondlevel_441-08.25-7590ax.hex` |
| `dectfw_secondlevel_441p2test.hex` | `cd9559dda864ce6cab85e6978975627401c430b9d8dbee60926e983055184a6e` | not used (test build) |

Names: the in-image names are the 7520's, but the builds differ, and
`dect-stubd` picks chip RAM addresses by the second-level name, so both files
get names of their own. The first-level name carries neither `_slow` nor
`_fast` (as in the image), so `dect-fwload` uses its default second-stage rate
of 230400 Bd, as on the 7412.

## 4. PCM/TDM (for later)

The chip sits directly on the GRX550's TDM block, without an FPGA
[CR 7590AX/A-0004]:

| Item | Value |
|---|---|
| TDM block | base `0x16500000`; PMU "module 0" bit 25; clock gate `GATE_TDM_CLK` (16 in `include/dt-bindings/clock/intel,grx500-clk.h`) |
| Interrupts | GIC shared 52 (level, high) and 51 (rising edge); index 0 "frame", index 1 "pcm" assumed in DT order 52, 51 |
| Pins (all pull-up) | FSC pin 28, DO pin 29 (output), DI pin 30, DCL pin 31, each mux 3; `clkout1` on pin 7, mux 1 (frequency unknown; not needed for loading or for the chip's bus clock [CR 7590AX/A-0007]) |
| Register model | The vendor's PCM-link driver drives the block as on the VR9 boxes (analysed); register compatibility with the VR9 assumed, not checked |

In mode `0x111` the chip is the clock master (FSC and DCL), the host a slave
(analysed [CR 7590AX/A-0005]). `kmod-lantiq-tdm-pcm` (the 7362 SL's VR9 TDM
transport) binds to this block through a device tree node since its branch
`fritz7590ax-v2` (its `docs/hardware-grx550.md`).

The vendor runs **six 16-bit channels**, channel n on time slots 2n/2n+1,
**channel 0 the control channel**, 1-5 speech; data registers at `0x80`
instead of the VR9's `0x68` (analysed [CR 7590AX/A-0008]). On the box, with
the chip loaded and the radio off (observed [CR 7590AX/A-0009, A-0010]): the
gate is open after boot; the block detects clock code 1 (the 7362 SL's
1.024 MHz) and reads **8000 frames/s, loss-free over 30 s**; at rest channel 0
is `ffff`, channel 4 varies around the A-law zero, channel 5 is a constant
`4108`. Sixteen slots give no frame (assumed: a 128-bit frame). The board
profile therefore names `lantiq_tdm_pcm`, `/dev/tdm-pcm0` and 6 slots.

**Control channel** (observed 2026-12-21 [CR 7590AX/A-0011]; `dect-stubd -d
/dev/tdm-pcm0 -c 6 -v` with only the two park mails, radio off): control slot
found as **tx 0, rx 1**, which the daemon turns into control lane 0 both ways
(receive delayed by 5 lanes) -- the same as on the 7362 SL with the same
transport, where the chip answers one lane after the one it reads. Contact
answered with `0xF601` and `0xF602`, both park mails sent, then the periodic
`0xFFF1` (25 bytes, `0x23` to `0x22`) and `0xF618` pair after 3.6 s, as on the
7520's 08.25 build; 0 sequence, checksum or framing errors, 0 frames lost.
The CGU `0xC8` write was not needed.

The build stamp `0xFFF2` was not logged. Assumed: it came, but before the
contact answer, and the control-slot search, which reads a slot's mails until
it meets the answer, passed over it without printing (on the 7362 SL it showed
only in a run with the slot given, `-T 0 -R 1`, docs/journals/bench-7362sl-g2.md).
`dect-stubd` treats this build as one whose chip RAM addresses it does not
know (its name is not the 7520's 08.25), so it reads no chip memory.

**The service** (observed 2026-12-21 [CR 7590AX/A-0012]; card
[bench-7590ax-service.md](../journals/bench-7590ax-service.md), steps S1-S3
and S6, radio on with the maintainer's agreement):
- `/etc/init.d/opendectcell` loads both modules, uploads the chip and starts
  `dect-stubd -g`. The daemon finds the control slot (tx 0, rx 1), sends all
  five bring-up mails and keeps running.
- At the stop it parks the radio (`parked` = `sent`, the mails on the wire;
  this build has no read-back).
- A second start reuses the booted chip.
- At boot the service starts by itself, with the module loaded about 49 s
  after power-on.
- About 7 minutes of operation: 2.9 million frames, 0 lost, longest gap
  243 µs, 0 sequence, checksum or framing errors. The box rebooted cleanly,
  and DSL was unaffected.
- When the service opened the transport right after the upload, the driver
  read `STAT 0x1f` (no clock yet) at the enable; the bus ran all the same.
  Assumed: the chip starts its PCM clock a moment after the upload.

Not yet run: a handset registering (S4), and a ULE device (S5; `dect-stubd`
has no ULE).

## 5. Factory DECT data

The vendor's loader patches the urlader's configuration entry of type 1
(at most 64 bytes) into the second stage; without one it loads unpatched
(analysed [CR 7590AX/A-0005, A-0006]). On one box it sits in `urlader`
(`/dev/mtd0`, 1 MiB) twice, at `0xb1000` and `0xf1000`, identical: header
`02 01 00 11` (the TLV length 17 big-endian), then tags 1 (RFPI, 5 bytes),
2 (2 bytes), 3 and 4 (1 byte each), then `ff` (observed 2026-12-21
[CR 7590AX/A-0006]). That is the header and layout `dect-fwload` reads on the
other boxes, so the profile names `/dev/mtd0` at `0xb1000`.

## 6. Open questions

- The partition number of `urlader` is observed on one box; finding it by name in `/proc/mtd` would be sturdier (as for the other models).
- Whether the chip ever sends on `/dev/ttyLTQ1` after the upload (nothing in 10 s).
- The build stamp of this 08.25 build (a run with `-T 0 -R 1` right after the upload).
- A GAP handset registering.
- ULE: the STUB's primitives are analysed ([ule-stub-mails.md](../ule-stub-mails.md), [CR 7590AX/A-0013]). Payload
  records of the three devices, the AUTH-TYPE mark and `0x0208` follow [CR 7590AX/A-0014]; several fields are
  assumed until a device registered here confirms them.
- ULE registration: a FRITZ!Smart Energy 200 proposes DSAA2 and is rejected, because the library runs DSAA only
  [CR 7590AX/A-0015]; see [ule-layer.md](../ule-layer.md), "U2 result".
  Network layer, ULE DLC and CCM are host work, which openDECTcell does not have yet.
