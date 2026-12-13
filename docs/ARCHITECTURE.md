# Accepted architecture

Phase 0.6 adopts this architecture for NanoScan Studio. The product
[requirements](REQUIREMENTS.md) define its scope. The
[feasibility closeout](feasibility/PHASE-0-ACCEPTANCE.md) records the
evidence and milestone checks. The [roadmap](ROADMAP.md) places the
implementation and outstanding validation.

## Project identifiers

| Item | Identifier |
| --- | --- |
| Product | NanoScan Studio |
| Repository | `NanoTank/NanoScanStudio` |
| Application executable | `nanoscanstudio` |
| Scanner worker executable | `nanoscanstudio-worker` |
| C++ namespace | `NanoScanStudio` |
| Application ID | `io.github.nanotank.NanoScanStudio` |

## Components and interfaces

| Component | Owns | Interface |
| --- | --- | --- |
| Qt 6 Widgets application | Device and profile UI, independent preview and result views, physical selection, scan controls, and status | Submits application-level requests and receives state, progress, capabilities and page references. The GUI event loop remains independent of device calls, spool validation, image processing and export. |
| Scanner controller | Asynchronous `QProcess`, protocol, connection and capture state, cancellation and recovery | Sends versioned commands and receives typed events. The controller gives the worker a job location and accepts completed pages through the job store. |
| Scanner worker | Direct libsane session, discovery, opening devices, option descriptors and read-back, frame acquisition and spool writing | Returns device capabilities, accepted settings, capture metadata, progress and terminal outcomes. Only the worker calls libsane. |
| Active job store | Private directories, file ownership, limits, validated source pages and derived data | Grants writers a job-owned file and gives consumers a read-only page reference with metadata only after validation. |
| Geometry and image processing | Physical region mappings, preview and histogram computation, color transforms and user-selected corrections | Consumes accepted geometry and read-only page references. Returns display-sized previews, diagnostics or derived page data without modifying the source. |
| Export | Format compatibility, metadata, encoding and save completion | Reads source or derived pages with an explicit export plan. Publishes a completed file at the chosen destination and reports errors to the job owner. |

The window can become usable before opening or discovering devices. Open
a known device by its locally stored SANE identifier when supported.
Run full discovery during initial setup or on request. The GUI accesses
device state through the controller. Image processing and export are
independent of the worker lifecycle once they have a validated page.

The [main window](MAIN-WINDOW.md) creates a GUI-side scanner session
that delegates device operations to the scanner controller. The
session stores known devices and the selected entry as one local
QSettings value. A queued startup opens the selected device directly.
Explicit discovery and recoverable connection failures use the same
asynchronous worker lifecycle.

The option editor uses the current descriptor generation and submits
one mutation at a time. It rebuilds affected controls from the next
snapshot and displays the accepted value. Ranges, choices, arrays,
automatic values and action options follow the available descriptors.
The worker and controller retain ownership of SANE interaction and
image validation.

## Preview and result state

Scan Preview and Scan Result own separate read-only `PageRef`
references, zoom, scroll positions and view parameters. The shared
[image canvas](IMAGE-VIEW.md) reads bounded display tiles from those
references in background tasks. It prioritizes the current viewport
and discards stale work. The preview owns the physical scan selection
and its safety margin from phase 3.2 onward. Acquisition preserves the
preview reference and selection. Corrections and the comparison view
share the unchanged scan source through its read-only reference.

The application promotes a completed capture to Scan Result only after
the current attempt validates and any required confirmation for
replacing unsaved work succeeds. It then activates Scan Result. Preserve
the existing result if capture fails, the user cancels, or they decline
replacement. Cancel targets the in-flight capture. Discard releases the
displayed result after confirmation when unsaved. Closing with unsaved
work also requires confirmation. Export receives the selected result
reference and settings from the Save dialog.

## Worker lifecycle and control protocol

The [phase 1.1 scanner engine](SCANNER-ENGINE.md) implements the
process lifecycle and initial version 1 command set. The
[phase 1.4 recovery extension](SCANNER-RECOVERY.md) implements capture
cancellation and controlled reconnection.

