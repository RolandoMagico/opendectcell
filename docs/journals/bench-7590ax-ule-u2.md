# Bench card: a ULE device tries to enrol on the 7590 AX v2 (step U2)

Step U2 of [ule-layer.md](../ule-layer.md): watch one FRITZ!Smart device try
to register with the base, with the ULE log on. **The radio transmits**:
run only with the maintainer's agreement for this card.

The card answers:
- which authentication algorithm the device proposes (DSAA or DSAA2), the
  question that decides between U3 and U4;
- what the STUB reports for ULE in `0xF602`;
- whether any ULE mail arrives.

The base sends nothing ULE-specific (step U1).

## Before

- An image with opendectcell from `52fdee1` or later: the profile sets `ule=1`,
  and `dect-stubd` knows `-a ule`. Check with `grep ^ule
  /usr/share/opendectcell/boards/avm,fritz7590ax-v2` (should print `ule=1`).
- The service off and the radio parked, as left by the service card
  ([bench-7590ax-service.md](bench-7590ax-service.md)).
- The **FRITZ!Smart Energy 200** first: mains-powered and never asleep. It
  enters registration mode only while it is not registered: remove it from
  the stock FRITZ!Box (or reset it to factory settings) beforehand, and keep
  that box out of reach or its DECT off during the card.

## U2.1: start with the ULE log

```
uci set opendectcell.main.enabled=1; uci commit opendectcell
/etc/init.d/opendectcell start; sleep 20
ps w | grep [d]ect-stubd          # the command line carries "ule"
logread -e opendectcell | grep -e "ule:" -e "control slot" -e "extra mails"
```

Pass: `-a` on the command line holds `ule`, and at least one
`ule: caps queue …` line shows (the `0xF602` of the contact). Note the whole
line.

## U2.2: registration window, device in pairing mode

```
logger -t bench "U2.2 start"
/etc/init.d/opendectcell register      # 120 s
```

Put the Energy 200 into registration mode as its manual says for a new base,
and wait until it stops trying or the window closes. Note what its LED does.

```
logread | sed -n '/U2.2 start/,$p' | grep -e opendectcell -e dect-stubd > /tmp/u2.log
ls -l /etc/opendectcell-sub.*
```

Look for these lines in `/tmp/u2.log`:
- `reg: it proposed DSAA …` or `… DSAA2 …` with the key type: **the main
  result**;
- `reg: handset registered` or a rejection or failure;
- every `ule:` line (`rx data` with its records, `tx conf`, `rx lu10`).

## U2.3: tidy up

If a store file appeared, the base took the device as a handset. Remove it:

```
/etc/init.d/opendectcell forget <slot>   # the slot from the log or LuCI
rm -f /etc/opendectcell-sub.<slot>
```

Afterwards reset the Energy 200 to factory settings and register it with the
stock FRITZ!Box again, if it is to serve there.

```
uci set opendectcell.main.enabled=0; uci commit opendectcell
/etc/init.d/opendectcell stop; sleep 3; cat /var/run/opendectcell/parked
```

Pass: `parked` exists, and no `RADIO MAY STILL TRANSMIT`.

## Send back

- `/tmp/u2.log` and the `ule: caps` line from U2.1. Before sending, remove the
  IPUI, RFPI and PMID (`-p` was not given, so PMIDs are already hidden).
- What the device's LED showed, and whether a store file appeared.

## Results (*observed on hardware*, 2026-12-21 [CR 7590AX/A-0015])

| Step | Result |
|---|---|
| U2.1 | **passed**: `-a … ule …` on the command line; `ule: caps queue 20, vendor TPUI 0x0010 +390, ETSI TPUI 0x0196 +40, state 0x02, secure 1`, then `state 0x01` |
| U2.2 | two attempts, each `reg: it proposed DSAA2 with the authentication code 8`, then `registration rejected`; no other `ule:` line, no store file |
| U2.3 | **passed**: nothing to forget, parked (`sent`), no warning |

Main result: **DSAA2**. Evaluated in [ule-layer.md](../ule-layer.md), "U2 result".
