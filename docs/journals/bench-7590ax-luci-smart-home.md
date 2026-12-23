# Bench card: the Smart home tab in LuCI

Step 6 of [home-assistant.md](../home-assistant.md) §11, on the box, in a browser. So
far the page has only run in a stand-in for LuCI, never in LuCI itself.

**The maintainer runs L.2 to L.5** or agrees to each: L.2 switches the radio on, L.4
types a password, L.5 deletes a device's key. No name, address or password goes into
the results or a screenshot.

## Before

- An image with this branch and `luci-app-opendectcell`, `opendectcell-mqtt`.
- Save a copy of `/etc/opendectcell/ule/devices`, on the box only: L.5 removes a device.

## L.1: the upgrade, nothing pressed yet

```
ls -l /etc/opendectcell-mqtt.password /var/run/opendectcell-mqtt/status   # the first -rw-------
grep -c "option password" /etc/config/opendectcell-mqtt                    # 0
logread | grep "the password is now in"
```

- The password typed in for the last test has moved, and MQTT is connected as before.
- Do the last command and the page show no password? Search the browser's network
  view for it too.

## L.2: the tab

Network > DECT > Smart home.

- Both devices with state, readings and "last report"; it counts on by itself.
- *Connection*: connected since the right time.
- The other tabs are as before; *Status > DECT* works.
- With ULE off: tick *Use smart home devices*. The question comes; *Cancel* unticks it
  again; *Yes* also ticks *Enable the DECT base*.

## L.3: a name and a class

*Edit* both devices, *Save & Apply*. Pass: the names are in the table; Home Assistant
has them (unless it was renamed there); only the needed services restart.

## L.4: the password

1. *Change…*, a **wrong** one: *Not connected* with the reason within about 1 minute.
2. *Change…*, the right one: connected again.
3. *Remove*: *not set*. Then set it again. (An empty write through LuCI is untested.)
4. `ls -l /etc/opendectcell-mqtt.password` is still `-rw-------`; `logread` holds no
   password.

## L.5: remove and register

1. *Remove* the contact, read the question, *Cancel*: nothing happens.
2. *Remove* it for real: gone from the table and from Home Assistant.
3. *Register a device*, start the registration at the contact: it comes back as a new
   device.

## L.6: temperature

Pull the socket for a minute and put it back. Over 20 minutes the temperature changes
or is confirmed about every 5 to 7 minutes, without anything pressed.

## L.7: after A-0030

- Status > DECT lists both devices with names and values.
- After a restart of the box *Connection* names no time until NTP has set the clock,
  then the right one; `last_report` in Home Assistant likewise.
- What the socket has stored, one after the other, only with the maintainer's
  agreement (it transmits, it sets nothing):

```
for w in standby countdown schedules default lock; do
	dect-stubd --ctl "ule-query id=0012 what=$w"; sleep 5
done
logread | grep "record 0x"
```

## L.8: the socket's own standby rule

- A few seconds after the socket's first report, Smart home shows *switches itself off
  after 30 min below 2 W* under its state [CR 7590AX/A-0031], before that *not known
  yet*. Status > DECT shows it too.
- The log has one query for the standby rule after a start, and none in the hour after
  its answer.

## L.9: delete a socket's standby rule

New after `4939a22`; needs `dect-stubd`, `ule.js` and the page's rights file. **It changes what the socket has
stored, and nothing here can set it again.** Only the socket of [CR 7590AX/A-0046 §1], never the one whose rule is
wanted. Note `0x60` of all sockets before (`ule-query id=N what=standby`).

1. Before anything is pressed: that socket shows *holds an incomplete rule: 5 W, 0 s*, the others as before.
   Restart `dect-stubd`, wait 10 minutes: no line `clear its standby rule` in the log.
2. *Delete rule…*: the question names 5 W and 0 s. *Cancel*: nothing is sent.
3. *Delete rule…* and *Delete*: within a minute *The rule was deleted*, then *does not switch itself off*. The log
   has `delivered`, then record `0x0060` all 0 but `14`, `05`, `0f`. Is there an answer before our query, too?
4. Switch it on with the lamp: does it stay on for 10 minutes? If not, the entry was not the reason.
5. `0x60` of the other sockets is unchanged.
6. With an unplugged socket that holds an entry: *not reached* after 20 s; plugged in again nothing is deleted.

## L.10: the LEDs of a socket

New after `d3d7874`, nothing of `0x51` has been seen at a device yet [CR 7590AX/A-0047]. Needs `dect-stubd`,
`dect-mqtt`, `ule.js` and the page's rights file. It can be undone at any time. First with one socket whose load may
be switched. Steps 1 to 5 are the important ones.

1. After the start, nothing pressed: the log has a query for the standby rule, then one for the LEDs, at each socket,
   and `record 0x0051, 5 bytes: …`. **Send the raw bytes of all sockets.** No line `LED on` or `LED off` as a command.
   *LED on* (or off) stands under the state and matches the socket.
2. *LED off*: goes dark within a few seconds, the page follows. The load does not change. Then *LED on*.
3. Which LEDs are they, and do they stay dark after the key at the socket was pressed and the load switched?
4. In Home Assistant the device has a switch "LED" under Configuration. Off and on; the page shows the same.
5. In Home Assistant the LED and right after it the load, then the other way round: both are done.
6. The socket unplugged: *LED off* says *not reached* after 20 s. Plugged in again nothing is sent later, and the
   page shows what the socket reports. **Did the setting survive the power cut?**
7. "LED" of a device that is not known yet is unavailable in Home Assistant, not "off".
8. A retained `led off` on its `…/set` (then remove it again) changes nothing; `dect-mqtt` logs *ignored*.
9. A socket with `option switch '0'`: the load has no switch, "LED" works.
10. `dect-stubd --ctl "ule-led id=… state=off"` with the number of a contact and of a radiator controller: `no-switch`.

## Send back

Pass or fail per step, the browser's console errors, and what reads badly or is
missing on the page.
