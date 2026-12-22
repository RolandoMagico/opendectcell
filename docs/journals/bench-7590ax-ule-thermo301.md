# Bench card: the Thermo 301 reports and takes a target

[ule-layer.md](../ule-layer.md), "The radiator controller (Thermo 301)"; facts
[CR 7590AX/A-0034]. **The radio transmits**, and H.5 changes the heating: run
only with the maintainer's agreement, for H.5 with one of its own.

The card answers:
- after which records the device starts to report (step 1, 2 or 3);
- whether the layout of `0x92` and `0x90` is right;
- how long a job waits for a device that sleeps;
- whether it takes a target, and whether an old one stays away.

## Before

- `dect-stubd` with `ule-target` in `dect-stubd --help 2>&1`. Only this program
  changes.
- The Thermo 301 is registered as `0010` and mounted; **no new registration**.
  Its stock box is out of reach or has its DECT off.
- The device file keeps its format, so going back to the old program needs no copy.
- The box's clock is set.
- Note what the device shows: target, and whether its keys are locked.

Wake or relocate it with its own keys first; if nothing comes, take its batteries
out for a moment (*assumed* to make it locate). It may then adapt to the valve again.

## H.1: start, contact and plug as before

```
uci -q get opendectcell.main.options          # note it, for H.6
uci set opendectcell.main.options='ulesend'
uci set opendectcell.main.enabled=1; uci commit opendectcell
logger -t bench "H.1 start"
/etc/init.d/opendectcell start; sleep 20
dect-stubd --ctl 'ule-watch'
```

- Open and close the contact, switch the plug off and on once.
- Pass: both work as before. `version and time` never stands in a line about
  their device numbers.

## H.2: step 1, by itself

Let the Thermo 301 locate, then watch for 5 minutes:

```
logread | sed -n '/H.1 start/,$p' | grep "ule:"
```

- `[0004 …]` from it, then `version and time sent`, and `a query for its
  temperatures sent` once the first is `confirmed`.
- Pass: `ule: device N, record 0x0092, …` and `ule: device N: 21.5 C, target 18.0 C`.
- Compare with the device: target the same, temperature plausible.
- Nothing at all from the device: `dect-stubd --ctl 'ule-start id=0010 step=1'`, and
  wait 31 minutes for `confirmed` or `expired`.
- Turn its wheel by 1 °C and wait up to 20 minutes: a new target is reported.

**It reports, also after the wheel: skip H.3 and H.4.**

## H.3: step 2, only if nothing came

Sends its state with the key lock it last reported, off if it has reported none. A
lock set at the device could go off.

```
logger -t bench "H.3"; dect-stubd --ctl 'ule-start id=0010 step=2'
```

Wait for `confirmed` (up to 31 minutes), then 20 more; turn the wheel once.

## H.4: step 3, only if still nothing came

Sends its temperatures with "leave as it is" everywhere.

```
logger -t bench "H.4"; dect-stubd --ctl 'ule-start id=0010 step=3'
```

As H.3. Check that the target on the device has not changed. If it has, stop.

## H.5: a target (needs its own agreement)

Only if `ule-watch` shows `kind=thermostat`. Choose a value 1 °C beside the present one.

```
logger -t bench "H.5"; date; dect-stubd --ctl 'ule-target id=0010 temp=190'
```

- Pass: `ok verb=ule-target queued=1`, within the sleep time `confirmed`, and the
  device shows it. Note the time from command to `confirmed`.
- Then two quickly after each other, 5 s apart: `temp=200`, `temp=185`. Pass: 18.5 on the
  device, also 35 minutes later. 20 may appear for a moment if the device
  was awake just then, but never after 18.5.
- `temp=75` and `temp=203` give `reason=bad-temp`, nothing is sent.
- Set the old target again.

## H.6: tidy up

