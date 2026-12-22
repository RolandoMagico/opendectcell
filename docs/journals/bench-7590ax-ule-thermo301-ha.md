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

Set the target from before again.

## Send back

- The results of A.1 to A.10, the `ule:` and `mqtt:` lines with their times, without IPUI, RFPI,
  addresses and names.
- **not** the broker's login, `/etc/opendectcell/ule/devices` or any retained topic with a real name.

## Results

2026-12-22, full image with opendectcell `3355d3f` and kmod `70448e4` [CR 7590AX/A-0037].

| Step | Result |
|---|---|
| A.1 | on the box only: contact and socket report. Not checked in Home Assistant |
| A.2 | values and entities are there. An hour's availability not checked yet |
| A.3 | in part, below |
| A.4 | passed: delivered after 2 min 3 s, taken after 4 min 9 s |
| A.5 | passed: delivered after 31 s, taken after 2 min 52 s; Home Assistant showed it as `waiting` |
| A.6 to A.10 | not tested |

After the box restarted, all three devices were back by themselves (`DUL4` read, MQTT connected).

**A.3, the time:** sent in the second of the first location and confirmed on that link, six
times of six. The device still locates again 1 to 3 s later, and asks for the time again in
five of the six. So a confirmed time does not prevent the question. Cause open. Before the box had
its own time nothing was sent, as meant.

**Reports:** since the first target the device reports mostly every 2 to 2.5 minutes, not
every 16, also between two targets, while it still names 15 minutes. Without commands 22
intervals in a row were 2:05 to 2:21 minutes. With `ule-start step=1` by hand at each
location the next round came after 16 min 2 s. So each location needs its start records; up to
`3355d3f` they went out once in 10 minutes. Changed after that; A.3 is to be repeated, and a
target now takes up to 16 minutes.
