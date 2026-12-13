# Phase 0.2 — Direct SANE vs. KSaneCore

**Recommendation at the end of phase 0.2.** Carry direct SANE forward as the leading
candidate for the scanner worker. Both paths opened known devices without
calling discovery and preserved the 16-bit RGB samples in the virtual
fixture. Direct SANE also gives the worker explicit control over session
defaults, native frame layout, buffering, and backend status. KSaneCore
remains a viable alternative for its option model, Qt signals, and image
assembly. Phase 0.6 [adopted direct SANE](../ARCHITECTURE.md#dependencies-and-delivery).

## Setup and method

- The probes ran on Linux x86_64 with C++20, Qt 6.10.2, KSaneCore 25.12.3,
  and a libsane runtime that reported 1.2.1 via `sane_init()`.
- The development packages `libsane-dev` and `libksanecore-dev` were absent
  from the system. Their headers were extracted into a temporary directory
  from package versions 1.4.0 and 25.12.3, respectively. Both probes linked
  to the existing shared libraries. The SANE probe exercised only API
  functions and types available in both versions.
- The virtual SANE configuration enabled only the `test` backend. Two
  configured backend routes to the same physical scanner were then opened
  with each API. The probes did not acquire an image from the physical
  scanner or use its feeder. The local device identifiers are omitted.
- Timing uses a monotonic clock. For each route, the first direct open
  occurred in a fresh process and the reopen reused the initialized library
  after closing the device. Discovery ran separately in a fresh process.
  Initialization starts at `sane_init()` or construction of `Interface`
  after creating the Qt event application. It excludes process launch
  and dynamic loading.

## Connection and initialization measurements

Times are milliseconds. Ready means the device is open and the probe has
collected the option summary. The direct SANE probe measures `sane_open()`
separately. KSaneCore's `openDevice()` includes option loading and
application of library defaults.

| Environment and operation | Direct SANE | KSaneCore |
| --- | ---: | ---: |
| Virtual backend initialization, options run | 0.037 | 0.036 |
| Virtual backend full discovery, two entries | 0.385 | 0.224 |
| Virtual backend ready, first open / reopen | 0.233 / 0.019 | 0.946 / 0.099 |
| Configured environment initialization, range across three runs | 0.080–0.084 | 0.083–0.133 |
| Configured full discovery | 11,818 | 11,721 |
| Physical route A ready, first open / reopen | 4,430 / 5,014 | 3,635 / 5,015 |
| Physical route B ready, first open / reopen | 2,661 / 57 | 2,664 / 55 |

Both discovery calls returned three entries with the normal scanner
configuration. List entries can represent multiple routes to the same
hardware. The test did not reset the device or operating-system caches
between runs. These are exploratory timings, so the first-open gap on
route A is insufficient to attribute a speed difference to the library.
Backend choice and connection state had a larger observable effect.

## Comparison

| Area | Direct SANE | KSaneCore 25.12.3 |
| --- | --- | --- |
| Initialization and discovery | Explicit library lifetime and status. Blocking `sane_get_devices(..., SANE_FALSE)` requests all available devices. | The first interface initializes SANE. `reloadDevicesList(AllDevices)` uses a thread and delivers a signal. A filtered mode also excludes devices classified as cameras or virtual devices. |
| Known device | `sane_open()` succeeded without prior enumeration for both physical routes and the virtual device. | `openDevice()` succeeded in the same scenarios. It still runs synchronously. Source review showed that discovery also supplies vendor/model labels and that opening attempts color, 8-bit, and 300 DPI defaults on the session. |
| Standard and backend-specific options | Enumerates native descriptors with capability flags and constraints. The real routes exposed source, mode, resolution, and geometry, with no active bit-depth control. | Standard options are available through named roles and backend options through lookups by internal name. The same standard controls were present. The list also includes library-generated controls such as page size, batch delay, and color inversion. |
| Dependent options | Setting the virtual read limit delivered `SANE_INFO_RELOAD_OPTIONS`. Reading descriptors again showed the dependent limit size become active. The API also indicates inexact values and parameters that need rereading. | The same virtual option became active and emitted `optionReloaded`. The library refreshes option metadata and values internally. Callers must still validate accepted values where geometry or quality is at stake. |
| Native image data and precision | `sane_get_parameters()` reported 16 bits per channel and `sane_read()` delivered 20,886 bytes of packed RGB for the 59 × 59 fixture. Direct reads can be streamed or buffered by the worker. | `scanImage()` returned a 59 × 59 `QImage::Format_RGBX64` after the completed-image signal. RGB uses 16 bits per channel. The extra 16-bit slot is storage padding for this format. Its scan path assembles a full image. |
| Progress | The probe computed progress from bytes read and the known frame size. It received 21 data chunks in the completed virtual scan. The worker must handle unknown frame sizes. | The completed fixture emitted three progress updates, including preparation and completion. The scan code also emits 100% on termination after cancellation or error. Consumers must use result and image signals when deciding whether a page completed. |
| Cancellation | After the first data chunk, `sane_cancel()` ended the virtual scan. The next read returned `SANE_STATUS_CANCELLED`, with 1,024 bytes received. | A stop request after the first data-progress signal ended the virtual scan without a completed-image signal. The final status was `NoError` and progress still reached 100%. The caller needs its own cancellation state. |
| Errors | An invalid virtual device returned `SANE_STATUS_INVAL`. A forced failure returned `SANE_STATUS_IO_ERROR`. Numeric status and backend messages remain available to the worker. | Invalid open returned `OpeningFailed`. The forced read failure reported `ErrorGeneral` without a completed image. The library distinguishes denied opens and provides messages, but groups multiple SANE failure codes into the same result. |
| Separate worker | Runs headlessly without a Qt event loop. The worker must implement the option, read and cancel lifecycle around backend blocking calls. | Ran with `QCoreApplication` and no desktop UI. Discovery and acquisition already use threads. The blocking open and backend calls still benefit from a separate process. |
| Dependencies | The probe links libsane, with the system's backend modules and their runtime dependencies. | Adds KSaneCore, Qt Core and Gui, and KF6I18n, while retaining libsane and its backend dependencies. No Widgets or KDE Plasma session was required in the probe. |

Both completed virtual scans produced the same RGB fingerprint
`3220243521400391507` using little-endian 16-bit RGB channel values
without Qt's extra storage slot. On each path, 2,970 samples had
different high and low bytes. The sample comparison therefore included
values that simple 8-to-16-bit byte replication cannot represent. This
fixture verifies the tested final-scan path. KSaneCore's built-in preview
path separately tries to reduce a configured 16-bit preview to 8 bits.

The method and interpretation follow the public SANE API and the
versioned KDE source. [SANE API standard](https://sane-project.gitlab.io/standard/api.html),
[KSaneCore API](https://api.kde.org/legacy/ksanecore/html/classKSaneCore_1_1Interface.html),
[KSaneCore 25.12.3 source archive](https://download.kde.org/Attic/release-service/25.12.3/src/ksanecore-25.12.3.tar.xz).

## Licensing and AppImage

The SANE distribution documents a linking exception for many backend
libraries, including the dispatcher. Individual backend licenses can differ.
KSaneCore's library sources offer LGPL terms, including LGPL-3.0-only as
an alternative in the core files. The reviewed source tree also includes
BSD-2-Clause and CC0-1.0 material. No packaging or license decision may
treat these upstream summaries as a complete inventory of an actual
bundle. [SANE licensing](https://sane-project.org/license.html),
[KSaneCore 25.12.3 source and licenses](https://download.kde.org/Attic/release-service/25.12.3/src/ksanecore-25.12.3.tar.xz).

Both approaches need a strategy for loading host-configured SANE drivers
and accessing USB and local-network scanners. A bundled dispatcher needs
compatibility checks with backend modules and their configuration paths.
Using the host dispatcher reduces bundled scanner components and requires
compatible host libraries on supported distributions. KSaneCore has the
same scanner deployment questions and adds its own Qt and KF6 runtime
requirements. Verify applicable licenses, notices, and corresponding
source for the actual distribution. Exclude proprietary vendor drivers
unless redistribution rights have been established. AppImage compatibility
is a future packaging check. [AppImage best practices](https://docs.appimage.org/reference/best-practices.html).

## Reproduce the probes

Use the [probe project](../../probes/sane-ksanecore/CMakeLists.txt) with a C++20
toolchain, CMake, Ninja, SANE development files, and Qt 6 and KSaneCore 6
development files. Build either probe independently with
`-DPROBE_SANE=OFF` or `-DPROBE_KSANECORE=OFF` to skip the other one.
For extracted headers and existing runtimes, set `SANE_INCLUDE_DIR`,
`SANE_LIBRARY`, `KSANECORE_INCLUDE_DIR`, and `KSANECORE_LIBRARY` to the
chosen include directories and shared libraries.

```bash
PROBE_BUILD=$(mktemp -d)
cmake -S probes/sane-ksanecore -B "$PROBE_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$PROBE_BUILD"

for probe in probe-sane probe-ksanecore; do
    for action in discover options image cancel read-error open-error; do
        SANE_CONFIG_DIR="$PWD/probes/sane-ksanecore/virtual" \
            NANOSCAN_PROBE_DEVICE=test:0 LC_ALL=C.UTF-8 \
            timeout --kill-after=2s 10s "$PROBE_BUILD/$probe" "$action"
    done
done
```

For real hardware, use the normal scanner configuration and supply the
known SANE name privately via `NANOSCAN_PROBE_DEVICE` when running
`options`. Run `discover` separately. Set a deadline for each process, keep
backend diagnostics private, and remove the temporary build when finished.
The image, cancel, and error scenarios target the virtual backend only.

## Remaining limits

Hardware image transfer, actual sensor precision, and hardware cancellation
were outside the physical-device checks. The virtual test covered one packed
RGB frame and cooperative cancellation. It leaves separate-plane, unknown-length
and incomplete frames, kernel or driver stalls, multi-page capture, and
cross-distribution packaging unverified. Phase 0.3 covers process isolation,
timeouts and recovery. Later phases cover physical geometry and optical quality.
