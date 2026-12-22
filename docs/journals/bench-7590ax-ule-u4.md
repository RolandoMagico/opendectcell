# Bench card: a ULE device registers on the 7590 AX v2 (step U4)

Step U4 of [ule-layer.md](../ule-layer.md): the FRITZ!Smart Energy 200
registers with DSAA2. **The radio transmits**: run only with the maintainer's
agreement for this card.

The card answers:
- whether the device accepts our DSAA2, so whether the computation and the
  fixed code are right;
- whether it then locates on the same link, which we hold for 10.5 s
  (A-0018 §A), and takes the TPUI that becomes its PMID;
- whether the device then sends data (`0x0152`), and still does after a
  restart of the service.

## Before

- An image with opendectcell from `4c41ea3` or later; older ones release the link
  too early. `strings /usr/sbin/dect-stubd | grep "last MM message"` must print
  a line.
- The service off, the radio parked.
- The Energy 200 removed from its stock FRITZ!Box (or reset to factory
  settings), that box out of reach or its DECT off.
- The authentication code is fixed and public: keep the window short and have
  only this device in registration mode.

## U4.1: start with enrolment on

`options` may hold values already; note them, and append.

```
uci -q get opendectcell.main.options          # note it, for U4.5
uci set opendectcell.main.options='ulereg'    # or: '<old value>,ulereg'
uci set opendectcell.main.enabled=1; uci commit opendectcell
/etc/init.d/opendectcell start; sleep 20
ps w | grep [d]ect-stubd
logread | grep "ule:"
```

Pass: `ulereg` on the command line, `ule: 0 devices stored` (`1 device stored`
if the file of the first run is still there, which is fine), and an
`ule: caps queue …` line.

## U4.2: register the device

```
logger -t bench "U4.2 start"
/etc/init.d/opendectcell register      # 120 s
```

Put the Energy 200 into registration mode and watch its LED.

Expected in the log, in this order:
- `reg: a ULE device asks for access, DSAA2 key allocation sent`
- `ule: device 1 stored, number 0x0010` (or `stored again`)
- `reg: ULE device registered (authentication code 1 of 2)`
- `reg: a ULE device located`, within 10 s and on the same link
- `ule: device 1 located, its PMID entered in the chip`
- `link: released after the ULE enrolment (0x0202 …)`, about 10 s after
  `registered`; or `link: the ULE device ended it itself …`
- `reg: registration closed (ULE device enrolled)`, once the link is down

If it fails, the line says where:
- `reg: it proposed …` instead of the first line: the request did not name
  manufacturer code `0x0B74` where we look, so it took the handset's path;
- `ULE device rejected (authentication failed)`: the device's RES did not
  match, or an element was missing or wrong;
- `ULE device rejected (no answer, or it refused the key allocation)`;
- registered, no `located`, and `the ULE device ended it itself` soon after: it
  probably refused our AUTHENTICATION-REPLY or the ACCEPT. Note the time
  between the two lines and the message number;
- registered, no `located`, and we released after 10 s: it stayed silent. Note
  the message number (`0x40` is its AUTHENTICATION-REQUEST, so nothing came
  after it). Unplug it, plug it in again, wait 2 minutes;
- located again and again: it does not take our LOCATE-ACCEPT.

One more try is enough; do not repeat beyond that.

## U4.3: data

Leave it for 10 minutes with a load plugged in, and press its button twice.

```
logread | sed -n '/U4.2 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/u4.log
grep "ule: rx data" /tmp/u4.log | head
```

Any `ule: rx data` line is a pass. None, with `located` in the log: the chip
may need the call key (`0x0208`), or the device waits for something else.

## U4.4: restart

```
logger -t bench "U4.4 restart"
/etc/init.d/opendectcell restart; sleep 60
logread | sed -n '/U4.4 restart/,$p' | grep "ule:" | tee /tmp/u4-restart.log
```

Pass: `ule: 1 device stored` and `ule: 1 stored PMID entered in the chip`.
Then press the button again: `ule: rx data` as in U4.3.

## U4.5: tidy up

```
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`. Keep
`/etc/opendectcell/ule/devices` for the next card. To serve at the stock box
again, the device needs a reset to factory settings; then delete the file.

## Send back

- `/tmp/u4.log` and `/tmp/u4-restart.log`, without IPUI, RFPI and PMID (the
  daemon hides PMIDs unless `-p` is given).
- What the LED showed. **Not** `/etc/opendectcell/ule/devices`: it holds the
  device's key.

## Results

**2026-12-22, `bcb93ca`** [CR 7590AX/A-0018 §B]:
- U4.1 passed.
- U4.2: registered at the first try with authentication code 1 (all zero). Our
  base released the link within the same second; no `located`, no new link in
  5 minutes, not after unplugging either. LED: fast blinking for some seconds.
- U4.3: not possible without a PMID.
- U4.4 and U4.5 passed; the device file is still on the box.

**Second run, 2026-12-22, `3770696`, with the link held** [CR 7590AX/A-0019 §A]:
all passed.
- U4.2: registered, located on the same link a second later, TPUI confirmed;
  the device cleared the link itself.
- U4.3: 14 packets in 8.5 minutes, flags always `0x01`, some without a button
  press. The content is encrypted, so no record could be read.
- U4.4: after the restart the device located by itself within 8 s, and data
  came again.
- The device's DECT LED is lit steadily. The first of two button presses
  switched the plug off again at once; the user has seen that under the stock
  firmware too.

Next: [bench-7590ax-ule-data.md](bench-7590ax-ule-data.md).
