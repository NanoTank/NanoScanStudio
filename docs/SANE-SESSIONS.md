# SANE sessions and dynamic options — Phase 1.2

The scanner worker uses the host's libsane library. Its private device
thread owns the SANE lifetime and the open handle. Initialization,
discovery, opening, option access, closing and release run serially
on that thread. The worker's pipe loop continues handling control
messages while a driver call blocks. Closing the worker queues device
cleanup on the same thread. If the driver prevents cleanup from
finishing, the existing shutdown deadline stops the process. After
orderly SANE release and the terminal control reply, the worker exits
without running process-global backend exit hooks. The hardware probe
observed an exit-time crash after a valid terminal reply. A synthetic
hook exercises this boundary. Driver stdin and stdout are separate
from the control pipes. The controller
discards child diagnostics and surfaces typed outcomes and numeric
SANE status codes.

## Device requests

Use the [headless controller](SCANNER-ENGINE.md) to start the worker.
`discoverDevices()` invokes enumeration explicitly. `openDevice(id)`
uses the opaque ID directly, including an ID remembered by the caller.
Discovery is unnecessary before opening. One device operation can be
in flight, with control pings handled independently.

Worker readiness is separate from the device states `Disconnected`,
`Connecting`, `InitializingOptions`, `Connected` and `Closing`.
After the backend opens a handle, the worker reports that transition
before building the first descriptor snapshot. If that first snapshot
fails, the worker closes the handle. `closeDevice()` releases the
handle and libsane on the device thread before reporting completion.
The worker remains available and initializes libsane again when needed.

The default connection deadline is 30 s for discovery and opening.
Opening success starts a separate 15 s first-options deadline. The
same configurable 15 s setting bounds later option operations and
device close. A deadline failure invalidates that worker attempt and
prevents late replies from being published. Error categories distinguish
backend initialization, unavailable devices, busy or denied access,
invalid operations, stale generations and resource limits. A failed
direct open preserves the SANE status, since some backends use the same
status for an unknown identifier and an unreachable device.
[SANE operations](https://sane-project.gitlab.io/standard/api.html#operations)

## Option snapshots and changes

`listOptions()` returns an ordered snapshot, including group markers,
internal names, titles, descriptions, native type and unit codes, byte
sizes, capability bits, and range, quantization or list constraints.
The entries expose active, readable, writable and automatic capabilities.
Supported values include booleans, strings, signed integer and 16.16
fixed-point words, and numeric arrays. Fixed-point values and constraints
travel as raw signed words. An unknown type retains its descriptor
without speculative access. Missing descriptor slots remain in the
snapshot as unavailable, without renumbering later options. A read
attempt carries its SANE status. Inactive and hardware-only options
remain visible.

Identifiers, internal option names and SANE string values use a reversible
one-to-one byte mapping to Qt strings. Display text uses UTF-8 when valid.
Device identities and option values travel in control replies only.
Keep this data out of diagnostic logs.

Send `setOption()` with the worker session ID, snapshot generation and
descriptor index, and choose a value, automatic mode or button
activation. The worker rejects an outdated generation and compares the
current descriptor with the published one before writing. It checks
access, action and native value shape, then lets the backend apply its
constraints. Numeric arrays must match the native element count. A change
returns the requested value, the backend-returned value and the separately
read accepted value when available. It keeps `INEXACT`, `RELOAD_OPTIONS`
and `RELOAD_PARAMS`, and increments the parameter revision on
`RELOAD_PARAMS`. A submitted write refreshes descriptors and readable
values. A successful refresh publishes a new generation and a failed
refresh invalidates the old one. Refresh errors following a write are
available separately from the write status.
[SANE option control](https://sane-project.gitlab.io/standard/api.html#sane-control-option)

Geometry edges and shared or axis-specific DPI controls are ordinary
backend options. Physical coordinates, coverage projection and preview
remain phase 3 work.

## Version 1 device messages

The [base framing](SCANNER-ENGINE.md#version-1-wire-contract) remains
in use. The additional commands are `discover`, `open-device`,
`close-device`, `list-options` and `set-option`. `open-device` carries
the opaque ID. `set-option` carries the generation, index and action.
A value write sends `set-option-part` frames followed by
`set-option-commit`. Automatic settings and buttons need only the
initial command.

`device-opened` separates handle opening from initialization.
`device-part` frames carry a result followed by `device-done`. Parts
carry the originating request ID, a consecutive byte offset, and up to
32 KiB of compact JSON bytes encoded as base64. This supports snapshots
and full option arrays spanning frames while keeping each message under
64 KiB. Each assembled transfer is limited to 4 MiB. The controller
validates reply structure and increasing snapshot generations before
publishing them. The model accepts at most 4,096 options or devices and
65,536 words in a numeric array. Frame and output queue limits from
phase 1.1 remain in place.

## Verification

```bash
ctest --test-dir build -L scanner-engine-1.2 --output-on-failure
```

The virtual backend tests cover explicit discovery, direct opening,
closing, missing devices, descriptor types and constraints, inactive
and read-only settings, inexact values and read-back, generation checks,
buttons, and submission of automatic settings. A test-only worker
interposer blocks connection and initialization independently, exercises
an array of 65,536 words, and confirms that backend stdout cannot corrupt
the control channel. The controller receives ping replies during blocked
device calls and detects the configured deadlines.

The opt-in `test-sane-session --hardware` check uses the normal SANE
configuration for a read-only discovery, open, capability snapshot,
and close. It reports aggregate counts without device identifiers.
It performs no option writes or acquisitions. Capture and frame
assembly belong to phase 1.3. Transfer cancellation and driver
recovery are deferred to phase 1.4.

The phase 1.2 suite and the directly affected phase 1.1 codec and
worker lifecycle checks passed. The controller and control codec
builds have no libsane symbols. The executable links the host library
only in the worker.

The final read-only hardware check completed discovery, open, descriptor
read-back, close and worker shutdown. It returned 12 descriptors and 8
current values. Five descriptors used mm or DPI units.
