# Bench card: the Thermo 301 in Home Assistant and LuCI

[home-assistant.md](../home-assistant.md) §13; before it:
[bench-7590ax-ule-thermo301.md](bench-7590ax-ule-thermo301.md). **The radio transmits,
and the card changes the heating**: run only with the maintainer's agreement.

## Before

- Three packages change (for the repeat of A.3 only `dect-stubd`): `opendectcell` (`dect-stubd`), `opendectcell-mqtt` (`dect-mqtt`) and
  `luci-app-opendectcell`. The device file keeps its format (`DUL4`).
- MQTT is set up as in [bench-7590ax-home-assistant.md](bench-7590ax-home-assistant.md).
- Note the present target. A step "wait" is up to 16 minutes, 31 at most.
- Write down which log lines come at which time:
  `logread | grep -e "ule:" -e "mqtt:"`

## A.1: nothing else has changed

- The contact and the socket are the same devices in Home Assistant, with their names, areas
  and history. Their entity ids are the same. Both work.
- Pass: no second device, nothing "no longer provided".

## A.2: the radiator controller appears

- Until its first report after the start it is unavailable. Then: one device with a climate
  entity, room temperature, "Requested target" (unknown), "Target request" (`none`), "Heating
  setting" (`temperature`), and as diagnostics battery, battery low, keys locked, last report.
- The values agree with LuCI, Network > DECT, Smart home, and Status > DECT.
- It stays available over an hour, while it sleeps.

## A.3: the start records at each location

Over at least an hour without commands:
- At **each** location version, time and both queries are sent and `confirmed`, also at the
  second to fourth of a round.
- The rounds are about 16 minutes apart, not 2. Note how many locations a round has.
- Once with a target that waits: it is `delivered` once in the round, not at each location.
  Is it `taken` in the same round or in the next? No `failed` in between.

## A.4: a target from Home Assistant

- Set 1 °C more in the climate card. At once: the card still shows the old target, "Requested
  target" the new one, "Target request" `waiting`. LuCI says "… waits for the radiator
  controller".
- Wait. `delivered`, then `taken`; the card shows the new target, "Requested target" is unknown.
- Note the time from command to `taken`. No error before.

## A.5: a target from LuCI

- "Set…", 1 °C less. Home Assistant shows it as waiting too. Wait for `taken`.

## A.6: two targets shortly after each other

- In Home Assistant 20.0, and 5 s later 18.5. "Requested target" is 18.5.
- Pass: 18.5 at the device, also 35 minutes later; 20 never after it.

## A.7: a target, then the wheel

- Set 20.0, then turn the wheel to 17 before the device has fetched it. Turning can wake it:
  note which came first in the log.
- Pass if the wheel was turned after the command: 17 stays, "Target request" says `replaced`
  or `failed`.
- The other way round: turn to 17, wait 2 minutes, set 20.0. Pass: 20 is `taken`.

## A.8: locked keys

- Lock the keys at the device. Wait: "Keys locked" is on, LuCI says "keys locked".
- Restart the base's service, hands off. Wait two wakes. Pass: the keys are still locked at the
  device; `its state (step 2)` was sent either not at all or with the lock kept.
- Set a target with locked keys: it is `taken`, the keys stay locked. Unlock them.

## A.9: off and always on

- At the device: "off". Home Assistant: mode `off`, no target, "Heating setting" `off`.
- "On" at the device: mode `heat`, no target, "Heating setting" `always on`.
- Press the mode buttons in Home Assistant: nothing is sent, the shown mode stays.

## A.10: a retained command, and restarts

- Publish `21.0` retained to the device's `…/set`: the log says it is ignored, no target waits.
  Delete it with an empty retained message.
- Restart Home Assistant, then the broker: the device is back with its values.
- Restart the base while a target waits: it is forgotten. "Target request" is `none`.

## A.11: the valve

New after `571774a`; needs all three packages.
- Valve closed (target well below the room temperature): "Valve position" 0, the climate card says
  idle, LuCI "valve closed".
- Set a target 2 °C above the room temperature. After it is `taken`, within about a minute and at the
  latest at the next round: "Valve position" above 0, the card says heating, LuCI "valve … % open".
- "Valve status" is `ok`. A controller whose valve has not moved since it was mounted: position
  and action unknown, not 253.
- At the device "off": the card says off.
- If it can be had: a fully open valve ("always on" at the device). Its value tells whether the
  unit is percent (100 expected).

## A.12: what seldom changes

New after `44b01b8`; needs all three packages. Compare with what is set at the device or its old base:
- Each controller in Home Assistant, diagnostic: economy and comfort temperature, open window
  sensitivity and duration; its firmware at the device itself, once it has said it.
