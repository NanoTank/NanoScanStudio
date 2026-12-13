# Preliminary architecture

This design records preferences and hypotheses for phase 0. Phase 0.6
records the accepted decisions and remaining limitations after the
[feasibility work](ROADMAP.md). The [requirements](REQUIREMENTS.md)
govern product behavior.

## Project identifiers

| Item | Identifier |
| --- | --- |
| Product | NanoScan Studio |
| Repository | `NanoTank/NanoScanStudio` |
| Application executable | `nanoscanstudio` |
| Proposed scanner worker | `nanoscanstudio-worker` |
| C++ namespace | `NanoScanStudio` |
| Application ID | `io.github.nanotank.NanoScanStudio` |

## Proposed responsibilities

- **Application.** A Qt 6 Widgets GUI handles profiles, device selection,
  preview and physical selection, job controls, and export. Start the GUI
  before attempting device communication. Run long image operations outside
  the GUI thread and keep progress updates responsive.
- **Scanner worker.** A separate process is preferred to contain backend
  hangs and crashes. Start it as needed. The worker would open devices,
  enumerate and modify capabilities, and capture preview and full-resolution
  data. Design the boundary to support later feeder and duplex sequencing.
- **Scan jobs.** A short-lived job manages capture state, preview and original
  images, and optional temporary pages. Separate stopping capture from
  discarding the job. Preserve pages already delivered to the application
  through recoverable worker or feeder failures. Release resources when a
  job is saved or discarded.
- **Geometry and image pipeline.** Track selected regions in physical
  coordinates and convert to device units at the scanner boundary. Validate
  capabilities and accepted coordinates before capture. Track pixel format,
  bit depth, resolution, and color profile from capture through export.
  Evaluate bounded buffering, streaming, and temporary files to keep peak
  resource use low. Apply explicitly selected corrections to original data
  and minimize resampling.
- **Settings and temporary storage.** Prefer QSettings and XDG-conformant
  locations. Keep durable preferences, profiles, and known device records
  apart from job data. Investigate private per-instance job directories and
  ownership or liveness checks before stale-job cleanup. Verify safety when
  instances start or terminate concurrently.

## Technology preferences

| Area | Candidates and decisions |
| --- | --- |
| Language, UI, and build | C++20, Qt 6 Widgets, CMake, and Ninja. Establish supported versions after feasibility testing. |
| Scanner access | Compare direct SANE/libsane with KSaneCore. Measure feature coverage, behavior and integration cost with the same test cases. The choice is open. |
| Image processing | Consider OpenCV for operations where it meets quality and resource targets. |
| Color management | Evaluate Little CMS 2 for ICC handling and color transforms. |
| Image export | Evaluate LibTIFF for high-precision TIFF and Qt image libraries for suitable formats. Verify actual bit depth, DPI metadata, and profile handling. |
| PDF export | Evaluate Qt or a specialized library against page geometry, resolution, compression, multi-page output, and licensing. |
| Automated checks | Consider Qt Test, CTest, and selected GitHub Actions checks as implementation begins. |

Keep only dependencies that satisfy a demonstrated need. Python runtime
dependencies, Electron, browser-based UI, CUDA, mandatory GPU acceleration,
cloud services, external APIs, and project-specific hardware drivers are
outside the planned architecture.

## Open decisions and risks

| Risk or decision | Evidence to collect |
| --- | --- |
| Scanner interface and device discovery | Compare opening a known device directly, discovery latency, option dependencies, access to native image data, cancellation behavior, and variance across backends. |
| Process boundary, IPC, and cancellation | Compare local IPC and image transport approaches against throughput and peak memory. Demonstrate timeouts, cooperative cancellation, safe recovery from a blocked or crashed worker, incomplete data handling, and subsequent reconnection. |
| Capability and geometry reliability | Check units, ranges, rounding, read-back, and actual captures. Document device or backend limitations, including scan area loss and misleading resolution or bit-depth claims. |
| Preview, deskew, and precision | Measure whether proposed transforms preserve usable detail, dynamic range, color profiles, and uncropped coverage. Verify that preview and final capture stay aligned. |
| Export and resource limits | Check available library versions, output precision, memory use on an 8 GB system, disk pressure, and metadata preservation across target formats. |
| Temporary file lifecycle | Verify restrictive access, failure cleanup, concurrent instance safety, and behavior after a crash. |
| Distribution and licensing | Check candidate licenses and redistribution obligations, especially when bundling transitive dependencies or packaging an AppImage. |

The [roadmap](ROADMAP.md) specifies when to gather evidence for each phase.
Later format and processing decisions may depend on measurements made during
their implementation phases.

Phase 0.2 recorded direct SANE as the leading candidate based on access to
native frames, status codes, and session defaults. Both approaches passed
the tested known-device and 16-bit virtual scenarios. A final choice is due
in phase 0.6. [Comparison and measurements](feasibility/SANE-VS-KSANECORE.md)

The phase 0.3 probe kept its Qt event loop responsive during a worker
stall and recovered after forced termination and unexpected exit. It
favored asynchronous QProcess control over process pipes and private job
files for large payloads, subject to disk-backed and hardware validation.
[Process isolation and IPC findings](feasibility/PROCESS-ISOLATION.md)

The phase 0.4 probe retained the selection in physical coordinates and
checked each planned rectangle against the backend's accepted edges.
The virtual capture confirmed the coordinate-to-raster estimate. Physical
flatbed coverage still requires hardware validation.
[Scanner options and geometry findings](feasibility/SCANNER-GEOMETRY.md)
