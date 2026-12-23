# ULE devices in Home Assistant over MQTT (design)

The maintainer agreed to this design on 2026-12-22 (section 10). It is built in
the steps of section 11; step 1 (`dect-stubd`) passed on the radio [CR 7590AX/A-0028].
Devices so far: the FRITZ!Smart Control 350
(contact) and the Energy 200 (plug); their records are in
[ule-stub-mails.md](ule-stub-mails.md) §7, §19-§21 [CR 7590AX/A-0023, A-0027].
What the base does with them today is in [ule-layer.md](ule-layer.md).

Facts about Home Assistant are from its documentation
([MQTT](https://www.home-assistant.io/integrations/mqtt/),
[binary sensor](https://www.home-assistant.io/integrations/binary_sensor.mqtt/),
[switch](https://www.home-assistant.io/integrations/switch.mqtt/),
[sensor](https://www.home-assistant.io/integrations/sensor.mqtt/)), read on
2026-12-22.

## 1. Pieces

```
devices ~~ air ~~ chip ── dect-stubd ──(control socket)── dect-mqtt ──(MQTT)── broker ── Home Assistant
```

- **`dect-stubd`** keeps the radio, the keys and the devices' last values. It
  gets no network code.
- **`dect-mqtt`**, new, a small C program in a package of its own,
  `opendectcell-mqtt`: a client of the control socket and of the broker. It
  translates, and holds neither keys nor radio logic. If it dies, the base runs on.
- **The broker** is not on this box: the one that already runs next to Home
  Assistant in the LAN (decision 1).

Why a C program with `libmosquitto` and not a script around `mosquitto_pub`:
one lasting connection is needed for the last will (section 4), and no password
may stand on a command line, where every local process can read it. No ucode
binding for MQTT was found.

Other boxes: a separate package that nothing depends on. Without it, and
without the new options, nothing changes.

## 2. Control socket, new messages

The socket takes four clients at once, and clients ignore verbs they do not
know, so baresip is not affected.

| Message | Direction | When |
|---|---|---|
| `ule-watch` | client to stubd | asks for the messages below from now on; only a client that asks gets them. First comes a `ule` line per device, then `ok verb=ule-watch devices=N` |
| `ule device=3 id=0012 kind=plug seen=0 switch=on power=464 current=381 voltage=231058 energy=854306 factor=532 temp=230` | stubd to client | at each readable report. Raw integers in the devices' units; a value not known since the start is left out |
| `ule device=2 id=0011 kind=contact seen=40 open=1 battery=100 sleep=30` | stubd to client | the same for a contact; `sleep` once it has said it |
| `ule device=1 id=0010 kind=thermostat seen=0 temp=225 target=180 battery=70 low=0 lock=0 valve=57 fault=0 sleep=15 order=waiting wanted=190` | stubd to client | the same for a radiator controller, also when `order` changes; `target` can be `off` or `on`. §13 |
| `ule-info id=0010 economy=160 comfort=210 window=8 window_min=10 firmware=5.35` | stubd to client | what seldom changes, right before the `ule` line of the same device; a plug has `standby=1 standby_power=200 standby_s=1800`, `standby_clear` after `ule-standby-clear`, `led=on`, and `led_order` after `ule-led`. Not for a contact. ule-layer.md |
| `ule-led id=0012 state=off` (or `on`) | client to stubd | the LEDs at a plug's keys; answer `ok … queued=1` |
| `ule-target id=0010 temp=190` | client to stubd | its new target, 80 to 280 in steps of 5; answer `ok … queued=1` |
| `ule-target id=0010 mode=off` (or `heat`) | client to stubd | off, or on again with the target from before; `queued=0` if there is nothing to do. §13 |
| `ule-job id=0012 job=7 result=confirmed` (or `failed`, `expired`, `retry`, `replaced`, and `delivered` before a thermostat's `confirmed`) | stubd to client | the end of a job, also of one that `dect-stubd` sent by itself (the time) |
| `ule-gone id=0010` | stubd to client | the device was removed |
| `ule-forget id=0010` | client to stubd | removes a device |

- `id` is the device number in hex, four digits. It stays the same while the
  device is registered, also after it registers again. `device=N` is the place
  in the table, and **changes for the devices behind one that is removed**. So
  the `ule-` commands also take `id=` instead of `device=`, and a program uses
  only that.
- `kind` follows from what the device has reported (`0x40`: plug, `0x11`:
  contact) and is stored, so that it is known right after a start. A device that
  has reported neither has no `kind`.
- `seen` is seconds since its last message that we could read, left out if there
  was none since the start. An unencrypted message of an encrypted device
  does not count.
- A connection that said `ule-watch` gets no `hs` lines any more and may only
  use `ule-watch`, `ule-query`, `ule-switch`, `ule-led` and `ule-target`; all else is answered with
  `not-allowed`. The bridge cannot become one (`busy`).

## 3. What Home Assistant shows

One Home Assistant device per ULE device, by **device discovery** (one message
with all components).

| Device | Component | From | Notes |
|---|---|---|---|
| Energy 200 | switch | `0x40` D1 | not optimistic: shows what the plug reports |
| | sensor, W | `0x23` value 1 / 100 | `device_class` power |
| | sensor, A | value 2 / 10000 | current |
| | sensor, V | value 3 / 1000 | voltage |
| | sensor, kWh | value 4 / 1000 | energy, `total_increasing`; **meaning and unit *assumed***, to be checked over a day against the power |
| | sensor | value 5 / 1000 | power factor |
| | sensor, degrees C | `0x20` / 10 | *assumed* unit |
| | binary sensor, "Standby switch-off" | `0x60` | the plug's own rule, on if it is active; diagnostic, only shown: it can be deleted in LuCI, not here [CR 7590AX/A-0046 §3] |
| | sensor, W, "Standby threshold" | `0x60` / 100 | diagnostic; unknown without an active rule |
| | sensor, s, "Standby delay" | `0x60` | as the threshold |
| | switch, "LED" | `0x51` | the LEDs at its keys, `entity_category` config; not optimistic, and unavailable while their state is unknown [CR 7590AX/A-0047] |
| Control 350 | binary sensor | `0x11` D6, 1 is open | `device_class` door (a setting) |
| | sensor, % | `0x02` D0 | battery, *assumed* |

A plug that was just plugged in reports 0 V first (ule-stub-mails.md §21). A
running plug cannot measure 0 V, so with such a report power, current, voltage and
factor are published as unknown.

Both devices also get "last report", a time, as a diagnostic entity (for the plug
off until someone switches it on in Home Assistant).

A value marked *assumed* is published all the same, but as a diagnostic entity,
until it is confirmed.

**Topics**, with `<base>` made up at the first start (8 random hex digits, kept
in the configuration):

| Topic | Content | Retained |
|---|---|---|
| `opendectcell/<base>/status` | `online`, `offline` (also the last will) | yes |
| `opendectcell/<base>/<id>/state` | all values as one JSON object | yes |
| `opendectcell/<base>/<id>/availability` | `online`, `offline` | yes |
| `opendectcell/<base>/<id>/set` | `ON`, `OFF`, for a socket also `led on`, `led off`, from Home Assistant | must not be |
| `homeassistant/device/odc_<base>_<id>/config` | discovery | no |

No RFPI, IPUI, PMID or serial number goes to the broker, neither as an id nor as
a value.

**Discovery is not retained.** It is sent after each connect and again, after a
random delay of up to 5 s, when Home Assistant announces itself on
`homeassistant/status`. Its documentation recommends that over retaining. States
are retained, so that the values are there at once.

A value that is not known is `null` in the JSON, which Home Assistant shows as
unknown.

## 4. Switching

1. Home Assistant publishes `ON` or `OFF` to `…/set`.
2. `dect-mqtt` sends `ule-switch` to `dect-stubd`, which wakes the plug.
3. The plug switches and reports; the report changes the state in Home
   Assistant. On the bench that took at most 1 s.

**A command must not take effect late.** A heater that comes on ten minutes
after the click is worse than one that does not come on. So:
- a **retained** command is ignored, and the client connects with a clean
  session, so the broker holds no commands back for it. The keepalive is 15 s:
  a dead connection, with what may still lie in it, is given up soon;
- a command is dropped if the base is not ready or the plug has no key; it is
  not queued;
- a job from the control socket is woken again (`0x0300`) after 3 and 7 s if it
  is not confirmed. After 20 s `dect-stubd` drops it in the chip (`0x015E`, P3
  `0x08`, which drops all of the device's jobs) and reports `expired`. Home
  Assistant then still shows the old state. The drop
  holds: a dropped command was not carried out later [CR 7590AX/A-0028];
- a command that the chip gives back is sent again within its 20 s
  (ule-layer.md). `dect-stubd` says `result=retry` then, and a newer command from
  Home Assistant takes its place;
- one job per device at a time: until it ends, `ule-switch` answers `waiting`.
  `dect-mqtt` keeps only the last command and sends it after the `ule-job` line,
  if it is not older than 20 s by then.

**A crossing report:** if a job meets the plug's regular report, that report
still holds the old state [CR 7590AX/A-0027]. After a switch command `dect-stubd`
therefore holds back a report of the other state until the plug reports the
wanted one, the job fails, or 20 s have passed; then what it reported last counts.

Only a plug can be switched (`ule-switch` refuses others). `option switch '0'`
per device makes a plug read-only, for example for a freezer. Its LEDs can still be set.

**The LEDs** have the same topic, with `led on` and `led off`, so that the broker's access lists stay as they are.
They follow the same rules: a retained command is ignored, and one that is older than 20 s is dropped. `dect-stubd`
keeps the order next to a switch command (ule-layer.md), so `dect-mqtt` holds neither back for the other. A value of the
socket that is neither on nor off leaves the switch unavailable; LuCI can set it then.

## 5. Availability

- **The base:** `status`, with the last will. If the box or `dect-mqtt` goes
  away, the broker says `offline`, and all entities become unavailable.
  `dect-mqtt` also says `offline` when it loses `dect-stubd`.
- **The plug** reports every 2 minutes. After **5 minutes** without a message it
  is `offline`.
- **The contact** reports by itself about every 32 minutes, also if nothing changes; a single
  report can be missing [CR 7590AX/A-0040 §1]. (Earlier text here said that it sends nothing.)
  It is `offline` after three times its sleep time and 5 minutes, so 95 minutes with its 30:
  otherwise **one with an empty battery or out of range would look like a closed window.** One
  that has not said its sleep time counts as 30 minutes. A contact not heard since the base or
  `dect-mqtt` started is unknown, not closed, and `offline` too once that time has passed
  (decision 6).

An entity needs both, base and device (`availability_mode: all`).

## 6. Restarts

| What restarts | What happens |
|---|---|
| **The box or `dect-stubd`** | The devices' keys and values are in RAM and gone. The plug located again within seconds on the bench [CR 7590AX/A-0021]; until then it is `offline`. The contact says its whole state at its next change or its next report by itself, so after about 33 minutes at most, unless that report is lost [CR 7590AX/A-0040 §1]; until then its state is published as `None`, which Home Assistant shows as **unknown** (decision 3) |
| **`dect-mqtt`** | connects again, `ule-watch` gives all values |
| **The broker** | `dect-mqtt` tries again after 1 s, doubling to 60 s, for ever; then sends status, discovery and all states anew, also if the broker lost its retained messages |
| **Home Assistant** | announces itself; discovery and states are sent again |
| **The network** | as the broker |
| **The chip or the daemon crashes** | procd restarts `dect-stubd`; after five quick crashes in a row it gives up, as today, and the base stays `offline` |

At boot the clock may not be set yet. A device that asks for the time then gets no
answer, and asks again when it locates the next time.

## 7. Running all the time

Today the ULE options are switched on by hand for each test. New:

- `/etc/config/opendectcell`, `config ule 'ule'`, `option enabled '0'`: with `1`
  the init script passes `ulesend,ulequiet` instead of the board's `ule`. A board
  without `ule=1` in its profile ignores it. The registration
  window stays closed until `/etc/init.d/opendectcell register`.
- With `main.enabled` `1` the base starts at boot, and **the radio transmits all the
  time**, as any DECT base does (decision 4).
- Without a handset line no SIP starts; telephony is not needed.
- `uledump`, `ulekey` and `verbose` stay off: a dump holds keys.
- **The log:** one line per report is about 2000 lines a day per plug. In service
  (`ulequiet`) only changes, errors and commands are logged; `option verbose '1'`
  in the same section logs everything.
- **Flash:** nothing is written regularly. The device file changes only at an
  enrolment.
- **Removing a device:** `ule-forget id=…`
  (the file, then `0x015E` and `0x015F` with P3 `0`), after which `dect-mqtt` clears its
  topics, if it is connected then; otherwise the device is deleted in Home Assistant
  by hand. The first Energy 200, with the fault,
  is removed.

Before this is called finished it runs for several days: memory, reconnects, the
contact over nights, the plug's energy value.

## 8. The broker's credentials

- A file of its own, **`/etc/config/opendectcell-mqtt`**, installed with mode 0600
  and read by root alone, not the shared `/etc/config/opendectcell`. It is in the
  package's conffiles, so a sysupgrade keeps it. It holds host, port, user,
  `tls`, `ca_file`, `heating_from` (§13), `<base>` and the devices' names.
- **An init script of its own**, `/etc/init.d/opendectcell-mqtt`: new settings
  restart `dect-mqtt` only, not the base. It writes what `dect-mqtt` needs to
  `/var/run/opendectcell-mqtt/conf`, mode 0600. Never on a command line, never
  in the log, not in the output of an error.
- **Two processes.** The control socket belongs to root, and it must be opened
  again after a restart of the base. So `dect-mqtt` starts as root, reads its file
  and splits: a small part stays root and does nothing but open the control
  socket and hand it over; the part that talks to the network and reads what comes
  from there runs as the user `opendectcell-mqtt`, made by the package.
- The control socket can also deregister handsets. The root part says `ule-watch`
  before it hands the connection over; from then on that connection can only
  use the `ule-` verbs, without `ule-forget`.
- **A user of its own on the broker**, not the one Home Assistant uses. If the
  broker has access lists: write `opendectcell/<base>/#` and
  `homeassistant/device/#`, read `opendectcell/<base>/+/set` and
  `homeassistant/status`.
- **Without TLS the password and all values cross the network in clear.** That is
  tolerable only in one's own LAN; over anything else TLS is a must (decision 2).
  With TLS the broker's certificate is always checked; there is no switch to
  turn that off.
- **With TLS, `host` must be the name in the certificate**, not an address or a
  local name that the certificate does not hold. If the box cannot resolve that
  name, it gets an entry of its own (`/etc/config/dhcp`, `config domain`, name
  and LAN address), so the connection stays in the LAN and the check still
  works. For a certificate of one's own authority: `ca_file`; for a public one
  the package `ca-bundle`. To be tried in step 2 of section 11.
- **A local name as `host` can fail after a restart of the box.** Its DNS server
  knows names from DHCP only once the device has renewed its lease, which can take
  hours; until then the log says `Lookup error` [CR 7590AX/A-0029 §4].
  `dect-mqtt` goes on trying. Use the broker's address, or a static lease with
  `option dns '1'` (`/etc/config/dhcp`, `config host`; LuCI: Network > DHCP and
  DNS > Static Leases, "Forward/reverse DNS").
- Address, port, user and password have no default. While one is missing,
  `dect-mqtt` does not start and the log says which. A broker without a password
  works: then user and password both stay empty.
- A socket can switch itself off by a rule stored in it, for example after 30 min of
  low power [CR 7590AX/A-0030 §3]. Home Assistant then shows "off" with no command
  from it. That is no fault here; `ule-query what=standby` shows the rule.
- Whoever may write to the broker may switch the plug. This cannot be solved here.
- [privacy-and-data.md](privacy-and-data.md) gets the new files and says that
  window and power data leave the box.

## 9. Packages in the image

| Package | For | Size (apk) |
|---|---|---|
| `opendectcell-mqtt` (new) | `dect-mqtt`, its init script and configuration | small |
| `libmosquitto-ssl` | MQTT, with and without TLS | 40 KB |
| `libcares` | needed by it | 98 KB |
| `ca-bundle` | only for a broker with a public certificate | not checked |

**`libmosquitto-ssl` in any case:** it also connects without TLS, so TLS stays a
setting and needs no other image. `libopenssl`, which it needs, is in the 7590 AX
image already; the variant without SSL would save about 7 KB, and the two exclude
each other. Both build in the image's tree without errors (2.0.23, told by the
image side, 2026-12-22); nothing of it has run on the box.

Not needed: the broker `mosquitto`, `mosquitto-client`. For the first test
`mosquitto-client` on another computer is enough.

This stage changes more than `dect-stubd`: the init script, the package's
Makefile and a new package. So it needs a **full image**.

**Switching it on**, after the tests: `config ule`, `enabled '1'` and `config
opendectcell 'main'`, `enabled '1'` in `/etc/config/opendectcell`; then host, user,
password and `enabled '1'` in `/etc/config/opendectcell-mqtt`.

## 10. Decisions (maintainer, 2026-12-22)

| | Question | Decision |
|---|---|---|
| 1 | Which broker? | the existing one, at a fixed LAN address; the address is set on the box only |
| 2 | TLS to the broker? | without at first; a setting, to be changed later without a new image |
| 3 | The contact after a restart of the base | "unknown" until it reports. The last state may be wrong, and a window shown as closed that is open is the worse mistake |
| 4 | The base runs, and transmits, all the time from boot | wanted in principle. Delivered with `enabled '0'`; switched on only after the tests and with the maintainer's own yes |
| 5 | Names, window or door | names in the configuration; the contact is on a door: `device_class` door |
| 6 | A contact that is silent for long | `offline`, by the rule of the thermostat [CR 7590AX/A-0040 §5] |

## 11. Order of work

Each step is of use alone and has its own test:

1. **Built.** `dect-stubd`: decode the readings, last values, `ule-watch`, `ule-job`, retries
   and expiry, `ule-forget`. Unit tests and golden traces; on the bench by exchanging
   `dect-stubd` alone.
2. **Built.** `dect-mqtt` against a broker on a computer; no radio needed, a fake
   `dect-stubd` plays the reports: `make check-mqtt` (needs `mosquitto` and
   libmosquitto; `make check` tests the translation without either).
3. **Built.** The package, the init script, the configuration. Full image.
4. **Passed** (2026-12-22, [CR 7590AX/A-0029]). Bench card with Home Assistant:
   values, switching, every restart of section 6.
5. A run of several days, then `ule` and MQTT switched on for good.
6. **Built.** The page in LuCI, section 12. Not yet run on a box.

7. **Built.** The Thermo 301, section 13. A target from Home Assistant and one from LuCI were
   taken [CR 7590AX/A-0037]; the rest of its bench card is open.

## 12. The page in LuCI

Wanted by the maintainer (2026-12-22) as the step after step 4.

**A tab "Smart home" in Network > DECT** (`luci-app-opendectcell`), not an app of its
own: the registration window and the base's switch are there already. It appears on
boards with `ule=1` in their profile, its MQTT half only with the package
`opendectcell-mqtt`, as the Phonebook tab does for its package. Other boxes see no
change.

- **ULE on and off** (`config ule`). Switching it on asks first: the base then
  transmits all the time. A yes also ticks "Enable the DECT base", without which
  it does nothing.
- **Devices**: number, kind, state, readings, last report, refreshed every 3 s. With
  the MQTT package also the name and a contact's class (door, window, garage door,
  other), in a dialog; stored as `config device`.
- **Register a device**: opens the registration window. No PIN: the devices have no
  keypad (ule-layer.md).
- **Remove** asks first, names the device, and says that its key is deleted for
  good. It sends `ule-forget id=…`, never the place in the list, which can have
  changed meanwhile.
- **MQTT**: on and off, broker, port, user, TLS, CA file, password, and whether
  `dect-mqtt` is connected or why not.

**The password is written, never read.** A masked field is not enough: LuCI would
still load the value into the browser.
- It has a file of its own, `/etc/opendectcell-mqtt.password`, mode 0600, kept by a
  sysupgrade. The page's rights (rpcd ACL) allow to write it and to see its size, not
  to read it. The page says "set" or "not set".
- It is set in a dialog and counts at once, not with Save & Apply. It never is an
  argument of a command, as those show up in process lists.
- A password in `/etc/config/opendectcell-mqtt` is moved to the file whenever the
  service starts, also while MQTT is off. So it can still be typed in there.
- `/var/run/opendectcell-mqtt/conf` holds it too; the page may not read that.

**Where the page gets its data**
- `state.json` gets an object `ule` with the devices, once a second as for the
  handsets, only while the ULE service runs: `--ctl` always waits a second, too slow
  for a list that refreshes. No identity and no key in it.
- `dect-mqtt` writes `/var/run/opendectcell-mqtt/status`: connected, since when,
  whether `dect-stubd` is there, and the last error. Times are kept on the box's
  running clock and turned into a date only when they are sent. Until NTP has set
  the clock there is no date at all: after a start it shows an old but plausible
  time [CR 7590AX/A-0030 §1]. Once it is set, or moved, `last_report` is sent again
  with the right date. It opens the file before it
  drops root. The page trusts it only while the service runs.

## 13. The radiator controller (Thermo 301)

Wanted by the maintainer (2026-12-22). What the device does: ule-layer.md, "The radiator
controller". It sleeps about 16 minutes between two reports, so a new target needs that long at
most as a rule. The 3 to 5 minutes seen on the bench came from missing start records
[CR 7590AX/A-0037]. `dect-stubd` gives up after 31.

**A target that waits must not look like one that is set.** `dect-stubd` keeps the order, not
`dect-mqtt` or the page, so that all see the same, whoever gave it:

| `order` | Means | `wanted` |
|---|---|---|
| (left out) | none since the start | |
| `waiting` | the device has not fetched it yet | the target, or `off` |
| `delivered` | fetched, not yet reported back | the target, or `off` |
| `taken` | the device reported it | |
| `failed` | it reported another one, or nothing | |
| `expired` | not fetched in twice its sleep time and 1 minute | |
| `replaced` | its wheel was turned later | |

A restart of `dect-stubd` forgets an order that waits; `order` is then left out.

**Home Assistant**, one device as the others:

| Component | From | Notes |
|---|---|---|
| climate | `temp`, `target` | heating, 8 to 28 °C in steps of 0.5; **shows the target the device has**, not the one that waits (not optimistic) |
| sensor, degrees C | `temp` | room temperature |
| sensor, degrees C, "Requested target" | `wanted` | unknown if none waits |
| sensor, "Requested setting" | `wanted` | `none`, `temperature`, or `off`: that "off" waits is seen here, as "Requested target" is then unknown |
| sensor, "Target request" | `order` | `none` or one of the above |
| sensor, "Heating setting" | `target` | `temperature`, `off`, `always on` |
| the climate's `hvac_action` | `valve`, `target` | `heating` from the valve position set as `heating_from`, `idle` below it, `off` if the device is off, unknown while the position is |
| sensor, %, "Valve position" | `valve` | 0 is closed. *Assumed* to be percent; unknown until the device has adapted to the valve and moved it. If it stays unknown although it should heat, repeat the adaptation at the device |
| sensor, "Valve status" | `fault` | diagnostic: `ok`, `cannot adapt`, `valve travel too short`, `valve does not move`, `preparing for mounting`, `ready for mounting`, `adapting`, `other` |
| sensor, % | `battery` | diagnostic |
| binary sensor | `low` | battery low, diagnostic |
| binary sensor | `lock` | keys locked, diagnostic |
| sensors, degrees C, "Economy temperature", "Comfort temperature" | `economy`, `comfort` | diagnostic, only shown |
| sensor, "Open window sensitivity" | `window` | diagnostic, a number without a unit |
| sensor, min, "Open window duration" | `window_min` | diagnostic; minutes are *assumed* |
| the device's software version | `firmware` | no entity; the description is sent again when it becomes known |
| last report | `seen` | diagnostic |

- The device "off" is shown as mode `off`, "always on" as `heat` without a target. The shown mode is
  the one the device reported, never one that waits, so it may change 16 minutes after the command.
- **Mode `off`** switches the device off, **mode `heat`** on again with the target from before
  (ule-layer.md, "Off, and on again") [CR 7590AX/A-0045]. `heat` for a device that is not off does nothing, so
  an automation may send it along with a target, in any order. "Always on" cannot be set.
- `…/set` takes a number, 8 to 28 in steps of 0.5, or `off` or `heat`; the climate's
  `mode_command_topic` is the same topic, so that the commands stay in order and the broker's access lists
  as they are. A retained one is ignored, as for the sockets. Anything else is ignored and logged.
- Several commands within a second: the last one counts. Only `heat` never takes the place of a target.
- Home Assistant's actions `turn_on` and `turn_off` are not offered; `set_hvac_mode` is.
- The 20 s rule of §4 only counts until `dect-stubd` has taken the order. After that it may
  arrive minutes later: that is what a radiator controller needs, and it cannot overtake a
  newer one or a later turn of the wheel.
- **Availability** follows its own sleep time: offline after three times that and 5 minutes, so
  50 minutes, not after a socket's 5. After a restart of the base it is offline until its
  first report.
- `option switch '0'` for the device: shown, not to be set.
- **"Heating" means that the valve is open far enough** at the last report [CR 7590AX/A-0039 §4], not
  that the radiator is warm: whether the boiler runs is not known here. It is as old as the last
  report, up to 16 minutes.
- **From which position on** is a setting, one for all radiator controllers: `option heating_from` in
  `config mqtt`, a whole number from 1 to 100, 5 if it is missing. After a target was lowered a valve
  stayed above 0, at 2 at first, for about six hours while the room cooled down; with "anything above 0" that was shown
  as heating all the time [CR 7590AX/A-0041 §1]. Where water really starts to flow is not measured
  and probably depends on the radiator's valve, hence a setting. Another value than 1 to 100 does
  not keep the service from starting: the init script logs it and takes 5. The position itself is
  always shown as reported.
- The contacts' descriptions and all existing topics and `unique_id` stay as they are; the sockets
  get the three standby values of §3 in addition.

**LuCI:** Network > DECT, Smart home shows target, room temperature, battery, locked keys, and
under the target "waits for the radiator controller" with the wanted value while an order is
open, or that the last one failed. Beside the target stands the valve, "valve closed" or "valve
57 % open", and nothing while it is unknown; a `fault` other than 0 is a sentence under it. "Details" under the
device's name shows economy and comfort temperature, the open-window detection and the firmware, so
that the list stays short; it only shows. "Set…" opens a dialog with "off" and the 41 values, and with "on
again, as before" if the device is off or is to be. `needs_start` is
shown as a sentence; nothing is offered to press, as step 2 by hand could undo a key lock.
Status > DECT shows the same without the button. The page's rights allow `ule-target` with a number,
`mode=off` or `mode=heat`, and nothing else.