Start the worker on demand and manage it through `QProcess` signals
on the owning Qt event loop. Track process launch, protocol readiness,
device open, and capability initialization separately. A job then moves
through ready, acquiring and validating states to a terminal outcome.
A worker control loop can receive commands while its device executor
waits in a blocking backend call.
A capture cancellation marks the current acquisition as cancelling
before sending the command. The owning event loop stays alive through
cooperative acknowledgement or confirmed process exit.
[Qt QProcess](https://doc.qt.io/qt-6/qprocess.html)

- Exchange length-prefixed UTF-8 JSON messages over stdin and stdout.
  The initial protocol uses a four-byte unsigned big-endian length and
  caps each message body at 64 KiB. Negotiate the protocol version
  before accepting commands. Carry a session identifier and request
  or job identifier, validate message schema and ordering, and ignore
  events for superseded jobs. Reject invalid lengths before allocation.
  Bound queued output and batches of option descriptors, and coalesce
  progress updates. Reserve stderr for bounded, privacy-safe diagnostics.
- Commands cover discovery, open, option queries and writes, capture,
  cancel and close. Events cover launch handshake, results and rejected
  requests, progress, completed pages and terminal errors. The worker
  reports a typed cause, operation stage and available SANE status.
  Scanner identifiers, network addresses, user paths and image data
  stay out of diagnostic messages.
- Use separate deadlines for launch, handshake, device open and
  initialization, and capture inactivity. Reset a capture deadline only
  on meaningful device progress or increasing verified byte counts.
  Allow for legitimate warm-up and slow transfers. Report indeterminate
  progress when frame length is unknown. A timeout ends the current
  attempt even if the worker later reports success.
- Give cooperative cancellation a bounded grace period. Serialize SANE
  calls, with cancellation allowed for a valid active handle under
  controlled lifetime. The worker waits for the pending operation
  to return before using that handle again. Escalate to termination and
  then forced kill if necessary. Observe actual exit before launching a
  replacement and reopening the device. Distinguish process recovery
  from hardware readiness. Close the command pipe on normal shutdown,
  use Linux parent-death handling for a lost owner, and validate actual
  behavior with device and kernel stalls and driver helpers.
  [SANE lifecycle and cancellation](https://sane-project.gitlab.io/standard/api.html)
- A cancelled or failed attempt releases its partial data. Previously
  accepted pages remain available. Track failure to save separately
  from acquisition and from explicit discard of the whole job.

The phase 0.3 prototype verified asynchronous supervision and file
validation under synthetic failures. Its deadlines, wire format and
tmpfs performance figures were probe settings. Production limits and
device behavior are verified in the phases listed below.
[Process isolation evidence](feasibility/PROCESS-ISOLATION.md)

## Capabilities and physical scan geometry

The [phase 1.2 session and option model](SANE-SESSIONS.md) exposes the
SANE geometry and DPI descriptors to later application phases.

Read SANE descriptors at runtime and retain option name, data type,
unit, size, range or value list, quantization, access, availability,
and backend-specific presentation. Keep native integer or fixed-point
precision until conversion is needed. A descriptor generation identifies
the indices of the current open session. Resolve option names against
that generation and refresh affected descriptors and values when
dependencies change. Revalidate stored profile settings for the
current device, source and mode. Retain the requested value, set-call
result, and final read-back, including partial application or inexact
acceptance. [Descriptor and geometry evidence](feasibility/SCANNER-GEOMETRY.md)

Keep the authoritative selection in scanner-relative millimeters.
Preview scaling and device writes leave this selection intact. Enlarge
the request by a configurable safety margin, initially 1 mm. Convert
using the current device units and accepted axis mapping. Quantize the
left and top outward toward smaller values, and the right and bottom
toward larger values, using the backend's supported grid or list. A
bound that clips only the margin is distinct from a bound that loses
selected content.

After all dependent writes, read back all four accepted edges and
the accepted axis resolutions. Keep requested selection, planned
device rectangle, accepted rectangle and delivered raster distinct.
Map preview and final raster using the respective accepted geometry
and measured pixel dimensions. Qualify coverage where read-back,
mapping or physical origin is uncertain. Offer a larger supported area
or known full-frame capture when possible, and report a shortfall before
promising full coverage. Phase 0.5 found visible offsets between routes
despite closely matching read-back, so a physical fixture remains part
of acceptance. [Geometry findings](feasibility/SCANNER-GEOMETRY.md),
[measured route offset](feasibility/PHOTO-QUALITY.md#backend-comparison-tone-precision-and-color)

## Frame completion and active job files

Phase 1.3 implements this path in the worker, controller and job store.
The [capture implementation](SCAN-CAPTURE.md) documents the source format,
file leases, production limits and verification.

After `sane_start()`, read actual frame parameters. Keep dimensions
or unknown height, packing and channel/plane layout, bits per sample,
byte order, stride and accepted X/Y DPI in the page metadata. Read
frames incrementally. A frame's EOF closes that frame only. Continue
as required by the frame sequence. For unknown height, count complete
scanlines from delivered bytes. Validate supported layouts, plane
completeness, matching dimensions and depth, padding, byte counts and
arithmetic overflow before accepting a page. Report unsupported or
inconsistent layouts explicitly. [SANE frame parameters](https://sane-project.gitlab.io/standard/api.html)

Write bulk image data into a private, disk-backed job directory. Keep
each in-progress file private to its writer. Close and check the file
before sending an explicit page-complete event carrying its job and page
identifiers, metadata and byte count. The controller validates the file
scope, layout and exact length off the GUI thread before the store
publishes the page. A current, successful completion plus validation
is required. EOF, progress and a normal process exit are insufficient
on their own. Files associated with stale requests are never published.

### Resource budget and local storage

- Use fixed-size reads and writes and bounded queues. Start with I/O
  blocks up to 1 MiB and at most two pending blocks per handoff.
  Keep a small, separately limited preview cache. Calculate checked
  byte sizes from stride, height or a running row count. Verify
  working-set requirements for transforms and encoders. Use bounded
  strips or tiles, including overlap when needed for resampling, and
  spill intermediate data to disk when appropriate. Keep the original
  on disk once and pass references between components.
- Choose a local disk-backed job location. Check free space for the
  expected capture and scratch files when estimates exist, and enforce
  limits during every write, including jobs with unknown height.
  Surface disk-full, quota, short-write and I/O errors. Avoid implicit
  downsampling or bit-depth reduction to fit resources. Validate
  aggregate controller, worker, processing and export memory on an
  8 GB system, including page cache and driver allocations. The
  application bounds its own buffers. Driver memory and storage
  latency still require measurement.
- Use an application-owned private root, per-instance and per-job
  directories with owner-only access, and owner-only files. Create
  paths exclusively, reject symlinks and path traversal, and check
  file type and ownership when reopening. Keep a liveness lock for the
  app and any worker still accessing the instance. Acquire the lock
  before using any job path. At startup, clean only verified app-owned
  stale directories after acquiring exclusive access to their lock.
  Keep active instance files and user-selected exports outside the
  cleanup set.
- Release temporary files and memory after successful export or
  explicit discard. Preserve validated source pages on recoverable
  capture or export failures. Export via a temporary file at the
  destination and commit the completed output before reporting
  success. Crash cleanup deletes stale job files through ordinary
  filesystem operations.
- Keep settings and explicitly stored profiles separate from job
  files, using `QSettings` and XDG-conformant locations. Image
  processing, storage and export are local. A network scan contacts
  the selected scanner through its configured local-network backend.

## Photo quality and color

- Offer all resolutions supported by the selected backend in the
  current mode, including those above 1200 dpi. Nominal DPI describes
  the sampling setting. Convey limits or rejected settings without
  substituting a lower-quality configuration implicitly.
- Preserve native sample depth, including 16 bits per channel, and
  carry source depth separately from working and export precision.
  Keep source samples in their delivered precision. Use higher
  precision for enabled transforms, such as floating-point resampling
  and color conversion, with explicit final rounding. Label any
  8-to-16-bit expansion as a conversion.
- Provide histograms and clipping indicators as diagnostics and keep
  automatic tonal correction outside the workflow. Preserve applicable
  ICC profiles and distinguish an uncharacterized input from a
  positively identified profile. Keep the original untouched and
  perform configured color transforms in the image pipeline. Validate
  profile association and preserve the applicable source or output
  profile when exporting. Defer IT8 calibration until established
  reflective targets and corresponding reference measurements exist.
- Defer automatic oversampling and subpixel reconstruction. Keep
  multisampling as a later optional investigation. On the tested
  setup, 2400→1200 downsampling showed no repeatable advantage over
  native 1200 dpi. Averaging helped smooth areas but softened some
  edges. The repeats lacked sufficient two-axis sampling diversity.
  These data describe the tested scanner, routes, settings and prints.
  [Photo-quality evidence](feasibility/PHOTO-QUALITY.md)

## Dependencies and delivery

| Need | Decision and phase |
| --- | --- |
| Core application and scanner access | Build C++20 with CMake and Ninja. Use Qt 6 Core for control and the headless worker, Qt 6 Widgets for the UI, and direct libsane for device access. Keep KSaneCore as a development comparison probe. SANE already supplies backend transport. |
| Image operations | Use Qt image types for bounded display data and C++ for the working pipeline. Adopt a dedicated processing library only if later measured precision or performance requires one. |
| ICC transforms | Use Little CMS 2 when implementing color management in phase 4. Keep transforms in the image layer with bounded 16-bit or floating-point buffers. Its device-profile and transform functionality justifies a focused dependency. [Little CMS API](https://www.littlecms.com/LittleCMS2.16%20API.pdf) |
| Raster export | Use LibTIFF in phase 4 for scanline or strip output with native precision and metadata. Start with Qt's PNG and JPEG support where it meets verified depth, metadata and memory needs. Select an incremental codec only where those checks require one. [LibTIFF writing API](https://libtiff.gitlab.io/libtiff/functions/TIFFWriteScanline.html) |
| PDF | Evaluate Qt's PDF facilities in phase 6 for page size, multi-page output, compression, metadata and precision. Add a separate library only if the existing facilities miss a required capability. |
| Tests and distribution | Use CTest and focused Qt Test coverage as implementation grows. Choose supported library versions with reproducible builds. Verify host SANE backend compatibility, Qt plugins and redistribution obligations for the phase 9 AppImage. |

The application has no Python runtime dependency. The Python and shell
photo probes and the alternative Qt/KSaneCore probes are development
tools. The production worker has no KSaneCore or Qt Network
requirement. Product distribution follows the
[third-party notices process](../THIRD_PARTY_NOTICES.md).

## Outstanding technical and hardware checks

These checks remain open for the product. A successful feasibility
probe covers only its recorded scenario.

| Phase | Check and required evidence |
| --- | --- |
| 1.2 | Validate direct open and discovery on representative configured USB and local-network scanners, including offline access, active/inactive options, reloads, inexact values and backend-specific constraints. |
| 1.3 hardware follow-up | Confirm the native 16-bit path and delivered scan geometry on a representative physical scanner after agreeing on a targeted check. Virtual and controlled coverage is recorded in the [phase 1.3 verification](SCAN-CAPTURE.md#verification). |
| 9 | Verify end-to-end memory and disk use under load on an 8 GB system, including page cache and driver allocations. |
| 1.4 hardware follow-up | Confirm behavior across representative backends, actual device disconnects, uninterruptible kernel operations and independently surviving driver helpers. The [phase 1 acceptance report](PHASE-1-ACCEPTANCE.md) records the virtual, controlled and physical checks. |
| 3.1 follow-up | Complete the owner's visual and functional acceptance. See the [image view checks](IMAGE-VIEW.md#verification) for the automated coverage. |
| 3.2 | Verify physical preview-to-capture alignment and coverage with a measured reflective flatbed fixture at relevant DPI, sources and routes. Validate margin, edge clipping, incomplete read-back and pixel-unit mappings. |
| 3.3 | Verify image diagnostics and complete phase 3 milestone acceptance. |
| 4 | Verify native 16-bit preservation through capture-to-export, profile association, known ICC transforms, profile and DPI round trips, unsupported-format reporting, histograms and clipping indicators. Defer IT8 characterization to phase 7 if suitable calibrated references become available. |
| 5 | Verify optional deskew, retention of corners and precision, unmodified output when disabled, and working-set limits on large scans. |
| 6 | Check PDF page sizes, resolution, page order, profile/compression behavior and failure cleanup on multiple pages. |
| 7 | Revisit multisampling or other deferred photo methods only with justified comparison data and suitable hardware or reference targets. |
| 8 | Verify real ADF and duplex sequencing, side order, variable page lengths, jams, empty feeders, cancellation and retention of completed pages. |
| 9 | Verify AppImage startup and backend loading across supported distributions, host SANE ABI and configuration, USB permissions, local-network discovery and access, Qt platform and image plugins, and redistribution compliance. Verify Active Job Store support on target cache filesystems and mounts, including the current filesystem allowlist and path, locking, and ownership checks. |

The [Phase 1 subphases](ROADMAP.md#phase-1--scanner-engine) assign
the scanner-engine work before UI and export implementation.
