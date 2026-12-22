# Bench card: the time for the Control 350

The first data this base sends to a ULE device: the answer to its question
for the time ([ule-layer.md](../ule-layer.md), "Sending to the devices"). **The
radio transmits**: run only with the maintainer's agreement for this card.

The card answers:
- whether the chip takes a `0x015C` and confirms it with `0x015D`;
- whether the device takes the time;
- whether the device still reports after a restart of the base.

## Before

- An image with opendectcell from `3db0e56` or later.
  `dect-stubd --help 2>&1 | grep ulesend` must print a line.
- The Control 350 registered (card
  [bench-7590ax-ule-control350.md](bench-7590ax-ule-control350.md)), its stock
  box out of reach or with its DECT off. The Energy 200 unplugged.
- The box's clock set: `date` shows the right local time, and
  `uci get system.ntp.enabled` is not `0`. Without a set clock the daemon does
  not answer, and says so.

## T.1: start, and the device after a restart of the base

`uledump` is not needed here; leave it out, so that no keys are written.

```
date
uci -q get opendectcell.main.options          # note it, for T.4
uci set opendectcell.main.options='ulesend'
uci set opendectcell.main.enabled=1; uci commit opendectcell
logger -t bench "T.1 start"
/etc/init.d/opendectcell start; sleep 20
logread | sed -n '/T.1 start/,$p' | grep "ule:"
```

- Pass: `ule: 2 devices stored` and `ule: 2 stored PMIDs entered in the chip`.
- Then open and close the contact once, 10 s apart, before touching its
  battery. `[0011: …]` lines: the device works on after a restart of the base.
  None: note it and go on.

## T.2: the question and the answer

```
logger -t bench "T.2 battery"
```

Take the Control 350's battery out, wait 10 s, put it in again. Do **not** use
its reset opening, that would undo the registration.

```
sleep 60; logread | sed -n '/T.2 battery/,$p' | grep -e "ule:" -e "reg:"
```

Expected:
- `reg: a ULE device located, its key proven`
- `… says, unencrypted: [0004 …] [0003 date-time: 01 00 00 01 01 00]`
- `ule: the time sent to device 2, job 1`
- `ule: device 2, job 1 confirmed (status 0x00)`: **pass**.

Only status `0x00` means delivered [CR 7590AX/A-0024 §2]. An image from before
that fact was known (`3db0e56`) also writes `confirmed` for `0x04` and `0x10`;
both mean **not** delivered.

Otherwise:
- `our clock is not set`: set it and repeat;
- `no confirmation from the chip after 15 s`, or `not delivered`: note the
  line and the status, go on with T.3;
- no `located` within 2 minutes: open and close the contact once. If nothing
  comes, go to T.4.

## T.3: did it take the time?

Leave it alone for 5 minutes, then open and close the contact once. Look for
further `date-time` lines:

```
logread | sed -n '/T.2 battery/,$p' | grep -e date-time -e "its clock" -e empty
```

- `its clock is right`: **pass**, the numbers are right.
- A clock of about now, but wrong in some field: the format is another one.
  Note the bytes and the time of the line.
- `01 00 00 01 01 00` again: note whether a `located` line stands right
  before it (then the device restarted), or not (then it did not take the time).
- No further question at all: neither proves nor disproves it. Note it.

Count the `empty packet` lines too: without an answer there were 10.

## T.4: tidy up

```
logread | sed -n '/T.1 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/time.log
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.

## Send back

- `/tmp/time.log` without IPUI and RFPI, all `ule:` lines in full with their times;
- `date` of the box at T.1, and what the LED showed;
- **not** `/etc/opendectcell/ule/devices`.

## Results

Not run yet.
