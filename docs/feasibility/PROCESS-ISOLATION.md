# Phase 0.3 — Process isolation and local IPC

**Recommendation at the end of phase 0.3.** Manage an on-demand scanner worker with
asynchronous Qt 6 `QProcess` and use its stdin and stdout for bounded
control messages. For large scan payloads, prefer private per-job files
written and read in blocks. Keep a credit-based pipe stream as an option
for previews or workloads that benefit from immediate consumption. The
final decision is recorded in the [accepted architecture](../ARCHITECTURE.md#worker-lifecycle-and-control-protocol).

## Probe setup

The [probe sources](../../probes/process-isolation) use two Linux x86_64
processes, Qt 6.10.2, and a synthetic worker. The controller drives
`QProcess`, timers and local socket notifications from `QEventLoop`. Its
worker may block on commands or transport. The console probe verifies a
completed file in bounded reads after the asynchronous worker session.
Production file I/O and validation belong off the GUI thread.

Each bulk run verifies the exact byte count and compares every sample with
the fixture. The generator produces packed little-endian 16-bit samples,
including values with distinct high and low bytes. Each 256 KiB block starts
with its ordinal to detect dropped, repeated, or reordered blocks. There
is no full-image allocation or text encoding.

The worker sends a versioned ready message before the controller starts a
job. For the pipe and socket comparisons, the controller grants the next
block only after verifying the current one. The Unix socket carries payload
only, with control and acknowledgments still on the process pipes. For
files, the worker creates a new file under a private temporary directory,
writes in blocks, and reports increasing bytes written. Closing the file
and sending completion enables validation by the controller. Temporary
spool data is discarded after each probe.

## Lifecycle results

| Scenario | Observed result |
| --- | --- |
| Start and handshake | `QProcess::started` preceded the worker's `READY 1`. Successful jobs reached ready in 5–6 ms from the controller's start call. |
| Cooperative cancellation | The controller sent `CANCEL` while the synthetic job was waiting for work. The worker acknowledged and exited normally, with zero image bytes and a cancelled result. This completed within the same millisecond on the probe clock. |
| Blocked worker and timeout | The worker acknowledged entering a stall and ignored `SIGTERM`. The 350 ms inactivity timer initiated cancellation, followed by a 120 ms cooperative grace period and an 80 ms termination grace period. `QProcess::kill()` ended the worker. From cancellation to exit took 203 ms. The controller recorded 55 ticks from its 10 ms timer over the 559 ms run, with an 11 ms maximum recorded interval. |
| Backpressure and restart after timeout | The next worker completed a 1 MiB job. The controller withheld its first acknowledgment for 75 ms and received no additional payload during that pause. |
| Unexpected exit and partial data | The worker aborted after delivering 393,216 bytes of an expected 1 MiB. The controller observed `CrashExit` before completion and rejected the partial data. A fresh worker completed the next 1 MiB job. |
| Incomplete file with a success claim | A worker exited normally and sent its completion message after writing only 256 KiB of a 1 MiB job. The controller rejected the file size and reported an error. |
| Parent lost while worker blocked | The synthetic controller exited without running destructors. A test observer adopted and reaped the worker and verified that it died from Linux's configured parent-death signal (`SIGKILL`). The worker arms the signal and checks its expected parent PID immediately afterwards. |

These intervals are probe settings, not proposed device defaults.
`QProcess::started` means the executable has launched. The protocol
handshake independently establishes worker readiness. In the probe, the
deadline labels distinguish a failed or delayed launch, a missing handshake,
and inactivity after the handshake. No physical device connection or
initialization was involved. [QProcess](https://doc.qt.io/qt-6/qprocess.html),
[Linux parent-death signal](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html).

## Transport measurements

One run per row. Elapsed time spans process launch through payload
verification. The file figures include writing, closing, and reading
the temporary file. The temporary directory was on tmpfs, and the probe
does not call `fsync`. RSS is the process high-water mark, with the
worker sampled at completion. It includes the libraries and excludes
filesystem cache and kernel buffers.

| Payload | Transport | Elapsed | Effective rate | Controller peak RSS | Worker peak RSS |
| --- | --- | ---: | ---: | ---: | ---: |
| 64 MiB | Process stdout pipe | 28 ms | 2,286 MiB/s | 19,244 KiB | 19,676 KiB |
| 64 MiB | Unix socket | 20 ms | 3,200 MiB/s | 20,416 KiB | 20,140 KiB |
| 64 MiB | Temporary file on tmpfs | 33 ms | 1,939 MiB/s | 20,660 KiB | 20,104 KiB |
| 256 MiB | Process stdout pipe | 85 ms | 3,012 MiB/s | 20,032 KiB | 19,828 KiB |
| 256 MiB | Temporary file on tmpfs | 104 ms | 2,462 MiB/s | 20,036 KiB | 19,476 KiB |

Process RSS stayed between roughly 19 and 21 MiB in these runs even as
the payload quadrupled. The file case additionally consumed space in
tmpfs up to the file size. The numbers characterize the probe and do not
establish a performance ranking on other machines, filesystems, or actual
scan workloads. The Unix socket was measured at 64 MiB only.

## Recommended design and remaining work

| Area | Recommendation |
| --- | --- |
| Process management | Start the worker on demand. Use signals for spawn, output, failure and exit. Give the worker its own protocol handshake and close the command pipe on normal shutdown. Launch from a thread whose lifetime matches worker ownership. Linux parent-death notification covers loss of that owner, with EOF handling as an orderly fallback. |
| Control IPC | Keep versioned, length-bounded messages on process pipes and reserve stderr for bounded, privacy-safe diagnostics. Use job identifiers, validate message order and sizes, and ignore events from superseded jobs. The probe caps control lines at 64 bytes. Any streaming extension needs explicit framing and send credits so the Qt read buffer cannot silently grow with the full image. |
| Bulk data | Use a private job file for large or multi-page data when disk space allows. It separates payload backpressure from the control stream and allows the application to consume pages incrementally. Verify expected length, dimensions, stride, bit depth, and explicit job completion before accepting a page. Report filesystem errors and discard partial output. Use disk-backed storage when a tmpfs payload would undermine the RAM budget. |
| Alternatives | Unix sockets give a separate binary stream and explicit receive-buffer sizing but add endpoint lifetime, permission and shutdown handling. Keep them available if a second live stream proves useful. Shared memory could reduce transfer copies but needs lifetime, synchronization, and partial-write recovery. No shared-memory prototype was needed for the observed transfer costs. |
| State and completion | Use `Disconnected → Connecting → Ready → Scanning`. Within connecting, distinguish launch, worker readiness, device open, and option initialization. A user stop moves the job to `Cancelling`. Failure leads to `Error` and recovery requires a confirmed fresh connection. Only a completion message for the current job plus validated data can finish a page successfully. A progress value or a normal process exit cannot finish it on its own. |
| Timeouts | Separately budget launch, worker handshake, device connection and initialization. During a scan, reset a stage-appropriate idle deadline only on meaningful advancement, such as verified payload or changed device state. Keep warm-up and slow-scan behavior in mind when setting those limits. A slow job can continue indefinitely while progress remains valid. |
| Cutoff and recovery | Mark the current job as cancelled or failed before requesting cooperative cancellation. After bounded grace, escalate to process termination and forced kill, and observe actual exit asynchronously. Start a fresh worker after the old one exits and reopen the device. Preserve previously validated pages where applicable. Hardware may need time to recover, so report availability separately. |
| Memory and cleanup | Use bounded receive and write buffers with one owner for each block. Prefer private per-job directories, promptly release completed or discarded job data, and verify liveness and ownership before cleaning stale jobs. Host buffers, worker buffers, kernel queues, and file cache all count toward real resource use. |

The probe does not establish hardware or kernel-driver cancellation
behavior, device reconnect delay, behavior in uninterruptible kernel
sleep, or a method for terminating driver-spawned subprocess trees.
`QProcess` destruction can block while it waits for its child, so do not
make the GUI depend on destruction of an active worker. The probe also
leaves socket loss mid-frame, cancellation during a live transfer,
malformed protocol inputs, an independently injected startup failure,
disk exhaustion, disk-backed latency, concurrent-instance cleanup after
host loss, and operation under memory pressure for targeted later checks.
No scanner was accessed. [QProcess lifecycle](https://doc.qt.io/qt-6/qprocess.html),
[QLocalSocket buffering](https://doc.qt.io/qt-6/qlocalsocket.html),
[Linux pipe behavior](https://man7.org/linux/man-pages/man7/pipe.7.html).

## Reproduce

Build with C++20, CMake, Ninja, Qt 6 Core and Qt 6 Network. Linux must
allow private Unix-domain sockets and the parent-death and subreaper
operations used by the synthetic lifecycle test.

```bash
PROBE_BUILD=$(mktemp -d)
cmake -S probes/process-isolation -B "$PROBE_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$PROBE_BUILD"

PROBE_CONTROLLER="$PROBE_BUILD/probe-controller"
PROBE_WORKER="$PROBE_BUILD/probe-worker"
TMPDIR="$PROBE_BUILD" timeout --kill-after=2s 12s "$PROBE_CONTROLLER" "$PROBE_WORKER" lifecycle
for scenario in 'pipe 64' 'socket 64' 'file 64' 'pipe 256' 'file 256'; do
    read -r transport size <<< "$scenario"
    TMPDIR="$PROBE_BUILD" timeout --kill-after=2s 12s "$PROBE_CONTROLLER" "$PROBE_WORKER" "$transport" "$size"
done
```

The lifecycle command fails if any of its checks fails. A transport run
succeeds only when the full payload has been validated. Remove the
temporary build once the results have been recorded.
