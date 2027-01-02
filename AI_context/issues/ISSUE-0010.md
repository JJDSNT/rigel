---
id: ISSUE-0010
title: "Evolve ATAPI from a flat ISO backend to faithful optical-media layout"
status: open
priority: low
type: research
owner: unassigned
created_at: 2027-01-01
updated_at: 2027-01-01
tags:
  - harness
  - atapi
  - cdrom
  - iso9660
  - cd32
  - cdtv
related_files:
  - harness/expansions/atapi_cdrom.c
  - harness/expansions/atapi_cdrom.h
  - harness/expansions/lide.c
  - patches/odfs/README.md
---

# Standing

TODO for the Rigel integration harness, not an immediate chipset
deliverable. This records the user-requested research direction.
The active ATAPI implementation resides here; keep the deterministic
chipset library separate from the host media backend. Coordinate with
[Bellatrix ISSUE-0091](https://github.com/JJDSNT/bellatrix/blob/main/AI_context/issues/ISSUE-0091.md).

## Findings (2027-01-01)

The implementation inherited from Bellatrix was deliberately scoped to
the ATAPI/SCSI commands required by `lide.device` to mount and boot an
ordinary ISO image. It is not a complete model of optical media. The
following are confirmed by reading the source, not by new runtime tests:

- `AtapiMediaOps` exposes only presence, sector reads and sector count.
  There is no track, index, session or pregap metadata.
- `cmd_read_toc()` synthesizes a single data track at LBA 0 and a
  lead-out at the file's sector count. It ignores the request packet
  (`(void)pkt`), including format, MSF, start track and allocation length;
  it returns the same 20-byte response even for a session-information
  request.
- `READ(10)` passes the requested LBA directly to the backend. The
  current Rigel file backend seeks to `lba * 2048`, with no independent
  disc/track/file addressing or raw-sector decoding.
- `ISO9660_PVD_LBA = 16` is an absolute-LBA assumption in the optional
  boot-marker workaround, not a general ISO filesystem parser. With
  `HARNESS_CD_BOOTABLE=1`, the emulator changes the PVD System Identifier
  to `AMIGA BOOT` in the returned data unless already marked `CDTV` or
  `AMIGA BOOT`. It does not relocate the filesystem or write the image.
  This is off by default. A volume descriptor sequence starts at logical
  sector 16 relative to the applicable volume/session layout; the primary
  descriptor need not be the first descriptor. Do not conflate the
  workaround with authentic CD boot metadata.

Sources: [Bellatrix legacy ATAPI](https://github.com/JJDSNT/bellatrix/blob/legacy/src/machine/expansions/lide_cdrom/atapi_cdrom.c),
[Rigel ATAPI](https://github.com/JJDSNT/rigel/blob/main/harness/expansions/atapi_cdrom.c),
[Rigel media backend](https://github.com/JJDSNT/rigel/blob/main/harness/expansions/lide.c).

## Historical context and limits of the evidence

- [Bellatrix legacy ISSUE-0022](https://github.com/JJDSNT/bellatrix/blob/legacy/AI_context/issues/ISSUE-0022.md)
  (2026-06-30): the AROS m68k live ISO was identified via ATAPI but not
  mounted as CD0:. The recorded blocker was the timing of
  `FindCDFS()` relative to filesystem registration. The PVD system ID
  workaround affected boot priority, not the cause of the missing mount.
- [Bellatrix legacy ISSUE-0023](https://github.com/JJDSNT/bellatrix/blob/legacy/AI_context/issues/ISSUE-0023.md)
  (2026-07-01/02): Kickstart CD tests, duplicate units, stale ODFS
  build artifacts, and a read-ahead LBA underflow were investigated.
  The documented mount trace reads the descriptor at LBA 16.
- [Rigel commit 7d23131](https://github.com/JJDSNT/rigel/commit/7d23131e285a526433eeb21b5ea179100b7d887e)
  (2026-08-15): restored the ODFileSystem CD01 ROMtag registration;
  the CU Amiga CDTV-marked cover CD booted and displayed its intro.
  This was a filesystem-registration fix, not a change to the LBA model.
- No documented reproduction was found in those investigations in which
  a nonzero ISO volume/track/session start was established as the root
  cause. Treat that as a new testable capability gap, not a historically
  confirmed cause of the earlier failures.

## Relation to upstream AROS PR #3012

[PR #3012](https://github.com/aros-development-team/AROS/pull/3012)
proposes mapping MBR type 0xCD to CDVDFS and applying a partition base
(`g_start_sector`) in `Read_From_Drive()`. It allows an ISO9660 filesystem
inside a partition of a block device to be addressed relative to that
partition. The proposed offset comes from DosEnvec, not from an optical
TOC. It does not fix our emulated optical-disc layout, session reporting
or descriptor workaround.

Before the PR, CDVDFS already implemented optical offsets via
[`Find_Last_Session()`](https://github.com/aros-development-team/AROS/blob/b6dad3aca0d187df230ac08deea22df001ce5c25/rom/filesys/CDVDFS/src/cdrom.c#L977-L1025)
and [`Uses_Iso_Protocol()`](https://github.com/aros-development-team/AROS/blob/b6dad3aca0d187df230ac08deea22df001ce5c25/rom/filesys/CDVDFS/src/iso9660.c#L146-L210),
consulting session information and data tracks and checking sector
16 + the reported optical offset. That mechanism depends on the device
reporting the correct layout. A partition offset, optical track/session
offset and byte offset in a host image are distinct coordinates; do not
add a partition or session base blindly to all optical extent addresses.

USB distribution (ISO extraction to MBR/FAT32 with Rufus versus raw
hybrid-image writing) is a separate upstream concern and is not a
requirement for this ATAPI work.

## TODO — staged evolution, no implementation authorized here

- [ ] Establish a repeatable baseline using the existing plain ISO
  path, AROS, Kickstart + LIDE/ODFS, and the previously successful CDTV
  disc where legally available. Capture guest mount, directory/file
  reads, boot result, and packet traces; retain hashes and build settings.
- [ ] Specify a backend-neutral media layout contract: track/session
  start and end LBAs, control/type, indexes/pregaps and lead-out, with
  explicit logical-to-file mapping. Keep the existing one-track 2048-byte
  ISO backend as a compatible case; do not infer unavailable metadata.
- [ ] Implement request-aware READ TOC (at least format 0 and format 1,
  allocation length, start track, LBA/MSF and sense for unsupported or
  malformed requests). Add other formats only with a verified need and
  specification. Use real layout metadata, never fabricated success.
- [ ] Investigate CUE/BIN and mixed-mode media; distinguish cooked
  2048-byte data from raw 2352-byte sectors and audio tracks. Verify
  session metadata can actually be represented by the chosen formats;
  reject unsupported layouts explicitly. Bounds-check mapped reads,
  arithmetic and cross-track transitions.
- [ ] Qualify descriptor discovery with a nonzero data-track/session
  start and with a boot or supplementary descriptor before the PVD.
  Keep ATAPI transparent to filesystem contents. Reassess
  `HARNESS_CD_BOOTABLE` independently, retain it only as an explicit
  compatibility/test override if needed, and never modify source images.
- [ ] Add CD-DA commands, playback timing and host audio integration
  as a separate later milestone if required by mixed-mode titles.
- [ ] Test with CDTV/CD32 media using lawful local copies. Distinguish
  mounting a title through LIDE/ATAPI from emulating native CDTV/CD32
  hardware and its boot protocol. The latter is not established by
  a successful ATAPI test.
- [ ] Review ownership/reuse across both repositories before
  implementation. Do not duplicate media parsers or move harness-only
  ATAPI into Rigel's chipset public API merely for this feature.

## Acceptance criteria

Use deterministic synthetic fixtures in the repository (no proprietary
disc images or copyrighted audio) and locally supplied media for
integration tests. At minimum, cover:

| Case | Required result |
| --- | --- |
| Ordinary ISO, one data track at LBA 0 | Existing mount/boot behavior and byte-exact reads preserved; default path has no PVD mutation |
| Data track/session starting at nonzero LBA | Correct TOC/session start and correct descriptor/file data; no double offset |
| ISO descriptor sequence with non-PVD first | Correct identification by the responsible filesystem; no hardcoded PVD rewrite |
| Mixed data/audio tracks | Correct track type, indexes/lead-out and appropriate behavior for data reads; no false audio-as-data |
| Raw/cooked mapping and boundary requests | Correct payloads, allocation lengths, sense and no out-of-range reads |
| Media eject/reinsert and reset | Correct unit attention; no stale layout or buffers |
| CDTV/CD32 compatibility | Record results per media layout, OS and controller; do not claim native hardware compatibility from a LIDE test |

Compare before/after behavior with assertions or screenshots, not merely
successful command logs. Keep current ISO behavior as a regression gate.
No build, source change, upstream PR or priority change is implied by
this backlog entry.
