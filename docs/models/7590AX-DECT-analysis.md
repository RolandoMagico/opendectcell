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
| Reset | `gpiochip0` line 0 (pin 0), output | Declared active high by the vendor, polarity not stated. Low = reset is **assumed** (as on the 7412 and 7362 SL), to be observed | GPL source / assumed [CR 7590AX/A-0002] |
| Boot strap ("rd") | `gpiochip1` line 3 (pin 35), output, GPIO function (mux 0), pull-up | A pin of its own, **not** a UART pin: nothing to hand back after the strap | GPL source [CR 7590AX/A-0002] |
| FPGA load lines | `gpiochip0` 15, 17, 18; `gpiochip1` 4, 10 | Belong to the v1's FPGA; the v2 has none. Not used | GPL source / assumed [CR 7590AX/A-0002] |

The openDECTcell kernel module (`kernel/opendectcell_lantiq.c`) takes reset and
strap from this table; userspace sees neither.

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
| Pins (all pull-up) | FSC pin 28, DO pin 29 (output), DI pin 30, DCL pin 31, each mux 3; `clkout1` on pin 7, mux 1 (frequency unknown) |
| Register model | The vendor's PCM-link driver drives the block as on the VR9 boxes (analysed); register compatibility with the VR9 assumed, not checked |

So `kmod-lantiq-tdm-pcm` (the 7362 SL's VR9 TDM transport) is the likely
starting point. Until then the board profile has `pcm_dev=none`: the service
does not start, and stage 1 is a bench test by hand.

## 5. Open questions

- Reset polarity and the chip's behaviour during the upload (observe once `/dev/dect0` exists).
- Whether driving the strap low is right on this box (the 7412's "rd" line must not be driven); if the ROM does not answer, try `strap=0`.
- Whether `/dev/ttyLTQ1` receives from the chip.
- Location and format of the factory DECT data (RFPI, calibration) in the boot loader area. Until then the profile names none.
- Which STUB mails the 08.25 build offers for ULE (needs captures from the stock box with the user's ULE devices).
