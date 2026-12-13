# Scan cancellation and reconnection

Phase 1.4 adds cooperative scan cancellation with worker escalation and
direct reconnection to a known device. The controller API runs on its
owning Qt event loop. Device and filesystem work remain in the worker
or in background tasks.

## Cancellation and publication

Call `ScannerController::cancelCapture()` while a capture is pending.
The first accepted request determines the outcome and immediately bars
publication. Further requests during cancellation share that outcome
and deadline. The controller reports `Capture::Error::Cancelled` with
the original capture ID. A previously delivered `PageRef` remains
readable for as long as a caller holds it.

During preparation or validation, the controller completes cancellation
locally. A preparation or validation task can finish in the background
with its own job lease. Its callback checks the session, capture ID and
phase before changing state. Releasing the last lease schedules cleanup.
During acquisition, the controller enters `Cancelling` and sends
`cancel-capture` with a fresh request ID and the original
`capture-request` in the data object. A matching `capture-cancelled`
reply carries a boolean `connected` in its data and acknowledges
quiescence of the worker's capture. The controller discards progress
and completion for that capture while waiting for the reply, even if a
completed spool file has already been produced. Version 1 peers should
use the controller and worker from the same build.

The device executor owns the handle. It can expose that handle to one
auxiliary `sane_cancel()` call during `sane_start()` or `sane_read()`.
Both calls must return before the device executor may continue, close
the handle, or start a new acquisition. An accepted request also
prevents entry into later start and read calls, including a subsequent
frame. The worker acknowledges only after the acquisition returns and
the writer lease is released. A driver can block before it observes
cancellation, inside the cancellation call, or while finalizing. The
controller supervises those cases independently of the driver.
[SANE cancellation contract](https://sane-project.gitlab.io/standard/api.html#sane-cancel)

## Deadlines and process exit

| Stage | Default and effect |
| --- | --- |
| Process launch, handshake and partial protocol frame | 5 s, 3 s and 2 s respectively. The partial-frame deadline measures a single unfinished control frame. |
| Device open and option initialization | 30 s to open and 15 s to initialize options. The worker reports device open separately from the capability snapshot. |
| Job preparation and data validation | 30 s each. A local timeout ends that capture and discards any later task result. |
| Acquisition | 120 s of inactivity, renewed only by an increasing spooled byte count. The elapsed duration of a continuously progressing scan is unrestricted. Ping replies have their own request IDs and leave this deadline untouched. |
| Cooperative cancellation | 2 s. If the worker stays busy, send termination and wait another 500 ms before forcing process exit. |
| Shutdown | 2 s for acknowledgement and exit, then termination with the same 500 ms grace period. |
| Exit confirmation after forced termination | After 2 s, report `workerExitUnconfirmed` if the worker has yet to exit. Continue to hold the active lease and observe the process asynchronously. |

Acquisition inactivity uses the same cancellation path with a timeout
outcome. If the worker acknowledges, the controller shuts it down
orderly before making the connection eligible for recovery. A process
failure or an escalation also leaves the attempt terminal before
reconnection. Cleanup of possible worker-owned data waits for observed
exit. Job locks protect files still held by surviving owners.

Linux can defer termination while a task is in an uninterruptible
kernel wait. The controller keeps an unconfirmed worker unsettled and
prevents a replacement from starting. Termination targets the
supervised worker. An independently surviving backend helper can still
hold a device or inherited job lease. The application preserves those
leases and relies on a fresh open and capability snapshot to establish
device readiness. [Qt process supervision](https://doc.qt.io/qt-6/qprocess.html)

## Reconnection

Call `ScannerController::reconnect()` to reopen the last device for
which an open was attempted. A successful explicit close forgets that
device. Reconnection requested during worker termination waits for the
old process's exit notification. If a worker is still ready, the
controller first shuts it down. A backend capture I/O error invalidates
the current device session because it can indicate device loss.

A replacement starts with a new session identifier, restarts request
numbering and discards previous descriptor generations. The controller
opens the known device directly and fetches fresh options. Worker
`Ready` means the protocol handshake has completed. Device
`Connected` follows a successful open and capability snapshot. An
unavailable device leaves the worker ready and the device disconnected.
Recovery is explicit, uses the last known identifier, and leaves
capture retries and option changes to the caller.
