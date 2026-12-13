# Scanner engine — Phase 1.1

The headless scanner engine consists of a reusable C++ controller, a
shared control-protocol codec, and the `nanoscanstudio-worker`
executable. The [accepted architecture](ARCHITECTURE.md) defines the
interfaces. Later protocol extensions cover [device sessions](SANE-SESSIONS.md),
[capture](SCAN-CAPTURE.md) and [cancellation and recovery](SCANNER-RECOVERY.md).

## Build and test

Use CMake 3.20 or newer, Ninja, a C++20 compiler and Qt 6.4 or newer.
Qt Core is the only Qt module required by the production targets.
The worker also requires the SANE development headers and host library.
Qt Test is required when `BUILD_TESTING` is enabled. The feasibility
probes remain independent CMake projects.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build -L scanner-engine-1.1 --output-on-failure
```

Set `-DBUILD_TESTING=OFF` for the controller, codec and worker alone.
The controller target is `nanoscan_scanner_controller`. The usual
worker location is alongside the executable using the controller.
Callers can configure another location and the deadlines.

## Controller and worker lifecycle

Call `start()` on the controller's Qt event-loop thread when the
worker is needed. The controller distinguishes `Starting` from
`Handshaking`. Only a matching `ready` message leads to `Ready`.
`ping()` queues a control round trip and returns its request ID when
accepted. Use `pingCompleted` to match a successful result.

`stop()` schedules shutdown and moves to `Stopping`. A ready worker
must acknowledge shutdown and exit normally before the controller
reports `Stopped`. During startup, the controller can close the
input pipe and accept a clean exit before readiness. A fault sets
`Failed` and exposes a fixed, typed failure code. The `settled`
signal follows process exit or failure to launch. Keep the controller
and its event loop alive through that notification for orderly
shutdown or restart.

Default deadlines are 5 s for process startup, 3 s for the handshake,
and 2 s to finish an incomplete frame. A shutdown has 2 s to complete,
followed by `terminate()` and then `kill()` after another 500 ms if
necessary. The frame deadline measures one incomplete frame and does
not restart on each received fragment. On Linux, the controller arms
the parent-death signal before executing the worker. The worker arms
it and verifies its parent again at entry. The worker uses nonblocking
pipes and Qt socket notifiers, and handles EOF on the command channel.
[Qt process lifecycle](https://doc.qt.io/qt-6/qprocess.html),
[Linux parent-death signal](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html)

## Version 1 wire contract

Each frame carries a four-byte unsigned big-endian body length followed
by 1 to 65,536 bytes of UTF-8 JSON. The body is a flat object with exactly
four envelope keys. The [device protocol extension](SANE-SESSIONS.md#version-1-device-messages)
adds a `data` object to the device message types that carry metadata.

| Field | Value |
| --- | --- |
| `version` | Integer `1`. An unsupported version ends the attempt. |
| `type` | One of the commands or replies below. |
| `session` | 32 lowercase hexadecimal characters. The controller generates a new session on each launch. |
| `request` | Integer from 1 to 4,294,967,295. Requests start at 1 and increase by one. Replies carry the corresponding request ID. |

| Command | Reply | Order |
| --- | --- | --- |
| `hello` | `ready` | First message, request 1, for version and session agreement. |
| `ping` | `pong` | After readiness. Each reply must match the oldest pending request. |
| `shutdown` | `stopped` | Last request after readiness. Earlier replies precede `stopped`. The worker flushes its replies and exits. |

The incremental decoder holds at most one incomplete body and its
length prefix. It handles fragments and multiple frames per read.
Invalid lengths, malformed JSON, invalid UTF-8, duplicate or extra
keys, and stale or out-of-order messages end the session. A pipe
closed mid-frame is a protocol failure. If a silent process stays
alive with a partial frame buffered, the frame deadline ends the
session. The process-exit event is observed separately from any reply.

The controller checks for at most 131,080 pending transport bytes in
either direction when reading or writing and limits callers to eight
pending pings. Shutdown can still be queued. The worker limits its
output queue to 131,080 bytes and reads in 8 KiB chunks. A peer that
exceeds a transport limit is disconnected. These limits apply to
application buffers and queue accounting. Qt allocations and operating
system pipe storage also contribute to memory use.

The protocol carries control metadata only. The controller publishes
fixed failure codes and discards child stderr. The implementation
does not relay paths, process error strings or raw protocol content
through diagnostics.

## Acceptance and follow-up

The phase 1.1 CTest suites exercise the production controller and
worker, a controlled synthetic peer, and the codec. They cover normal
startup, handshake and restart, launch failures, malformed and
oversized frames, fragmentation and coalescing, stale IDs, message order,
backpressure, partial frames, crashes, cooperative shutdown and forced
shutdown of a blocked worker. The parent-loss test keeps the worker's
input open while terminating its owner and verifies the worker's exit.

Both CTest suites passed on Linux x86_64 with GCC 15 and Qt 6.10.2.
The Release worker and static libraries were byte-identical across
the test-enabled build and a separate production-only build. The
worker linked Qt Core and the system C/C++ runtime at that milestone.

The tests cover failed launch and handshake expiration. They do not
inject a kernel stall before exec. [Phase 1.2](SANE-SESSIONS.md) adds
backend sessions and options. Capture, job files and real-device
interruption remain assigned to the later
[scanner-engine subphases](ROADMAP.md#phase-1--scanner-engine).
