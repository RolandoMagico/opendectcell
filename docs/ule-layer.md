# ULE layer: design

How openDECTcell is to serve ULE devices (DECT ULE, ETSI TS 102 939): the
FRITZ!Smart Energy 200, Thermo 301 and Control 350 first. The facts at the
chip's mail level are in [ule-stub-mails.md](ule-stub-mails.md)
[CR 7590AX/A-0013, A-0014]; this page says where the code goes and in which
steps it comes.

## Decision

**A layer of its own in `dect-stubd`, on top of `libopendectcell`, not inside
it** (maintainer, 2026-12-21). Under AGENTS.md §1b.3 the library changes only
by its owner. (Exception, the maintainer's decision of the same day: DSAA2
and the ULE registration go into the library, off by default; see U4.) It is shared by every box and by the controller, and it holds
the standard. The FRITZ!Smart payload is a vendor format; under AGENTS.md §1a
it belongs in a device profile, not in the general library.

So:

| Piece | Where |
|---|---|
| ULE primitives (encode, decode) and the payload records | `src/stubd/ule_mail.[ch]`: no I/O, no `struct stubd`, tested on its own (`tests/test_ule.c`), like `ssc_align.[ch]` |
| What the daemon does with them (log, later the device table, the store, the queue) | `dect-stubd`, behind the `-a ule` option |
| Switching it on | the board key `ule=1`, which the init script turns into `-a ule` |
| What the FRITZ!Smart records mean | the device profile `src/stubd/ule_fritz.[ch]`; the mail layer only splits records and names the types |
| Registration, authentication | the library: `dect_dsaa2.[ch]`, `dect_mm`, `dect_base`, switched on by the host (U4) |
| The devices' store, `0x015F` | `src/stubd/ule_store.[ch]` and `dect-stubd`, behind `-a ulereg` |

**Off by default.** Without `-a ule` the daemon behaves as before on every box
(AGENTS.md §1b). Nothing ULE-specific is sent until a step below says so.

## Steps

**U1: listen (no radio change, nothing sent).** With `-a ule` the daemon:
- logs the ULE figures of every `0xF602` (queue size, the two TPUI ranges);
- decodes and logs every `0x0152`, `0x015D` and `0x015A` from the chip;
- splits a `0x0152` payload into records (length, type and its name, data).

The encoders for `0x015F`, `0x015C`, `0x015E` and `0x0300` come with tests
but are not called yet.

