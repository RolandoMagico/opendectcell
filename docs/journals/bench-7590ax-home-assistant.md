# Bench card: ULE devices in Home Assistant

Steps 2 and 3 of [home-assistant.md](../home-assistant.md) §11, on the box with the
maintainer's broker and Home Assistant. **The radio transmits and a mains socket
switches**: run only with the maintainer's agreement for this card.

No name, address, user or password of the maintainer's network goes into the
results. **Only the maintainer types in the broker's settings** (H.2).

## Before

- A full image with this branch and the packages `opendectcell-mqtt` and
  `libmosquitto-ssl` (brings `libcares`). Both services are off after the update.
- `make check` and `make check-mqtt` passed on the build machine.
- The device file is `DUL3` already; the new program reads it.
- The Energy 200 (`0012`) with a lamp, no heater, fridge or computer. The Control 350
  (`0011`).
- On the broker a user of its own for the box.

## H.1: the base

```
ls -l /usr/sbin/dect-mqtt /etc/config/opendectcell-mqtt     # the latter -rw-------
grep opendectcell-mqtt /etc/passwd
uci set opendectcell.ule=ule; uci set opendectcell.ule.enabled=1
uci set opendectcell.main.options=''; uci set opendectcell.main.enabled=1
uci commit opendectcell
/etc/init.d/opendectcell restart; sleep 20
dect-stubd --ctl 'ule-watch'
```

Pass: both devices are listed, with their `kind`.

## H.2: the broker (the maintainer)

In an editor, so that the password is in no shell history: `vi
/etc/config/opendectcell-mqtt`. Set `host`, `username`, `option password '…'`, `enabled '1'`, and
the two devices with names; the contact with `class 'door'`. Then:

```
ls -l /etc/config/opendectcell-mqtt
/etc/init.d/opendectcell-mqtt restart; sleep 5
logread | grep "mqtt:" | tail
```

- Pass: `connected to the broker`, `dect-stubd is there`.
- `no connection to the broker: …` names the reason; it says so once and goes on
  trying.
- `ps w | grep dect-mqtt`: two processes, one as `opendectcell-mqtt`, no password in
  either line. `logread | grep mqtt` shows none either.

## H.3: values

- Home Assistant shows two new devices, without any configuration there.
- Before its first message the contact is **unknown**, the plug unavailable or, once
  it has located and reported, available.
- Open and close the door: the change within about 1 s; after a rest of some minutes
  a little longer.
- Power, voltage and current agree with `ule-watch` and are plausible.

## H.4: switching

Off and on from Home Assistant, three times.

- Pass: the lamp follows within about 1 s and the switch in Home Assistant stays where
  it was put.
- Off, on, off quickly one after the other: the lamp ends **off**, and so does the switch.
  `dect-stubd` logs a job given back as `not delivered (status 0x04)`; the next job
  follows after 1 s, if no newer command came [CR 7590AX/A-0029]. Repeat the quick
  sequence ten times; note how often that happened and whether the end was right.
- Temperature: pull the plug for a minute and put it back. After it has located and
  reported, `a query for the temperature sent` follows once within some seconds.
  Note the answer, and whether `temp=` is in the regular reports from then on.
- Pull the plug, switch in Home Assistant at once, wait 30 s, put it back: the command
  is **not** carried out. After 5 minutes unplugged it is unavailable.

## H.5: restarts, one after the other

| Restart | Pass |
|---|---|
| `/etc/init.d/opendectcell restart` | all unavailable, then back; the door unknown until it is moved; no switching |
| `/etc/init.d/opendectcell-mqtt restart` | back within seconds, with all values; the base goes on |
| Home Assistant | back with all values within about 10 s of its start |
| the broker | back within about 1 minute |
| the box, with the maintainer's agreement | both services come up by themselves |

## H.6: end

The maintainer decides here whether both stay on (step 5, several days; note
`free` and the size of `dect-mqtt` and `dect-stubd` in `ps w` at the start). Otherwise:

```
uci set opendectcell-mqtt.mqtt.enabled=0; uci commit opendectcell-mqtt
/etc/init.d/opendectcell-mqtt restart
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

Pass: `parked` exists, no `RADIO MAY STILL TRANSMIT`.

## Send back

- The `mqtt:` and `ule:` lines, without addresses, names and identities;
- per step pass or fail, with times for H.4 and H.5;
- what looks odd in Home Assistant (units, names, unknown values).
