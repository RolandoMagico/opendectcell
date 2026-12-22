# Bench card: encrypted sending and switching, FRITZ! Energy

The first encrypted data to a device, then switching it
([ule-layer.md](../ule-layer.md), "Encrypted sending, queries and switching").
**The radio transmits and a mains socket switches**: run only with the
maintainer's agreement for this card.

The card answers:
- whether the second FRITZ! Energy device registers, and with what;
- whether the device accepts our encryption;
- whether it answers a query, and whether it switches;
- how long that takes, with and without paging.

## Before

- `dect-stubd` from opendectcell `fc2e640` or later. Only this program differs from
  the image with `8e7759c`; init script, library packages and kernel module are the
  same. `dect-stubd --help 2>&1 | grep ule-switch` must print a line.
- The second FRITZ! Energy device, an Energy 200 like the first [CR
  7590AX/A-0026]. Freed from its stock box or reset, that box out
  of reach or with its DECT off.
- **A harmless load** in it: a lamp. No heater, fridge, computer or medical
  device: the socket may switch at any moment, also a while after a command.
- The first Energy 200 (the one that switches itself off) and the Control 350
  out of the way: the plug unplugged, the contact not moved.
- The box's clock set (`date`).

## E.1: start

`uledump` writes the devices' **keys** to `/tmp/ule-dump`; delete it in E.7.

```
date
uci -q get opendectcell.main.options          # note it, for E.7
uci set opendectcell.main.options='ulesend,uledump=/tmp/ule-dump'
uci set opendectcell.main.enabled=1; uci commit opendectcell
logger -t bench "E.1 start"
/etc/init.d/opendectcell start; sleep 20
logread | sed -n '/E.1 start/,$p' | grep "ule:"
```

Pass: `ule: 2 devices stored`.

## E.2: register the second device

```
logger -t bench "E.2 register"
/etc/init.d/opendectcell register      # 120 s
```

Put the device into registration mode.

Expected:
- `reg: a ULE device asks for access, DSAA2 key allocation sent` (or `DSAA`:
  note it, the card goes on the same way);
- `ule: device 3 stored, number 0x....`;
- `reg: ULE device registered (…)`, `reg: a ULE device located, its key proven`.

**N below is the number from that line**, probably 3. If the device is rejected,
note the line, and go to E.7 (keep the dump there).

## E.3: the time, the first encrypted data

Nothing to do. After its first message the device asks for the time:

```
logread | sed -n '/E.2 register/,$p' | grep "ule: "
```

- `ule: the time sent to device N, job 1`, then `job 1 confirmed (status 0x00)`.
  The chip delivered it; that alone does not show that the device could read it.
- Leave the device plugged in: unplugging it would probably clear its clock.
- No question for the time: note it and go on.

If after our answer the device locates again at once, or goes silent, it may not
accept the encryption. Note that with the times, go on with E.4 once.

## E.4: query

Wait for a `device N: switch …` line (every 2 minutes). Then:

```
logger -t bench "E.4 query"
dect-stubd --ctl 'ule-query device=N'
sleep 5; logread | sed -n '/E.4 query/,$p' | grep "ule: "
```

- `ok verb=ule-query job=…`, then `confirmed (status 0x00)`.
- **Pass:** a `says … [0040 switch-230v: …]` line comes within a few seconds
  of the confirmation, out of the 2-minute rhythm. This is the proof that the
  device decrypts what we send. Note the bytes: if the first one is `01`, the
  build of `fc2e640` writes no `switch on`/`off` line after it.
- No answer within 10 s: the job may wait up to 2 minutes. Repeat it once
  with `page=1`.
- `reason=waiting`: the last job is still open; wait 15 s.

## E.5: switch, without paging

Three times, lamp in view, 30 s apart. Say aloud or note when it changes:

```
logger -t bench "E.5 off"; dect-stubd --ctl 'ule-switch device=N state=off'
```

```
logger -t bench "E.5 on"; dect-stubd --ctl 'ule-switch device=N state=on'
```

- **Pass:** the socket switches, `confirmed (status 0x00)`, and the device
  reports `switch off` / `switch on`.
- Nothing happens at once: **wait 3 minutes** before the next command. The job
  may lie in the chip until the device reports. Note the delay.
- `not delivered (status 0x..)`: note the status. Only `0x00` is delivered.
- Then leave it on for 5 minutes: does it stay on? (The first device switched
  itself off after 3 to 4 s.)

## E.6: with paging

The stock base wakes the plug for every job [CR 7590AX/A-0026 §3], so run this
also if E.5 was fast.

```
logger -t bench "E.6 off"; dect-stubd --ctl 'ule-switch device=N state=off page=1'
```

And once `state=on`. Note the delay: faster than in E.5? If anything odd happens
(the device locates again, other lines from the chip), note it and stop.

## E.6b: a load, for the units

With the lamp on for at least 5 minutes, note its power from its label and copy
the `[0023 meter-readings: …]` lines, once with the lamp on, once off.

## E.7: tidy up

```
logread | sed -n '/E.1 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/switch.log
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

- Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.
- E.4 passed: `rm /tmp/ule-dump`.
- Otherwise: `mv /tmp/ule-dump /etc/opendectcell/ule/dump`. It holds keys and
  stays on the box.

## Send back

- `/tmp/switch.log` without IPUI and RFPI, all `ule:` lines in full;
- the lamp's power, the times when it switched;
- **not** the dump, **not** `/etc/opendectcell/ule/devices`.

## Results

**2026-12-22, `276b776`** [CR 7590AX/A-0027]: **passed.**
- E.2: DSAA2, code 1 of 2, first try.
- E.3: the time was confirmed with status `0x00` 31 s later, at the device's
  next report.
- E.4: the device answers our encrypted query with `[0040: 00 01]`.
- E.5, E.6: six commands, all confirmed, reported and seen at the lamp. With
  waking within 1 s, without it after 109 and 113 s.
- The lamp then stayed on for 6 minutes: the first device's fault does not show.
- E.6b: the units, see ule-stub-mails.md §21.
- E.7: `parked` is there, no `RADIO MAY STILL TRANSMIT`.

Seen besides: plain records right after the enrolment and empty packets, both
logged as `malformed`. The log now names them. `no confirmation from the chip
after 15 s` is normal without waking.