**U2: watch a device register (radio on, the maintainer's agreement).** The
base opens registration with `-a ule`, and one device (the Energy 200 first:
mains-powered, never asleep) tries to enrol. Already in the library's log
(`reg: it proposed DSAA` or `DSAA2`) is:
- which algorithm the device asks for: the open DSAA/DSAA2 question of
  A-0014;
- how far the library's GAP registration gets with it.

This decides U3 or U4.

**U3, if the devices accept DSAA:** the library registers them as it
registers a handset. The layer:
- tells a ULE record from a handset's (by the PMID that `0x0152` carries, or
  the registration's terminal capability, whichever the bench shows);
- enters the PMID with `0x015F` after the registration and after each start;
- sends `0x0208` with the PMID, if the chip needs it;
- removes a device with `0x015E` and `0x015F`.

Its store sits next to the handset stores. Short data goes both ways
(`0x015C`, `0x015D`, `0x0152`), with the queue limit from `0xF602`. A sleeping
device gets paged with `0x0300`.

**U4, if they need DSAA2:** DSAA2 (AES-based authentication) and ULE's CCM
encryption with the DLC counters are standards work (EN 300 175-7, TS 102
939-1). The authentication runs inside the library's mobility management,
which the layer cannot replace from outside. The maintainer decided on
2026-12-21, on the evidence of U2, that it is built here, in the library; the
design is the section "U4 design" below. The FRITZ!Smart devices encrypt with
CCM too, against what this page said before [CR 7590AX/A-0019 §A]; that part
is in the layer, not in the library ("The data's encryption" below).

**U5: the devices themselves.** A device profile for manufacturer code
`0x0B74` gives the records their meaning: switch state and meter readings,
temperatures and set-points, button presses. It is confirmed field by field
on the bench (A-0014 §6). The data reaches the user through the control
socket and `state.json`, so LuCI or a home-automation bridge can use it.

## U2 result (observed 2026-12-21 [CR 7590AX/A-0015])

The FRITZ!Smart Energy 200, freed from its stock box, tried twice in one
window. Each time:
- the C-plane came up, and the library began a handset enrolment;
- **`reg: it proposed DSAA2 with the authentication code 8`**;
- the base rejected the registration;
- no ULE mail followed (`0x0152`, `0x015D`, `0x015A` none); no store file was
  written.

The chip's `0xF602` read **queue 20, vendor TPUI `0x0010` +390, ETSI TPUI
`0x0196` +40**, secure 1, state `0x02`, then `0x01`. The park at the end was
confirmed.

What follows:
- **U4, not U3.** The device asks for DSAA2. The library answers every
  enrolment with a DSAA key allocation and checks RES1 by DSAA, so the
  device's answer cannot match. TS 102 939-1 makes DSAA2 the ULE algorithm,
  so it is needed in any case.
- **A second, independent cause is possible:** the PIN. The base checks
  against its own random registration PIN; a device without a keypad cannot
  know it. Which authentication code the stock base uses for such devices is
  asked of the clean room (Q-0013). The log does not show which of the two
  failed: it has no reject reason or RES length.
- So the next steps are DSAA2 in the library's key allocation and
  authentication, and the device's code.

**After A-0016** ([ule-stub-mails.md](ule-stub-mails.md) §11-14): both
causes hold.
- The stock base computes DSAA2 itself, with AES-128.
- For a `0x0B74` device it uses the fixed **AC `00 00 00 00`**; our base used
  its random PIN.

U4 therefore needs, in the library's mobility management:
- DSAA2 key allocation and authentication (16-byte RS, AES, the AUTH-TYPE
  `0x48` check, AUTHENTICATION-REPLY with RS′);
- the AC chosen from the manufacturer code in ACCESS-RIGHTS-REQUEST;
- an ACCESS-RIGHTS-ACCEPT without terminal capabilities, with element `0x78`
  `0B 74 01`.

Then the layer does its part: the ULE record with its 16-byte UAK, the TPUI
at the location registration, `0x015F` after it, and the restore after each
start.

## U4 design

**Switched off, nothing changes.** The library's ULE enrolment runs only if
the host fills `dect_base_cfg.ule`; `dect-stubd` does so only with
`-a ulereg`. No board profile sets that option yet. The controller, which
vendors the library, sees two larger structs (API 161) and the same bytes on
the air.

**The library holds the mechanism, the host the vendor's values** (AGENTS.md
§1a). The host passes the manufacturer code, up to two authentication codes
and the contents of element `0x78`; `libopendectcell` contains none of them.

**Which request takes the ULE path** (`dect_mm`). All of:
- ULE enrolment is on and the registration window is open;
- AUTH-TYPE proposes an authentication code (`02 4x` or `01 4x`);
- ESCAPE-TO-PROPRIETARY or IWU-TO-IWU has discriminator `0x81` and the
  configured manufacturer code;
- with DSAA (`01`) ESCAPE-TO-PROPRIETARY also holds the sub-element the host
  names (`cfg.ule.mark`, `05` for these devices), as the stock base asks for
  [CR 7590AX/A-0021 §C].

Any other request goes the handset's way as before. That includes a handset
of the same manufacturer, which proposes DSAA without that sub-element
(*assumed*; if one carries it, the stock base would take it for a ULE device
too). The stock base also grants
access without key allocation to a device that proposes a UAK
[CR 7590AX/A-0016 §2]; we do not.

**The exchange** is the one in ule-stub-mails.md §12, with reject causes
`0x12`, `0x13`, `0x60` and `0x10`. After each AUTHENTICATION-REJECT comes
ACCESS-RIGHTS-REJECT with cause `0x10`, as the stock base does
[CR 7590AX/A-0017 §5]. Both authentication codes are tried against the
device's RES. The device's vendor data says which applies (ule-stub-mails.md
§15), but trying both needs no vendor format in the library.

**DSAA devices** (the Control 350) run a handset's exchange with the fixed
code in place of the PIN. The store keeps the algorithm: it decides how the
device authenticates later and how its data is read. Their data is taken as
unencrypted records without a packet header, as the stock host does; if the
40 bytes hold no record, the log shows them whole.

**The code is fixed and public, so it protects nothing.** Whoever is in range
while the window is open can enrol a device of this kind, or listen to an
enrolment and compute its UAK. It is the same with the stock base. What limits
it is the window: closed by default, opened by the user.

