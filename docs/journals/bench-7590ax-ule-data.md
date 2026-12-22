# Bench card: read a ULE device's data on the 7590 AX v2

Follows [bench-7590ax-ule-u4.md](bench-7590ax-ule-u4.md): the FRITZ!Smart
Energy 200 is registered and sends data, but encrypted. **The radio
transmits**: run only with the maintainer's agreement for this card.

The card answers:
- whether the device proves its key when it locates (DSAA2 with the UAK);
- whether our key and decryption are right: the MIC tells;
- what the device sends: the first readable records.

## Before

- An image with opendectcell from `f2a98f1` or later.
  `dect-stubd --help 2>&1 | grep uledump` must print a line.
- The device file of the last card, `/etc/opendectcell/ule/devices`, is still
  there. The Energy 200 stays registered: no reset, no registration mode.
- The stock FRITZ!Box out of reach or its DECT off.

## D.1: start

`uledump` writes the device's **keys** to `/tmp/ule-dump`, which stays on the
box.

```
uci -q get opendectcell.main.options          # note it, for D.4
uci set opendectcell.main.options='ulereg,uledump=/tmp/ule-dump'
uci set opendectcell.main.enabled=1; uci commit opendectcell
logger -t bench "D.1 start"
/etc/init.d/opendectcell start; sleep 60
logread | sed -n '/D.1 start/,$p' | grep -e "ule:" -e "ULE device"
```

Pass, within a minute (else unplug the device, plug it in again and wait 2
minutes):
- `ule: 1 device stored`
- `reg: a ULE device located, its key proven`
- `ule: device 1 located, its PMID entered in the chip`

If the device tries but `key proven` never comes, the authentication failed.
Then register it anew once, as in U4.2 (reset to factory settings first), and
note whether that changes it.

## D.2: data

Leave it for 10 minutes. Note the time of each step:
1. no load for 3 minutes;
2. plug in a load of known power (a lamp or a kettle; note its rating);
3. switch the plug off with its button, wait a minute, switch it on.

```
logread | sed -n '/D.1 start/,$p' | grep "ule: device"
```

- `ule: device 1 says, N bytes: [0023 meter-readings: …]` or other types:
  **pass**. Each such line had a right MIC.
- `wrong MIC, message dropped`: our key, nonce or counter is wrong. Keep
  `/tmp/ule-dump` (see D.4) and stop here.
- only `no key yet`: the device did not locate.

## D.3: restart

```
logger -t bench "D.3 restart"
/etc/init.d/opendectcell restart; sleep 180
logread | sed -n '/D.3 restart/,$p' | grep "ule: device"
```

Pass: `located` again, then `says` lines.

## D.4: tidy up

```
logread | sed -n '/D.1 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/data.log
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

- Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.
- All MICs right: `rm /tmp/ule-dump`.
- A wrong MIC: `mv /tmp/ule-dump /etc/opendectcell/ule/dump` (it does not
  survive a reboot in `/tmp`). It holds keys and stays on the box.

## Send back

- `/tmp/data.log` without IPUI and RFPI; the `says` lines in full, with the
  times and loads of D.2.
- **Not** the dump, **not** `/etc/opendectcell/ule/devices`.

## Results

**2026-12-22, `e024886`** [CR 7590AX/A-0021 §A]:
- D.1 passed: `located, its key proven` (twice, 6 s apart; reason open).
- D.2: 14 messages decrypted, **no wrong MIC**. No load test: the plug switched
  itself off 3 to 4 s after being switched on, twice, as it had sometimes done
  under the stock firmware.
- D.3: located again after both restarts; stopped before data was due.
- D.4 passed; the dump is deleted.

Left for later: the load test (what the values of `0x23` mean).
