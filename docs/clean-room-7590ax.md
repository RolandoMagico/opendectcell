# The clean room for the FRITZ!Box 7590 AX v2

[clean-room-process.md](clean-room-process.md) describes the method. This document says how it was carried out for the 7590 AX
v2 (the board, the PCM bus, DECT ULE), what its citations mean, and what it does not prove. As of 2026-12-22.

## What `[CR 7590AX/A-0013]` means

Answer 13 of the clean-room record kept for this box, separate from the records behind `[CR A-0124]` or
`[CR 7362SL/A-0002]`. `§` names a section of the answer. The record is not published; what it supports is written out in our own
words in this repository's documents. Whoever reads only the repository can see which statements rest on the record, but
cannot check the record itself.

Each answer names its source and marks its facts:

| Mark | Meaning |
|---|---|
| from GPL source | read in the vendor's published GPL packages, named by path |
| analysed | found by analysing the vendor's firmware |
| observed | seen on hardware. Nearly always the 7590 AX v2 under OpenWrt, mostly with this project's software; a few early facts come from a boot log of the stock system and from firmware files (names, checksums) |
| assumed | not confirmed. The documents here say so too |

There were **no captures of the stock base working**. What it sends is therefore *analysed*, not *observed*. Some remarks
on how a device behaved at the stock base come from the maintainer and are marked as such.

## The two sides

Both sides were **AI coding sessions (Claude), directed by one and the same person**, the maintainer of this port. They
were separate sessions, each with a conversation history of its own, not two people or two teams. The commits name the model
that wrote them in a `Co-Authored-By` line; the implementation side took it from its session log.

| | Analysis side | Implementation side |
|---|---|---|
| Had | FRITZ!OS 08.25 of the 7590 AX; the vendor's GPL packages (mainly 08.51, also 08.55); the boot loader contents of the maintainer's own box; the box | this repository and `kmod-lantiq-tdm-pcm`, with their existing code and documents; the record; the public ETSI standards; other public documentation and source (OpenWrt, Mosquitto, Home Assistant) |
| Did | answered questions, built the images, ran the tests on the box, reported faults | wrote the code, the documents and the bench cards |
| Did not | write code for the two repositories | open the vendor's firmware, GPL packages or the analysis notes |

The record and the working clones were in a folder of their own, outside the analysis folder.

## How it went

1. Questions and answers are numbered files. Many answers had no written question before them: the first facts about the
   board, and the results of the tests.
2. A mistake was corrected in a later answer, and the later answer says so. The documents here were then corrected by new
   commits.
3. The two sides also exchanged direct messages: arrangements, fault reports from builds and tests, decisions of the
   maintainer, pointers to the record. The rule was that facts about the vendor's software go into the record, not into messages.
4. The analysis side read the code before a build, ran the tests under Linux and tried it on the box. It reported faults,
   sometimes with the place in the code or a suggestion; the corrections were written on the implementation side.

**One exception about sources**, outside these two repositories: the changes to the OpenWrt kernel for this box (device tree,
clock gate) were made on the analysis side from the vendor's GPL source. They are in an OpenWrt branch of their own.

## What is not here

No vendor firmware, kernel modules, device-tree source, factory data, keys or identities of devices. Firmware is named by
SHA-256 only.

On 2026-12-22 the analysis side compared all commits for this box in both repositories with eight programs and modules of
FRITZ!OS 08.25: every identifier of eight or more characters in them against every added line and every commit message. Common
to both, and not already in the original repositories, were only the words `Temperature`, `temperatures`, `sigaction`, `selected`
and `triggers`. No file of the types hex, bin, ko, so, dts, dtsi, img or pcap was added.

## Limits

- **The separation was organisational, not technical**: same computer, same user account, nothing that would have blocked
  access. It rests on both sides keeping to the rules.
- The comparison finds names that were taken over. **It does not prove that the implementation is independent.**
- One person directed both sides and passed on decisions between them.
- The analysis side also read the code and reported faults in it. That is more contact than a one-way hand-over of a finished
  specification.
- This is a description, not a legal opinion; see [licensing.md](licensing.md).