**A ULE device is no handset.** It takes no handset record, no chip slot
(`0x020A`), and no identity on the link. `dect_base` hands its record
(identity, UAK) to the host through `ops->ule_registered()` before
ACCESS-RIGHTS-ACCEPT goes out. If the host cannot store it, the device gets
ACCESS-RIGHTS-REJECT.

**The link is held** for 10.5 s after ACCESS-RIGHTS-ACCEPT, so that the device
can locate on it; then `dect_base` releases it with `0x0202`, unless a
procedure still runs, and then once that has ended [CR 7590AX/A-0018 §A]. The
stock base keeps the link in that last case; when it clears it then is not
known. After a reject the link is released as soon as the device acknowledged
it. That `0x0202` is the mail for it is what we know from handsets [CR A-0127].

**The PMID is ours** [CR 7590AX/A-0017 §1]. Each device has a number from the
vendor range of `0xF602`; its TPUI and PMID are `00` and that number. When the
device locates, on the main link or a side link, `dect_mm` asks the host
(`ops->ule_find()`) and answers LOCATE-ACCEPT with that TPUI. After the
answer is on its way `ops->ule_located()` lets the host send `0x015F`.

**A device proves its UAK each time it locates** [CR 7590AX/A-0019 §C]:
`dect_mm` sends AUTHENTICATION-REQUEST with DSAA2 and answers LOCATE-ACCEPT
only after the right RES. A wrong one, a reject or 10 s of silence gets
LOCATE-REJECT with cause `0x10`, as at the stock base [CR 7590AX/A-0020 §4];
we never deregister a device for it. A repeated LOCATE-REQUEST meanwhile is
ignored, as a handset's, where the stock base rejects it. The key of the device's data comes out of this step and
goes to the host with `ops->ule_located()`. We always send the 3-byte
AUTH-TYPE `02 18 18`, not the variant with an index. We do not send `0x0208`:
it is *assumed* to be the key of the link's own cipher, which we do not start,
and data arrives without it [CR 7590AX/A-0020 §3]. To be looked at again if
sending does not work.

**The data's encryption** is `src/stubd/ule_sec.[ch]`: packets, reassembly,
AES-128-CCM, the receive counter (ule-stub-mails.md §16). It is the layer's
part, not the library's; it borrows the library's AES. Each message with a
right MIC is logged as its records.
- The counter only goes forwards, and only after a right MIC. So a recorded
  packet played back is dropped, where the stock host moves back to the
  nearest counter.
- Key and counters are kept in RAM only. After a restart of the daemon the
  device has to locate before its data can be read; the Energy 200 did so by
  itself within seconds.
- After wrong MICs we only log. The stock host resets the device with `0x015E`,
  P3 = `0x20` [CR 7590AX/A-0020 §6]. No wrong MIC has been seen on the Energy
  200, so there was no occasion for it yet; to be built with U5.
- Sending is not built yet (U5).

**`-a ulekey`** is a bench option: when a device locates, it sends `0x0208` with
the first 8 bytes of the key. Only for the case that a DSAA device's data does
not come without it.

**`-a uledump=PATH`** is a bench aid: it appends the keys, what they were
derived from, every raw packet, and every MM message both ways to a file (mode 0600), so that a wrong
MIC can be examined without another run on the radio. The file holds keys: it
is deleted after the test and not handed on.

**The vendor element in LOCATE-ACCEPT** carries two values of the stock base's
configuration that we do not have. We send `81 0B 74 03 04 00 80 00 00`, the
form of a base without a valid version (*assumed* to be harmless).

(The first version of U4 took the PMID from the tag of the link's segments
and sent `0x015F` before the accept. A-0017 showed both wrong; it never ran on
a box.)

**The store** is `/etc/opendectcell/ule/devices`, mode 0600, written to a
temporary file and renamed. It is not `/etc/opendectcell-sub.*`: the init
script passes every file of that name to the daemon as a handset. After each
start the daemon sends `0x015F` for every stored device.

