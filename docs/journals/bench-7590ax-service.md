# Bench card: the service on a FRITZ!Box 7590 AX v2 (radio on)

The base as the service runs it: `/etc/init.d/opendectcell`, which loads
`lantiq_tdm_pcm` and `opendectcell`, uploads the chip and starts
`dect-stubd -g`. **The radio transmits** from step S1 to the end of each run:
run only with the maintainer's agreement (given 2026-12-21).

What came before, radio off: the chip loads, the bus runs loss-free, the
control channel answers ([7590AX-DECT-analysis.md](../models/7590AX-DECT-analysis.md),
[CR 7590AX/A-0007, A-0010, A-0011]).

**ULE devices are not covered.** `dect-stubd` speaks GAP to handsets only
(docs/status.md: ULE ➖). A FRITZ!Smart Control, Thermo or Energy device will
not register. S5 only watches what the chip reports when one tries.

## Before

- Image with opendectcell from `9efa4a9` or later (the board profile with
  `pcm_kmod=lantiq_tdm_pcm`, `pcm_dev=/dev/tdm-pcm0`, `pcm_slots=6`) and
  `kmod-lantiq-tdm-pcm` from `be32649` or later. With an older image, copy the
  profile file `boards/avm,fritz7590ax-v2` to
  `/usr/share/opendectcell/boards/` on the box.
- The two firmware files in `/etc/opendectcell/firmware/` (SHA-256 as in
  `KNOWN_FW`).
- Boot with the service still disabled, so the chip is in reset and no module
  is loaded (`lsmod | grep -e opendectcell -e tdm` empty).
- Expected and harmless: the profile names no DECT LED, so the daemon falls back
  to the 7520's LED path, which does not exist here.
- Expected: a chip build `dect-stubd` does not know (not the 7520's 08.25 name).
  It reads no chip memory, so no subscription key is read back, and the park
  counts as done once its mails are on the wire.

## S1: start

```
uci set opendectcell.main.enabled=1
uci set opendectcell.main.registration=0
uci commit opendectcell
/etc/init.d/opendectcell start
sleep 20
logread -e opendectcell | tail -60
cat /var/run/opendectcell/dect-fwload.log
cat /var/run/opendectcell/stub.second
pidof dect-stubd
dmesg | grep -e lantiq-tdm-pcm -e openDECTcell | tail -10
```

Pass:
- `upload OK` and `5 TLV patched` in the load log; `stub.second` names the
  7590 AX second stage.
- `control slot found: tx 0, rx 1`. The bring-up mails (three configuration
  mails, then radio on) are sent, the session is UP, and `dect-stubd` keeps
  running.
- The driver's `running: 6 slots` and no `lost` in dmesg.

## S2: stop, and the park

```
/etc/init.d/opendectcell stop
sleep 3
logread -e opendectcell | tail -20
ls -l /var/run/opendectcell/parked; cat /var/run/opendectcell/parked
pidof dect-stubd || echo stopped
```

Pass: the daemon has stopped, `parked` exists, and the log has no `RADIO MAY
STILL TRANSMIT` and no "held in reset". If the log does say the chip is held in
reset, the radio is off too (the chip sits in reset), but the park was not
confirmed. Note it.

## S3: second start on the booted chip

```
/etc/init.d/opendectcell start; sleep 15
logread -e opendectcell | tail -30
/etc/init.d/opendectcell stop; sleep 3; ls /var/run/opendectcell/parked
```

Pass: no new upload (the chip stays booted), the control slot is found, the
session comes up, and the park is confirmed again.

## S4: a GAP handset (optional, needs a DECT handset)

```
/etc/init.d/opendectcell start; sleep 15
uci get opendectcell.main.pin
/etc/init.d/opendectcell register     # 120 s window
```

On the handset, start the registration search, pick the base and enter the
PIN. Note what the display shows.

```
logread -e opendectcell | tail -80
ls -l /etc/opendectcell-sub.*
/etc/init.d/opendectcell stop; sleep 3; ls /var/run/opendectcell/parked
```

Pass: the handset is registered and shows the base, a store file exists, and
after a stop and start the handset finds the base again without registering
again.

## S5: a ULE device tries (observation only)

With the service running, open the window (`register`) and put one ULE
device (for example a FRITZ!Smart Control 350) into its registration mode.
Then `logread -e opendectcell | tail -80`.

Expected: no registration. Note every line from the window opening until it
closes, and whether a store file `/etc/opendectcell-sub.*` appeared. If one
did, remove it with `/etc/init.d/opendectcell forget <slot>` and the store
file. That is the first look at what the chip passes up for ULE.

## S6: boot with the service enabled, then off

```
reboot
# after the boot:
logread -e opendectcell | tail -40; pidof dect-stubd
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; ls /var/run/opendectcell/parked
```

Pass: the base comes up by itself at boot, and the box neither panics nor
fails to reboot (A-0007: no TDM pins in `/sys/class/gpio`). At the end the
service is off and parked.

## Send back

All outputs above, the handset model and its display for S4, the ULE device
and what it showed for S5, and any oops or crash record.

## Results (*observed on hardware*, 2026-12-21 [CR 7590AX/A-0012])

| Step | Result |
|---|---|
| S1 | **passed**: upload OK (5 TLV patched), control slot tx 0 rx 1, all 5 bring-up mails sent, daemon running, 0 lost |
| S2 | **passed**: radio parked (`parked` = `sent`), no warning; 261,936 frames, 0 lost, 0 mail errors |
| S3 | **passed**: no new upload, session up, parked again |
| S4, S5 | not run |
| S6 | **passed**: clean reboot with the service running, start at boot (module ~49 s after power-on), ~7 min with 2,908,234 frames and 0 lost, parked at the end |

Other lines, all harmless:
- The spare stores were announced (`sub: ... is new`, no file written).
- baresip would run as root: the image has no user `opendectcell`. It did
  not start, since there is no SIP line.
- The driver read `STAT 0x1f` at the enable right after the upload, but the
  bus ran.