```
logread | sed -n '/H.1 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/thermo.log
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.

## Send back

- All `ule:` lines of the device with their times, without IPUI and RFPI, and the raw
  bytes of each `0x0090`, `0x0092` and `0x0007`.
- What the device showed at the same time: target, battery, key lock.
- **not** `/etc/opendectcell/ule/devices`.

## Results

**2026-12-22, `80eba11`** [CR 7590AX/A-0034 §6, §7]: **H.1 and H.3 passed**, H.4 not
needed, H.5 still to do.
- H.1: contact and plug as before.
- H.2: the job must lie in the chip when the device locates. One that was sent after its
  first message was not fetched; at the next location it was confirmed at once.
- Step 1 brought its firmware, product name and interface version (`0x010A`), but no
  temperatures, although the query was confirmed.
- H.3: right after step 2 was confirmed, the first `0x90` and `0x92` came, and since then it
  answers the query too. That step 2 was the cause is *assumed*: the wheel was turned at
  the same moment.
- Target and battery (70 %) agree with the device. The measured 22.5 °C is
  plausible, not compared with a thermometer.
- It did not report for 18 minutes, until the wheel was turned. Whether it wakes by itself
  every 15 minutes is open.
- Within 7 s it located four times and got all of step 1 each time. It asked for the time again
  although that had been confirmed, and was quiet after `0x03` was confirmed **alone**. Whether
  that was the reason is open.
- H.5: **failed.** 19.0 °C was delivered (`0x00`) 15 minutes later, but the device stayed at
  18.0 °C. The record had no time in D8-D11 [CR 7590AX/A-0034 §8].
- It woke by itself after 16 minutes, and again located four times, 2 s apart. So the wheel is
  not the reason.

## Second round: H.7 to H.9

For `dect-stubd` with the start by itself, the stored lock and the time in the target
([ule-layer.md](../ule-layer.md)). It replaces H.2 to H.5.

**Copy the device file first**; the new program writes `DUL4` as soon as it knows the
thermostat, and the older ones cannot read that. The copy holds keys and stays on the box:

```
cp -p /etc/opendectcell/ule/devices /etc/opendectcell/ule/devices.dul3
```

### H.7: a restart, hands off

Lock the device's keys at the device, if that is possible, and note it. Start as in H.1 with
`logger -t bench "H.7 start"`. **Do not touch the device**, wait 20 minutes, then:

```
logread | sed -n '/H.7 start/,$p' | grep "ule:"
dect-stubd --ctl 'ule-watch'
```

- Pass: `id=0010 kind=thermostat` with `temp`, `target`, `battery` and `lock` as at the device,
  without a command. The keys are still locked. The contact and the plug work as before.
- `its state (step 2) sent` should not be there, as the device reports by itself.
- `its key lock is not known`: it reported nothing. Note it; `ule-start id=0010 step=2` by hand
  switches a lock off.
- Then restart the service once more: `kind=thermostat` is there at once.

### H.8: how often it locates

In the same log, for each time it woke:
- how many `located` lines, and how far apart (before: four, 2 s apart);
- our version, the time and the queries went out **once** each, in jobs of their own;
- whether it still asks for the time (`date-time: 01 00 00 01 01 00`) after `0x03` was confirmed.

One location instead of four: that `0x07` and `0x03` shared a job was probably the reason.

### H.9: a target (needs its own agreement)

Choose a value 1 °C beside the present one. Nobody turns the wheel.

```
logger -t bench "H.9"; date; dect-stubd --ctl 'ule-target id=0010 temp=190'
```

- At its next wake: `the target sent`, `job J delivered`, then `has taken the target`.
  **Pass** only with that line, and with 19.0 °C on the device.
- `was delivered, but it reports another`: failed. Note the raw `0x0092` lines before and
  after, with D8-D11.
- Then two, 5 s apart: `temp=200`, `temp=185`. Pass: 18.5 at the device, also 35 minutes later.
- Then a command, and the wheel turned right after it, before the device wakes. Pass: the
  wheel's value stays, the log says `replaced` or `reports another`.
- `temp=75` and `temp=203` give `reason=bad-temp`. Set the old target again. Tidy up as in H.6.

### Results of the second round

**2026-12-22, `94f92ec`** [CR 7590AX/A-0036]: **H.7 and H.9 passed, H.8 in part.**
- H.7: 6 minutes after the restart it woke by itself and reported `0x90` and `0x92` in its first
  message, before anything was sent. Step 2 stayed away. The file is `DUL4`; contact and plug
  report as before.
- H.8: it locates twice, no more four times, 1 to 2 s apart. Our version, the time and both
  queries went out once each. At each second location it asks for the time again, also
  4 minutes after `0x03` was confirmed, but the times it reports are right.
- A job that lay in the chip when it located was fetched, and those after it on the same
  link. If none lay there, the answer to its question was not fetched.
- H.9: 19.0 °C, delivered after 3 min 22 s, reported by the device after 5 min 22 s. Its display
  showed the new target only after a press of its OK key.
- Not tested: locked keys, a second restart with the stored kind, two targets shortly
  after each other, a target and then the wheel.