**State (2026-12-22):** on the radio, the Energy 200 registers, locates, proves
its key, and its data is decrypted, every MIC right
([bench-7590ax-ule-u4.md](journals/bench-7590ax-ule-u4.md),
[bench-7590ax-ule-data.md](journals/bench-7590ax-ule-data.md)
[CR 7590AX/A-0019, A-0021]). The Control 350 registers with
DSAA, locates, and reports open and closed; its data is not encrypted and
comes without `0x0208`
([bench-7590ax-ule-control350.md](journals/bench-7590ax-ule-control350.md)
[CR 7590AX/A-0023]). What is sent to
the devices is in the next section. Open: the Control 350 over a rest of hours;
the Thermo 301.

## Sending to the devices (U5, first part: the time)

**Decision** (maintainer, 2026-12-22): sending is built, the answer to the
Control 350's question for the time first; queries and switching follow.

**Its own switch.** `-a ulesend` (includes `ulereg`) lets the daemon send
data to ULE devices. Without it, nothing goes out, as before. No board profile
sets it.

**What the records mean** is the device profile, `src/stubd/ule_fritz.[ch]`:
no I/O and no daemon state, tested by `tests/test_ule.c`. The enrolment values
still in `stubd_host.c` move there later.

**The time** (ule-stub-mails.md §19 [CR 7590AX/A-0022 §1]). A record `0x0003`
with D0 not `0` is a question and holds the device's clock. We answer in local
time if:
- our clock may be trusted, by the rule the handsets' time uses
  (`-a timesync`, `clock_now()`);
- the device's clock is more than 120 s off, or no valid date.

The numbers are plain binary, and our clock is taken 30 s ahead, so that the
minute is rounded, as at the stock base [CR 7590AX/A-0024 §1]. The device shows
whether that is right only if it asks again; the Control 350 did not.

**One job at a time per device** (`0x015C`):
- The job ids run per device, from 1. `0x015D` names the job and the PMID; the
  log says `confirmed` for status `0`, else `not delivered` with the status
  [CR 7590AX/A-0024 §2]. With bit 3 the chip has discarded all of the
  device's jobs, so none counts as open any more.
- While a job waits, no second one goes to that device. After 15 s without
  `0x015D` the log says so and the device may get a new job. The old one
  still counts as open, because it may still lie in the chip.
- Open jobs of all devices stay two below the queue size of `0xF602`, as at
  the stock host.
- No paging. The Control 350 asks while it is awake, and stays so for about
  10 s [CR 7590AX/A-0023].

**Risk:** a job that the chip still holds when the device falls asleep would
bring an old time later. A single job cannot be taken back, only all of a
device (`0x015E` with P3 `0x08`), and the stock base does that before it sends
again [CR 7590AX/A-0024 §3]. We do neither yet: no `0x015E`, no second try.
The device asks again by itself. What to build is decided after the bench has
shown which statuses really come.

**State (2026-12-22):** on the radio, the Control 350 got its answers, both
confirmed with status `0x00` within a second, and asks no more
([bench-7590ax-ule-time.md](journals/bench-7590ax-ule-time.md)
[CR 7590AX/A-0025]). It also reports on after a restart of the base. No other
status has been seen, so a second try stays unbuilt.

## Encrypted sending, queries and switching (U5, second part)

**Decision** (maintainer, 2026-12-22): built for the FRITZ! Energy plugs, which
register with DSAA2. Same option, `-a ulesend`.

**Encryption** (`ule_sec_tx()`, ule-stub-mails.md §16 [CR 7590AX/A-0019 §B]):
the receive side turned round, with direction byte `0x07` and a send counter
of its own, 0 after each location registration.
- One message is one packet: at most 32 bytes of records and the 4-byte MIC.
  Nothing we send is longer.
- **A counter value is used once**, also if the mail could not be sent or was
  not delivered. A second message under the same counter would give away both
  plain texts. That the device follows a gap forwards is *assumed*, as the
  stock host does it in the other direction.
- The key lives in RAM only. After a restart of the daemon nothing can be sent
  until the device has located again.
- **A new key with a job still open:** the chip then holds a message that the
  device can no longer decrypt. We drop it with `0x015E`, P3 `0x08`, before
  the `0x015F`. The stock base does it after it and with P3 `0x09`, because it
  sends the job again [CR 7590AX/A-0026 §1]; we do not.

**Commands** on the control socket (bridge-interface.md §2.2), so also with
`dect-stubd --ctl`:

| Command | Record sent |
|---|---|
| `ule-query device=N` | `0x40`: `01 02`, "send me your switch state" |
| `ule-switch device=N state=on` or `off` | `0x40`: `02 01` or `02 00` |

