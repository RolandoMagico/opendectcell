# Bench card: readings, expiring commands, removing a device

Step 1 of [home-assistant.md](../home-assistant.md) §11, without Home Assistant.
**The radio transmits and a mains socket switches**: run only with the
maintainer's agreement for this card.

The card answers:
- whether `ule-watch` shows what the devices report;
- **whether a dropped command stays dropped** (`0x015E`, P3 `0x08`), so far
  *analysed* only;
- what the chip answers to the drop;
- whether removing a device works (W.6, only if the maintainer wants it).

## Before

- `dect-stubd` from opendectcell `209eb77` or later. Only this program changes; init
  script, library packages and kernel module stay.
  `dect-stubd --help 2>&1 | grep ule-watch` must print a line.
- **Copy the device file.** The new program writes it in a new format that the
  old one cannot read. It holds keys and stays on the box:

```
cp -p /etc/opendectcell/ule/devices /etc/opendectcell/ule/devices.dul2
```

- The second Energy 200 (number `0012`) with **a harmless load**: a lamp. No
  heater, fridge, computer or medical device.
- The first Energy 200 unplugged. The Control 350 at hand.

## W.1: start

```
uci -q get opendectcell.main.options          # note it, for W.7
uci set opendectcell.main.options='ulesend'
uci set opendectcell.main.enabled=1; uci commit opendectcell
logger -t bench "W.1 start"
/etc/init.d/opendectcell start; sleep 20
dect-stubd --ctl 'ule-watch'
```

Pass: three `ule` lines with `id=0010`, `0011`, `0012`, then `ok verb=ule-watch
devices=3`. No `switch` and no `open` before a device has reported.

## W.2: readings

Wait for the plug's report (up to 2 minutes), open and close the contact once,
then:

```
dect-stubd --ctl 'ule-watch'
```

- Pass: `id=0012 kind=plug … switch=… power=… temp=…` and `id=0011
  kind=contact … open=0 battery=…`. The figures agree with the last `says`
  lines in the log.
- Open the contact and repeat: `open=1`.

## W.3: switching still works

```
logger -t bench "W.3 off"; dect-stubd --ctl 'ule-switch id=0012 state=off'
```

```
logger -t bench "W.3 on"; dect-stubd --ctl 'ule-switch id=0012 state=on'
```

Pass: the lamp follows within about 1 s, `confirmed (status 0x00)` each time. If
not, stop here and go to W.7.

## W.4: a dropped command stays dropped

The lamp is on. Without waking, a command waited in the chip for the plug's next
regular report, 109 and 113 s, and then switched [CR 7590AX/A-0027]. Now it must
not.

Wait for a regular report (`device 3: switch on` in the log, nobody asked), and
**within 10 s after it**:

```
logger -t bench "W.4 off, no waking"; dect-stubd --ctl 'ule-switch id=0012 state=off page=0'
```

Do nothing for **5 minutes**, lamp in view.

- After 20 s: `ule: device 3, job … expired after 20 s, dropped`.
- **Pass:** the lamp stays on, also at the next two regular reports, and these say
  `switch on`.
- **Fail:** the lamp goes off after about 2 minutes. Note the time; then the drop
  does not work, and Home Assistant must not switch before that is solved.
- If the job is `confirmed` before the 20 s, the plug was awake: repeat.
- Note any `0x015D` line after the drop, with its status.

Do it twice. Then a normal command, to see that the drop has not blocked the
plug:

```
logger -t bench "W.4 off, waking"; dect-stubd --ctl 'ule-switch id=0012 state=off'
```

Pass: the lamp goes off within about 1 s. Switch it on again the same way.

## W.5: a plug that is not there

Pull the plug out of the wall, wait 10 s, then:

```
logger -t bench "W.5 off"; dect-stubd --ctl 'ule-switch id=0012 state=off'
```

- Pass: `device 3 paged` at once, after 3 and after 7 s, `expired` after 20 s.
- After 30 s put it back. Pass: it locates, and it does **not** carry out the
  command. Whether it starts on or off is its own setting: note it, and compare
  with a second time out and in without a command.

## W.6: remove the first Energy 200 (optional)

**Only if the maintainer says so in so many words:** the device's key is deleted for
good, and to use the device again it must be registered anew.

```
logger -t bench "W.6 forget"; dect-stubd --ctl 'ule-forget id=0010' 'ule-watch'
```

- Pass: `ok verb=ule-forget`, then two devices; `id=0011` and `0012` are now
  `device=1` and `2`.
- W.3 once more with `id=0012`: the other plug still switches.

## W.7: tidy up

```
logread | sed -n '/W.1 start/,$p' | grep -e opendectcell -e dect-stubd -e bench > /tmp/watch.log
uci set opendectcell.main.options='<old value>'   # or: uci delete opendectcell.main.options
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

- Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.
- To go back to an older `dect-stubd`: copy `devices.dul2` back to `devices` first.
  Otherwise delete `devices.dul2`: it holds keys, also that of a removed device.

## Send back

- `/tmp/watch.log` without IPUI and RFPI, all `ule:` lines in full;
- the output of `ule-watch` from W.1, W.2 and W.6;
- per command: what was sent, when the lamp changed.