- LuCI, Smart home, "Details" under its name: the same values.
- A socket with a standby rule: "Standby switch-off" on, threshold and delay as in LuCI. One
  without: off, and both unknown.
- After a restart of the base all of these are unknown until reported, none is 0.

## A.13: a silent contact

- Take the battery out of a contact, or carry it out of range. 95 minutes after its last report it
  is unavailable in Home Assistant, not "closed". With the battery back, it is there again at its
  next report.
- A contact left alone for some hours stays available.
- After a restart of the base it is unknown until it reports, 33 minutes at most as a rule.

## A.14: from which valve position on it heats

New after `209b96b`; needs `dect-mqtt`, its init script and the page's `ule.js`, not `dect-stubd`.
- Without the setting: a controller at 5 % or more is heating in Home Assistant, at 1 to 4 % idle.
  "Valve position" shows the number as before.
- LuCI, Smart home, "Heating from valve position": set it above the position of a controller that heats,
  Save & Apply. Within seconds it is idle, without a restart of the box; the base keeps running and
  no device loses its values. Empty the field: heating again.
- The page refuses 0, 101 and 5.5.
- `uci set opendectcell-mqtt.mqtt.heating_from=0`, commit, `/etc/init.d/opendectcell-mqtt reload`: the
  service runs, one line in the log, 5 counts. Delete the option again.

## A.15: the week plan, only read

New after `8d50d96`; needs `dect-stubd` only. Its restart makes the base forget all readings until the
devices report again. Changes nothing at the device.
- `dect-stubd --ctl 'ule-plan id=0010'`, once per controller. Answer: `ok verb=ule-plan queued=1`.
- With its next round, up to 16 minutes: `a query for its week plan sent`, confirmed, then
  `record 0x0008, 5 bytes: 00 91 …` and `holds no week plan` or `holds a week plan, checksum …`.
- Not `no answer about its week plan came within 60 s`: `70d3ed3` said `no week plan came within 60 s`
  although the answer was there.
- Still open: a device that does hold a plan, its checksum, and whether it ever sends the plan itself.
- No second query by itself in the rounds after that.

## A.16: off, and on again

New after `78ff519`; needs `dect-stubd`, `dect-mqtt` and the page's `ule.js` and rights file. **Heats or stops heating:**
use one controller whose room may cool down, and note its target first. Each step with the time.
1. Mode `off` in Home Assistant. At once "Requested setting" `off` and "Target request" `waiting`, the mode stays
   `heat`. LuCI: "Switching off waits". After its next round, 16 minutes at most: `taken`, mode `off`, action
   `off`, and the device's display says off. The log's record `0x0092` has `fd` as its third byte.
2. Mode `heat`: the target noted before waits, then is taken; mode `heat`.
3. `heat` again: nothing waits, nothing changes.
4. `off`, and `heat` before the device fetches it: the old target waits, not "off".
5. `off`, and a target of 0.5 °C less: that target waits, and is taken.
6. The automation: open the contact (`off`), close it (`heat` and one to three targets in the same second). The
   last target counts. The other way round, `off` right after the targets: off.
7. With a window open so long that the device notices: is "off" fetched then, and what does it report afterwards?
   A `replaced` without anybody at the wheel would be a fault.
8. "Off", and turn the wheel before the device fetches it: `replaced`, the wheel counts.
9. LuCI, "Set…": off, and on again, as before.
10. After a restart of `dect-stubd` with the device off, once it has reported: `heat` sets its comfort temperature.

Set the target from before again.

## Send back

- The results of A.1 to A.16, the `ule:` and `mqtt:` lines with their times, without IPUI, RFPI,
  addresses and names.
- **not** the broker's login, `/etc/opendectcell/ule/devices` or any retained topic with a real name.

## Results

2026-12-22, full image with opendectcell `3355d3f` and kmod `70448e4` [CR 7590AX/A-0037].

| Step | Result |
|---|---|
| A.1 | on the box only: contact and socket report. Not checked in Home Assistant |
| A.2 | values and entities are there. An hour's availability not checked yet |
| A.3 | in part, below; repeated with `a1f0f82`: passed, see the last section |
| A.4 | passed: delivered after 2 min 3 s, taken after 4 min 9 s |
| A.5 | passed: delivered after 31 s, taken after 2 min 52 s; Home Assistant showed it as `waiting` |
| A.6 | passed with `a1f0f82`: 15, 18 and 22 °C within one second, only 22 delivered and taken [CR 7590AX/A-0039 §5] |
| A.7 to A.10 | not tested |
| A.11 | in part, with `60c3451`: an open valve passed, see the last section |
| A.12 | passed with `209b96b`, see the last section |
| A.13, A.16 | not tested |
| A.14 | in part, with `8d50d96`: see its section below |
| A.15 | with `70d3ed3`: the query works, its answer was not recognised, see the last section |