- N is the number in the log's `ule: device N`.
- A device that has reported a switch state is woken (`0x0300` after the
  `0x015C`), as the stock base does [CR 7590AX/A-0026 §3]. `page=0` leaves that
  out: the job then waits for the plug's report, up to 2 minutes. `page=1` wakes
  any device.
- **`ule-switch` only goes to a device that has reported a switch state**, now
  or before (it is stored as a plug, see below). So a wrong number never sends a switch command to a
  contact or a radiator controller. `ule-query` brings the report forward.
- `ok … job=J` means that the chip has the job. Whether it arrived says the
  log (`job J confirmed`), whether it switched says the device's next report
  (`device N: switch on`).
- **A command ends after 20 s:** a job that is not confirmed by then is dropped
  in the chip (`0x015E`, P3 `0x08`), so it cannot switch late. Before that a
  woken device is woken again after 3 and 7 s, with `0x0300` alone; the stock
  base also sends a `0x015E` with P3 bit 2, whose meaning is *assumed*. With
  `page=0` most commands therefore expire, unless the plug reports within 20 s.
- **A command that the chip gives back is sent again** (any `0x015D` status but
  `0x00`, or a new key while it is open), after 1, 2, 4 and 8 s, as long as its
  20 s last. The stock base does so too [CR 7590AX/A-0024 §2]: `0x015E` with P3
  `0x09`, then the job with a new id, encrypted anew. The pauses are ours. Without
  this a quick off, on, off ended "on" [CR 7590AX/A-0029].
- **A newer `ule-switch` replaces one that waits to be sent again**; `ule-query`
  does not (`waiting`). An expired command is not repeated.

**Temperature:** a plug that has located and then reports without a temperature is
asked for it once (`0x20`, `01`), 3 s after its first message and woken, as a
command of our own. `ule-query device=N what=temperature` asks by hand. Whether this
does not bring the reports back [CR 7590AX/A-0029 §4]: the plug answers, and is
silent about it again. So **it is asked again whenever its last temperature is
older than 5 minutes**, 3 s after a report of its own, woken as the first time. A
plug that reports it by itself is not asked, nor one that is unplugged. After three
queries without an answer it has no sensor: no more until it locates again, and the
old value is dropped.

**What a socket has stored** can be asked for by hand: `ule-query
device=N what=` `standby` (`0x60`), `countdown` (`0x61`), `schedules` (`0x81`),
`default` (`0x50`), `lock` (`0x52`), `led` (`0x51`), with the stock base's own queries
(ule-stub-mails.md §19). The answer goes to the log as raw data, also with
`ulequiet`: `ule: device 2, record 0x0060, 24 bytes: …`. `schedules` needs our clock
to be set (`no-clock`), as at the stock base.

**The standby rule is asked for by itself** (`0x60` only), so that LuCI can show why
a socket switches itself off: once after `dect-stubd` starts and once after a socket
locates, 3 s after a report of its own and woken, like the temperature. Without an
answer again at a report 5 minutes later, three times in all. state.json then has
`"standby":{"active":true,"power":200,"seconds":1800}` for the socket (0.01 W, s), or
`"standby":{"active":false}` when it has no active rule, or no `standby` while that is
not known. A rule changed elsewhere meanwhile shows only after the next of these
queries. These queries set nothing. Only with `-a ulesend`.

**An entry that is no active rule** (power or time is 0 or `0xFFFF`, but not both 0) is shown as such
[CR 7590AX/A-0046 §3]: `"standby":{"active":false,"power":500,"seconds":0}`, and `standby=0` with
`standby_power` and `standby_s` in `ule-info`. Without any entry both numbers are left out.

**Deleting it** [CR 7590AX/A-0046]: `ule-standby-clear id=N`, only to a device known as a plug
(`no-switch`), only on this command, never by itself. No rule can be set or changed.
- It is sent like a switch command: woken, again if the chip gives it back, expired after 20 s and
  then taken out of the chip, so it is never done later. A newer `ule-switch` replaces it (`replaced`).
- **The chip's confirmation is only `delivered`.** 3 s after it the socket is asked for `0x60`, and only an
  answer after that query counts: `confirmed` if power and time are 0, else `failed`. No answer
  within 30 s of the delivery: `failed` too, and the rule counts as not known, so it is asked for again
  at its next report. That answer then takes the place of `unanswered`.
