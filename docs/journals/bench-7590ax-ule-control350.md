# Bench card: the FRITZ!Smart Control 350 on the 7590 AX v2

The Control 350 proposes DSAA instead of DSAA2 and was refused at the first
try [CR 7590AX/A-0021 §B]. **The radio transmits**: run only with the
maintainer's agreement for this card.

The card answers:
- whether it registers with DSAA and the fixed code, and locates;
- whether its data is unencrypted, as the stock host's code suggests
  (*assumed*);
- whether the chip needs `0x0208` first;
- what a key press looks like.

**Correction:** the Control 350 is a door and window contact and has no keys.
For C.3 hold the magnet to it and take it away instead (see Results).

## Before

- An image with opendectcell from `cfff6a1` or later.
  `dect-stubd --help 2>&1 | grep ulekey` must print a line.
- The Control 350 freed from its stock box (or reset to factory settings), that
  box out of reach or its DECT off. Fresh batteries.
- The Energy 200 unplugged, so that the log shows one device. Its entry in
  `/etc/opendectcell/ule/devices` may stay; the Control 350 then is device 2.

## C.1: start

`uledump` writes the devices' **keys** and all registration messages, both
ways, to `/tmp/ule-dump`. (An answer may stand there before the message it
answers.)

```
uci -q get opendectcell.main.options          # note it, for C.5
uci set opendectcell.main.options='ulereg,uledump=/tmp/ule-dump'
uci set opendectcell.main.enabled=1; uci commit opendectcell
logger -t bench "C.1 start"
/etc/init.d/opendectcell start; sleep 20
logread | sed -n '/C.1 start/,$p' | grep "ule:"
```

Pass: `ule: 1 device stored` (or 0) and an `ule: caps queue …` line.

## C.2: register

```
logger -t bench "C.2 register"
/etc/init.d/opendectcell register      # 120 s
```

Put the Control 350 into registration mode and watch its display and LED.

Expected, in this order:
- `reg: a ULE device asks for access, DSAA key allocation sent`
- `ule: device 2 stored, number 0x0011`
- `reg: ULE device registered (authentication code 1 of 2)`
- `reg: a ULE device located, its key proven`
- `ule: device 2 located, its PMID entered in the chip`

If it fails:
- `reg: it proposed DSAA …` without the first line: it was not recognised;
- `ULE device rejected (…)`: the line names the reason;
- registered but not `located` within 10 s: press a key, wait a minute.

One more try is enough. Then go to C.5 and keep the dump.

## C.3: key presses

Wait a minute. Then press each key once, 10 s apart, one long press at the
end. Note the time and the key.

```
logger -t bench "C.3 keys"             # before the first press
logread | sed -n '/C.3 keys/,$p' | grep "ule:"
```

- `ule: device 2 says, unencrypted: [0095 button-state: …]`: **pass**.
- `ule: device 2 sent no readable records: …`: data comes, but not in this
  form (perhaps encrypted). Note it and go to C.5.
- no `ule: rx data` line at all: go to C.4.

## C.4: only if no data came

```
uci set opendectcell.main.options='ulereg,uledump=/tmp/ule-dump,ulekey'
uci commit opendectcell
logger -t bench "C.4 ulekey"
/etc/init.d/opendectcell restart; sleep 30
```

Press a key and wait up to 2 minutes for `located, its key proven` and
`ule: link key to the chip (0x0208)`. Then repeat C.3. If it does not locate
again, note that and go on.

## C.5: tidy up

```
logread | sed -n '/C.1 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/c350.log
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

- Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.
- C.3 or C.4 passed: `rm /tmp/ule-dump`.
- Otherwise: `mv /tmp/ule-dump /etc/opendectcell/ule/dump`. It holds keys and
  stays on the box.

## Send back

- `/tmp/c350.log` without IPUI and RFPI; the `says` lines in full, with the
  time and key of each press.
- What the display and the LED showed.
- **Not** the dump, **not** `/etc/opendectcell/ule/devices`.

## Results

**2026-12-22, `54ee616`** [CR 7590AX/A-0023]: **passed.**
- C.1: the device file in the old format was read.
- C.2: registered at the first try, code 1 of 2; registered, located and its
  PMID entered within 2 s.
- C.3, with the magnet: every change came once, `[0011: 00 80 00 00 00 00 0s]`
  with `s` 1 open, 0 closed, and `[0002: 5a 00]`. The data is not encrypted.
  The user did not note the single times; the meaning of `s` follows from the
  order they were asked to keep.
- C.4 was not needed: the data comes without `0x0208`.
- C.5: `parked` is there, no `RADIO MAY STILL TRANSMIT`.

Seen besides:
- After each of the two location registrations 10 packets of zeros, 1 s apart. The log
  called them `no readable records`; it now says `sent an empty packet`.
- The device located again by itself at 09:23:58; reason open.

Left for later: the device after a restart of the base, and over a long rest.
