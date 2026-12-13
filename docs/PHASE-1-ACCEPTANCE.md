# Phase 1 acceptance — Scanner engine

The headless scanner engine completed software acceptance through phase
1.4. The milestone run used the production controller and worker,
the virtual SANE backend, and controlled protocol, driver and storage
fixtures. All four production CTest targets passed in one milestone run.

| Area | Acceptance evidence |
| --- | --- |
| [1.1 process isolation and control protocol](SCANNER-ENGINE.md) | The codec and lifecycle tests verified launch failures, handshake and partial-message deadlines, malformed and stale traffic, bounded control output, orderly shutdown, failed worker termination paths and parent-death handling. |
| [1.2 direct SANE sessions](SANE-SESSIONS.md) | The virtual backend verified direct open, separate capability initialization, dynamic descriptors, typed values, option reloads and stale references. Controlled faults verified open and initialization deadlines. |
| [1.3 capture and job storage](SCAN-CAPTURE.md) | The capture target verified 1-, 8- and 16-bit data, exact 16-bit samples, packed and planar RGB, unknown height and malformed payloads. Storage tests covered write and free-space faults, false completion, access permissions and active leases. The worker and controller peak RSS each changed by less than 0.1 MiB between 1 MiB and 64 MiB captures in the milestone run. |
| [1.4 cancellation and recovery](SCANNER-RECOVERY.md) | Tests cancelled during preparation, blocked start and read, transfer, a plane transition and validation. They exercised repeated requests, late success, ignored cancellation and termination, blocked `sane_cancel()`, worker crash and device loss. Successful direct reopen produced a fresh session and capabilities. An unavailable device remained disconnected. Earlier accepted pages remained readable. Partial jobs were discarded. |
| Inactivity and responsiveness | Increasing byte counts sustained a capture longer than its configured inactivity period. A stalled transfer timed out despite successful ping round trips. Controlled stalls left the controller event loop responsive. |

Reproduce the milestone run after building the production targets and
tests on a supported local filesystem.

```bash
ctest --test-dir build --output-on-failure
```

## Targeted hardware check

The opt-in `test-sane-session --hardware-capture` check uses the
existing SANE configuration to open a physical device, acquire a small
flatbed image, cancel a second acquisition and reopen the device.
It reports aggregate outcomes, keeps image files private, and applies
scan options only to the current session.

On the reachable physical scanner, the worker validated the first
flatbed capture. The second attempt was cancelled before the first
byte progress event. Its cooperative grace period expired, and the
controller ended the worker. A replacement opened the same device
directly, refreshed its capabilities, and closed it successfully.
Cancellation after observed byte transfer passed on the paced virtual
SANE backend. Cooperative cancellation on the physical backend remains
open.

## Open verification

- Confirm native 16-bit precision and measured raster alignment on
  representative physical scanners. Broaden device coverage to USB and
  local-network backends with different option sets and scan behavior.
- Verify cooperative cancellation during physical byte transfer, real
  device loss, uninterruptible kernel operations and driver-specific
  helpers. The controlled deadlocks and simulated I/O loss cover the
  engine's behavior when the worker or backend stalls.
- In phase 6, measure end-to-end memory and disk use under load on an
  8 GB system, including page cache, driver allocations and the later
  processing and export components. Exercise representative filesystem
  quotas, disk contention and storage latency.
- In phase 6, verify Active Job Store compatibility and its current
  filesystem restrictions. It accepts ext2/3/4, XFS, Btrfs, F2FS and ZFS
  at the configured cache location and rejects other filesystem types
  and symlink components. Validate the supported filesystem paths,
  ownership, locking, free-space and cleanup behavior across target
  distributions and mount layouts.
- In phase 6, verify distribution and packaging compatibility,
  including the host SANE ABI and backend configuration, USB
  permissions, local-network access and Qt plugin availability.