- While it goes on, another one is refused (`waiting`).
- `standby_clear` in state.json and `ule-info` says what became of the last one: `waiting`, `done`,
  `failed` (it still holds an entry), `unanswered`, `expired`, `replaced`. Left out if there was
  none since the start or since the socket last located.
- `dect-stubd` does not know `option switch '0'` of `dect-mqtt`; the page offers no button for such a socket.
  A client that said `ule-watch`, so Home Assistant, may not use the command (`not-allowed`).

**The LEDs of a socket** [CR 7590AX/A-0047], type `0x51` (ule-stub-mails.md §19). They are asked for by
themselves like the standby rule, once that is answered or given up, so that a socket never has two of these
queries at once. `led=on` or `led=off` in `ule-info`, `"led":"on"` in state.json, is **always what the socket
reported last**. Left out while it is not known, also if it reported another value than 2 or 3; that is in the log.

`ule-led id=N state=on|off` sets them, only at a device known as a plug (`no-switch`), never by itself. The
answer is `ok … queued=1`: `dect-stubd` keeps the order, so that it neither displaces a switch command nor
gets lost through one.
- It goes out as soon as no other job of that socket is open: woken, again if the chip gives it back. 20 s
  after the command it expires, is taken out of the chip and is not done later.
- **A switch command goes first.** `ule-switch` takes the place of an LED job that waits to be sent again; that one
  follows after the switch command, within its 20 s. While an LED job is under way `ule-switch` gets `waiting`, as with
  any open job, and `dect-mqtt` sends it again right after.
- A newer `ule-led` takes the place of an older one.
- The chip's confirmation is only `delivered`. 3 s later the socket is asked for `0x51`.
- `led_order` in `ule-info` and state.json says what became of the last command: `waiting`, `done`, `failed` (the
  socket still reports the other state), `unanswered` (no answer within 30 s of the delivery), `expired`. Left out if there
  was none since the start or since the socket last located. After `unanswered`, or `expired` with a job that had gone out,
  `led` is not known, and the socket is asked again at its next report.
- `ule-job` has `delivered` for the LED job; its other results are those of a switch command. `led_order` has the outcome.
- A client that said `ule-watch` may use it. `dect-mqtt`'s `option switch '0'` is about the load only: the LEDs of such a socket
  can be set.

**The device file** has the format `DUL3` with one more byte per device, its kind
(0 not known, 1 plug, 2 contact), written once, at its first report. `DUL1` and
`DUL2` are read. **A `dect-stubd` from before this cannot read `DUL3`** and then
offers no enrolment; going back needs a copy of the old file.

**Unencrypted data of an encrypted device** is logged but not used: anyone
could send it. An Energy 200 sends some right after its enrolment
(ule-stub-mails.md §21), and all of it again encrypted.

**State (2026-12-22):** on the radio, an Energy 200 registered, took the time,
answered queries and switched, six commands out of six
([bench-7590ax-ule-switch.md](journals/bench-7590ax-ule-switch.md)
[CR 7590AX/A-0027]). Next: Home Assistant over MQTT, so far a design
([home-assistant.md](home-assistant.md)), then the Thermo 301.
Expiring commands and `ule-forget` passed on the radio too
([bench-7590ax-ule-watch.md](journals/bench-7590ax-ule-watch.md)
[CR 7590AX/A-0028]).

## The radiator controller (Thermo 301)

Facts: ule-stub-mails.md §22 [CR 7590AX/A-0034]. Only with `-a ulesend`. **On the radio it
reports, also after a restart of the base, and takes a target** [CR 7590AX/A-0036].
Locked keys are not tested yet.

**It is recognised by what it says**, so without a new registration:
- a message with `0x92` or `0x90`, or an interface version `0x07` with the function bit
  `0x40` (radiator controller), makes a device of unknown kind a thermostat;
- before that, a device of unknown kind whose message holds the sleep time `0x0004` and
  **nothing else** gets step 1 below. A Control 350 has always sent its state or a question
  for the time with it [CR 7590AX/A-0023, A-0025], a plug never sent `0x0004`. Devices known as
  plug or contact are treated as before.

**What it is sent after its location registration** (decision of the maintainer, 2026-12-22), one
record per job, the next after the confirmation, as at the stock base [CR 7590AX/A-0035]:

