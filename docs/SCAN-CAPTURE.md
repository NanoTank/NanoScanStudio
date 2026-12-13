# Scan capture and active job storage

Phase 1.3 adds single-image capture to the headless scanner engine.
After opening a device and applying settings, a caller uses
`ScannerController::capture()`. The controller returns an operation
identifier and reports progress and a terminal `Capture::Result` on
its Qt event loop. Device commands are serialized with capture. Ping
and worker supervision remain available during image transfer and
validation. Application code can retain the result's read-only
`PageRef` for background reads with `Page::read(offset, buffer)`.
Releasing the final reference discards the source and its job.

## Capture and completion

The controller prepares a job in a background task and sends its instance,
job and image identifiers to the worker in a version 1 `capture`
command. The worker's device executor reads the accepted standard
resolution and scan-area options where available. It then uses
`sane_start()`, `sane_get_parameters()` and `sane_read()` for each
frame. Only parameters obtained after the frame starts describe the
delivered raster. Frame EOF closes the current frame. The worker follows
the backend's last-frame flag, checks that the image is complete and calls
`sane_cancel()` to end the SANE acquisition on both success and failure.
[SANE acquisition lifecycle](https://sane-project.gitlab.io/standard/api.html)

The worker checks the spool file's exact length, flushes it, checks
close and renames it to its final name without replacement before
emitting `page-complete`. The control protocol carries identifiers,
metadata, cumulative bytes, and typed errors with operation stage and
SANE status when available. Bulk data stays in the job directory.

The controller matches the completion to the current session, request and
target. On a background thread the job store checks layout, byte counts,
owner, mode, regular file type, link count, scope and exact on-disk length.
It opens the source read-only and returns a page only after those checks
succeed. The open descriptor pins the verified file for the page's
lifetime. A partial spool, progress, EOF, or a worker exit cannot publish
a page. A late validation result is discarded after stop, failure or
session replacement.

## Source representation

The source is one raw file per job. It contains the SANE frames
concatenated in acquisition order, with every row byte preserved.
The metadata records per-frame channel tag, pixel width, sample depth,
stride, declared height, last-frame flag and received length. The
validated height is the received length divided by stride. The first
byte of each frame follows the preceding frame's last byte. The
difference between stride and the sample bytes in a row is padding.

- Gray and interleaved RGB each use one frame. Separate RGB uses exactly
  one frame for each of red, green and blue in the backend's chosen order.
  Pixel dimensions and depth must match, and each plane retains its own
  stride.
- Samples are 1, 8 or 16 bits. For depth 1, the leading pixel occupies
  the most significant bit. Packed RGB interleaves bytes of the three
  channels at depth 1 and interleaves samples at depths 8 and 16.
  The minimum 1-bit row size is the number of frame channels times the
  rounded-up bytes needed for one channel. At depths 8 and 16, it is the
  width times the number of frame channels times the bytes per sample.
  The metadata records the host byte order for depth 16.
  [SANE image data format](https://sane-project.gitlab.io/standard/environment.html#image-data-format)
- Each known-height frame must contain exactly the declared number of
  complete rows. With height `-1`, EOF establishes the height from
  complete rows. Empty frames, partial rows, channel mismatches, invalid
  dimensions, unsupported depth, invalid stride and nonterminal frame
  sequences are rejected. The lengths and their sum are checked against
  the file and capture limits before publication.
- Geometry metadata holds available left, top, right and bottom read-back
  values with their units in millimeters or pixels. An available
  axis-specific DPI takes precedence over the shared resolution.
  Read-back geometry describes accepted settings. The worker records an
  optional parameter estimate before start and attempts a second option
  read after start. The pixel dimensions
  come from the delivered frames.

The format is internal to the active job. Consumers receive the layout
with the read-only reference, and any source interpretation or conversion
belongs to later image processing.

## Resource limits and job lifetime

The job root is the application-owned
`io.github.nanotank.NanoScanStudio-active-jobs-v1` directory under the
XDG cache location. Supported filesystems are ext2/3/4, XFS, Btrfs, F2FS
and ZFS. The store rejects other filesystem types and symlink components.
All job access uses descriptor-relative operations beneath the private
root. Root, instance and job directories use mode `0700`. The writer
creates `source.part` exclusively with mode `0600` and publishes
`source.raw` with mode `0400`. UUID-based instance, job and image
identifiers have a fixed 32-digit hexadecimal representation.

Controller and worker each hold an independent shared instance lock for
as long as they use it. A root lock serializes instance initialization
and stale-instance cleanup. Cleanup acquires the instance lock
exclusively and checks directory names, ownership and permissions before
removing recognized files. It leaves unexpected entries and links alone.
The worker locks its job exclusively during writes. Validation acquires
a shared job lock that lasts as long as the page reference. Instance
leases remain in effect during worker exit and asynchronous validation
or cleanup.

The device executor streams directly from one 256 KiB buffer to the
spool. The per-image limit is 64 GiB and the free-space check keeps a
64 MiB reserve. Space is checked before acquisition, against expected
frame lengths where available, and again before each write. The
application reports storage exhaustion, quotas, short writes and I/O
errors without changing the requested resolution or sample depth.
Controlled limits cover application buffers and payload sizes.
Kernel page cache, driver memory and storage latency depend on the
system.

The worker coalesces progress in a single slot and checks it every
200 ms. The byte count increases only after successful writes. A
known-height single frame supplies a page total. Unknown heights and
multiframe images use indeterminate progress because the final length
may depend on later frame parameters. The default capture inactivity
deadline is 120 seconds. Job preparation and validation each use a
30-second deadline. Worker shutdown and failure discard partial jobs.
Phase 1.4 adds [interactive cancellation and reconnection](SCANNER-RECOVERY.md).

## Verification

Run the focused checks from a build directory on a supported local
filesystem.

```bash
ctest --test-dir build -L scanner-engine-1.3 --output-on-failure
```

The virtual `test` backend covers 1-bit gray, interleaved 8- and 16-bit
RGB, separate BRG frames and unknown height. The controlled fixtures
compare native 16-bit samples across odd-sized read blocks and preserve
1-bit RGB padding. They cover malformed and incomplete frames, false
completion and wrong identifiers, low space before and during writes,
quota and I/O errors, short writes, failed synchronization, timeout
and shutdown. Additional checks verify bounded peak RSS with 1 MiB and
64 MiB images, owner-only permissions, symlink and hard-link rejection,
stale-job cleanup and independent writer leases. The shared protocol,
controller and SANE session checks cover the affected existing paths.

All four CTest targets passed. The measured worker peak RSS was 12,988
and 12,972 KiB for 1 MiB and 64 MiB of payload. The corresponding
controller peaks were 14,460 and 14,480 KiB.

Physical native 16-bit capture, real driver behavior and physical
geometry remain unverified in this phase. The disk-fault cases use
controlled faults. System-wide measurements under load, including the
page cache and backend allocations on an 8 GB machine, remain assigned
to phase 9.