After the box restarted, all three devices were back by themselves (`DUL4` read, MQTT connected).

**A.3, the time:** sent in the second of the first location and confirmed on that link, six
times of six. The device still locates again 1 to 3 s later, and asks for the time again in
five of the six. So a confirmed time does not prevent the question. Cause open. Before the box had
its own time nothing was sent, as meant.

**Reports:** since the first target the device reports mostly every 2 to 2.5 minutes, not
every 16, also between two targets, while it still names 15 minutes. Without commands 22
intervals in a row were 2:05 to 2:21 minutes. With `ule-start step=1` by hand at each
location the next round came after 16 min 2 s. So each location needs its start records; up to
`3355d3f` they went out once in 10 minutes. Changed in `a1f0f82`.

### Repeat of A.3 with `a1f0f82`

2026-12-22, only `dect-stubd` replaced [CR 7590AX/A-0037].

- **Without commands**, a little over an hour: five rounds of four locations each. The pauses
  between them were 16:02, 16:04, 16:02 and 16:02 minutes, so about 15 locations an hour, not 50.
  Version, time and both queries were handed over at each location.
- Within a round the locations are mostly 2 s apart, once 1 s and once 3 s. The log has whole
  seconds only, so it does not show whether a gap was below the 1 s limit.
- **With a target that waits** (19.0 from Home Assistant): handed over at the first location of
  the next round, 12 min 41 s after the command, and `taken` 3 s later in the same round. The
  round itself came 16:02 minutes after the one before: the target did not change the interval.
- So a target takes as long as the wait for the next round, up to about 16 minutes. The times
  of A.4 and A.5 above came from the short interval of `3355d3f`.
- Open: why the device locates four times in a round, and which of the four records it needs.

### A.11 with `60c3451`

2026-12-22, full image [CR 7590AX/A-0039 §8].

- **Open valve: passed.** Target 22 °C at 21.5 °C: Home Assistant shows 54 %, status `ok` and
  heating, LuCI 54 % open. While the room warmed up the position went 60, 57, 54.
- **Not moved since it was mounted** (`fd`): the position is unknown, the status `ok`, as meant.
- Closed valve: the control line says `valve=0 fault=0`. Not checked in Home Assistant and LuCI.
- Not checked: the device "off", and a fully open valve, so percent stays *assumed*.

### A.12 with `209b96b`

2026-12-23, full image [CR 7590AX/A-0040 §6].

- **Passed**, in Home Assistant (looked at for one controller) and in LuCI's "Details": economy 16 °C, comfort 21 °C, open window
  sensitivity 8 and duration 10, firmware 5.35, the same for all three controllers on the control socket.
- One socket has a standby rule (below 2 W for 30 minutes), shown in Home Assistant; five have none.
- Only the radiator controllers named a firmware, no socket and no contact.
- Both contacts report by themselves with `sleep=30`, about every 31.5 and 32.7 minutes, none missing
  in the log of one night.
- After a target was lowered from 22 to 18 °C the valve went from 64 to 2 and only hours later to 0.

### A.14 with `8d50d96`, and a valve that did not move

2026-12-23, three files exchanged on the running box [CR 7590AX/A-0041 §5, §6].

- **A.14 in part:** with the limit at 90 Home Assistant showed a controller at 20 % as idle; then set back
  to 5. Not checked: that it is heating again, the page's check of the range, and a wrong value.
- **A position that stayed unknown (`fd`) was a fault:** one controller had a target 3 °C above the room for 18
  minutes, its valve did not move and the radiator stayed cold, with status `ok`. After the
  adaptation was started at the device (mounting in its menu, long press of OK) the motor ran;
  later it reported 0, then 81 %, and the radiator was warm.

### A.15 with `70d3ed3`

2026-12-23, only `dect-stubd` replaced [CR 7590AX/A-0042 §6].

- All three controllers confirmed the query and answered at once, with `0x0008`, 5 bytes, `00 91 00 00 00`: a
  checksum of the plan, not the plan. None had sent that record before.
- Checksum 0 is taken to mean that no plan is stored (*assumed*), at all three.
- `dect-stubd` did not know this answer and logged `no week plan came within 60 s`, which is
  misleading. Changed after that; not yet run on the box.