| Step | Records | When |
|---|---|---|
| 1 | `0x07`, the time `0x03`, the queries `0x20` and `0x92` | by itself, and `ule-start id=N step=1` |
| 2 | `0x90`: `02`, D1 with its key lock as last reported | by itself if step 1 brings no values, and `ule-start id=N step=2` |
| 3 | `0x92`: `02 00 FF FF FF 80 80 80`, rest 0, changes nothing | only `ule-start id=N step=3` |

- **Step 1 goes out at every location**, in full, as at the stock base. The device locates two
  to four times, 1 to 3 s apart, each time it wakes. If one of these gets no start records, it
  is back after about 2 minutes, not after 16: about 50 locations an hour, not 15
  [CR 7590AX/A-0037]. Which of the four records it needs is not known, nor why it locates so
  often. Two sets go out at least 1 s apart; if a location comes sooner, its set waits for that.
- Step 2 is not repeated by itself within 10 minutes.
- **Step 2 by itself** goes out 3 s after the query for `0x92` was confirmed, if neither `0x90` nor
  `0x92` has come in the last 10 minutes, and only to a known thermostat. The stock base always
  sends it; asking first is ours, as the lock may have been changed at the device while the base
  was off.
- **It must not undo a key lock.** The lock is taken over from the device's `0x90` and stored. A
  device that registers here starts with it off, as at the stock base. If it is not known (a
  device stored by an earlier version), step 2 is not sent by itself: the log says so, and
  state.json has `"needs_start":true` until the device reports.
- The language in `0x07` is sent as 0 (*assumed* harmless). Steps 2 and 3 go to a thermostat or
  to a device of unknown kind, never to a plug or contact. `step=2` by hand sends the lock as
  off if it is not known.

**The device file** gets the format `DUL4`, with the lock as one more byte (0 not known, 1 off,
2 on), **only if a thermostat is in it**; else it stays `DUL3`. `DUL1` to `DUL3` are read. An older
`dect-stubd` cannot read `DUL4`; going back needs a copy of the old file.

**The target:** `ule-target id=N temp=215`, in 0.1 °C like all temperatures here, 80 to 280 in
steps of 5, else `bad-temp`. Only to a device known as a thermostat, only on this command.
"Always on" is not offered.

**Off, and on again** [CR 7590AX/A-0045]: `ule-target id=N mode=off` and `mode=heat`, else `bad-mode`.
- `off` is a target like any other, `FD` in D2: it takes the place of one that waits and the other way
  round, and all rules below hold for it. A temperature for a device that is off switches it on.
- `heat` only does something if the device's last reported target is "off" or an "off" is under way:
  then it orders the target from before. That is the one that was under way when "off" was ordered,
  else the last temperature the device reported; if neither is known, as after a restart of
  `dect-stubd`, its comfort temperature. If that is not known either, nothing is sent: `no-target`.
- Else `heat` is answered with `ok … queued=0`: nothing sent, and a target that waits stays. If the device
  has not reported a target since the start and no "off" is under way: `not-known`.
- D2 `FF` from the device, as while a window is open, says nothing about on or off: what it said before counts.

**It sleeps, so its jobs wait longer** than a plug's 20 s: twice the sleep time it reported,
plus 1 minute, so 31 minutes for 15, and 31 if it has not said. It is not woken (`0x0300`),
as the stock base only does so if the device reported a wake interval.
- The order: version, time, target, then the queries. A target is delivered once, not at each
  location of a round.
- One job at a time lies in the chip, so that it is there when the device reports in. While
  others wait, `0x015C` has P52 bit 0 set: more follows.
- What the chip gives back is sent again after 1, 2, 4 … 60 s, after `0x015E` with P3 `0x09`. So is
  what was open when the device located again.
- The time would be old after such a wait: a job that holds it is taken back after 60 s and
  sent with the new time, as the stock base does (*assumed* there, §19).
- **There is one target, not a queue.** A new one replaces the one that waits. If that is
  in the chip already, it is taken back first, so an old target never follows a newer one.
- If the device reports another target meanwhile, its wheel was turned: the target that waits
  is dropped (`result=replaced`). If the report has the time of that change, a turn from before
  the command does not count.
- **A target carries the time of its command** (D8-D11), the same when it is sent again: by it
  the device tells which is newer, its wheel or the command. Without a set clock the command is
  refused (`no-clock`).
