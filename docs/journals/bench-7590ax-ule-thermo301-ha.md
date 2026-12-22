# Bench card: the Thermo 301 in Home Assistant and LuCI

[home-assistant.md](../home-assistant.md) §13; before it:
[bench-7590ax-ule-thermo301.md](bench-7590ax-ule-thermo301.md). **The radio transmits,
and the card changes the heating**: run only with the maintainer's agreement.

## Before

- Three packages change: `opendectcell` (`dect-stubd`), `opendectcell-mqtt` (`dect-mqtt`) and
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

## A.3: the time at each location

For at least three wakes, more than a minute apart:
- `the time sent` in the same second as the first `located`, `confirmed` at the second.
- Does it still ask (`date-time: 01 00 00 01 01 00`)? How often does it locate now? (Before:
  twice, and the answer was not fetched [CR 7590AX/A-0036 §2].)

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

None yet.