- **Status `0x00` is only `delivered`.** `confirmed` comes when the device reports the target in
  `0x92`. It is asked for them right after the target, so that may come in the same round. What
  still names the old target within 60 s of the delivery is from that round and no failure
  [CR 7590AX/A-0036 §4]. If it reports another one later, or none within twice its
  sleep time and 1 minute, the result is `failed`, and the log names both. It is not sent again.

**Its answers:** `ok … queued=1`, as the job has no number until it goes to the chip.
`ule-query id=N` asks a thermostat for `0x20` and `0x92`; `what=thermostat` also asks a device
of unknown kind.

**Whether it holds a week plan** can be asked, for the log only: `ule-plan id=N` (or `device=N`), only to a
device known as a thermostat, else `no-thermostat` [CR 7590AX/A-0042]. A bench command.
- One query (`0x91`, L 1, `01`) per command, answer `ok … queued=1`. It waits as the target does, is
  sent after it and before the other queries, and given back by the chip goes out again. Once
  confirmed it is over: nothing asks for a plan by itself, at no location and after no silence.
- **The answer is a checksum**, `0x08` for `0x0091` (ule-stub-mails.md §22), and not the plan
  [CR 7590AX/A-0042 §6]. It is in the log as raw data, and in words: no plan is stored (checksum 0,
  *assumed*), one without switching times (`C836`), or one with the checksum named. What is in a
  plan cannot be asked for as far as we know.
- Should a device send the plan itself, each `0x91` that comes is in the log as raw data with its header byte 4, also with `ulequiet`, and also
  if its length is wrong or it does not fit into the packet. One of length 0 is no plan and ignored.
- A part of the known layout is also written out, a line per day, with "no switching times" for an empty
  one. After both parts a line says how many switching times there are.
- If neither has come 60 s after the confirmation, the log says that there was no answer. A later one is
  still logged.
- **It is only read.** There is no command that sets or deletes a plan, and nothing is stored, shown
  in LuCI or sent to Home Assistant. A connection that watches (`ule-watch`) may not ask for it.

**Its values:** the lines `ule` have `kind=thermostat`, `temp` (0.1 °C, from `0x92`, offset
included), `target` (0.1 °C, or `off`, `on`), `battery` (%, from `0x90`), `low=1` for a low
battery, `lock` (0, 1), `valve` (0 closed to 100, *assumed* to be percent; left out if the device
says more than 100, which it does until it has adapted to the valve and moved it), `fault` (0 none,
else D3 as in ule-stub-mails.md §22; 4 to 6 belong to the mounting) [CR 7590AX/A-0039].
state.json has the same names. The valve is not stored: after a restart it is unknown until the
next report.

**What seldom changes** has a line of its own, `ule-info`, sent right before the `ule` line, as one line
holds at most 16 values. Unknown values are left out, and the whole line if there is none: a `ule`
line without it means that nothing is known. Nothing of it is stored [CR 7590AX/A-0040 §3]. state.json has the thermostat's values in the device's object:

| Device | Value | From |
|---|---|---|
| thermostat | `economy`, `comfort`, 0.1 °C | `0x92` D3, D4; `FD` and above are no temperature |
| | `window`, the sensitivity of the open-window detection | `0x92` D6, `80` is no value |
| | `window_min`, minutes (*assumed*) | `0x92` D7, as D6 |
| | `firmware`, as `5.35` | `0x06` |
| plug | `standby` 1 or 0, `standby_power` (0.01 W), `standby_s` | `0x60`, the last two only if one of them is not 0 |
| | `standby_clear` | what became of the last `ule-standby-clear` |
| | `led`, `on` or `off`; `led_order` | `0x51`; what became of the last `ule-led` |

`0x07`, `0x90` and `0x92` are in the log as
raw data, also with `ulequiet`. A `0x90` that wants an answer is not answered yet: the log
says so. That D4 is percent and not a voltage is *assumed*.

Bench card: [bench-7590ax-ule-thermo301.md](journals/bench-7590ax-ule-thermo301.md).

**The time is ready at each location**, as part of step 1. A question for it within a minute
after it was confirmed is not answered again: the next location brings it anyway.

**In Home Assistant and LuCI:** [home-assistant.md](home-assistant.md) §13.

## Not planned

- HAN-FUN (ETSI devices): none of the user's devices need it.
- LU10 beyond logging, and device firmware updates.
