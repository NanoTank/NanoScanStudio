# Roadmap and acceptance criteria

The phases below describe planned work. Acceptance is based on the
applicable [requirements](REQUIREMENTS.md) and [test strategy](TESTING.md).
Scope or sequencing changes after feasibility require agreement and a
documented rationale.

## Phase 0 — Foundation and feasibility

| Phase | Scope | Acceptance |
| --- | --- | --- |
| 0.1 | Establish the project and document its requirements, provisional architecture, licensing, and development rules. | The requested files are complete. Requirements and development rules agree across documents. The license text and SPDX identifier are correct. Privacy, whitespace, and Git status are checked. The initial commit and push are verified. No software tests or builds are required. |
| 0.2 | [Compare direct SANE/libsane with KSaneCore](feasibility/SANE-VS-KSANECORE.md). | Record results for equivalent device access, discovery, capability, image data, and cancellation scenarios. Identify coverage gaps and trade-offs for phase 0.6. |
| 0.3 | [Investigate process isolation, IPC, timeouts, cancellation, and recovery](feasibility/PROCESS-ISOLATION.md). | Demonstrate a responsive caller during a simulated blocked worker, report measured transport costs, and demonstrate recovery after timeout, cancellation, and worker exit. Record any backend-specific limits. |
| 0.4 | [Investigate scanner capabilities and physical scan geometry](feasibility/SCANNER-GEOMETRY.md). | Document option dependencies, units, read-back behavior, and measured coverage. Demonstrate outward rounding and a detectable response to requests that exceed device limits. |
| 0.5 | [Investigate photo quality](feasibility/PHOTO-QUALITY.md). | Compare actual detail, noise, reproducibility, and color using repeatable methods. Record whether each candidate in the [research requirements](REQUIREMENTS.md#research-and-exclusions) justifies further work, with evidence or an explicit reason for deferral. |
| 0.6 | [Decide on the architecture](ARCHITECTURE.md) and [accept phase 0](feasibility/PHASE-0-ACCEPTANCE.md). | Record the scanner interface and worker decisions with evidence, limitations, and agreed follow-ups. Define the scanner-engine subphases and complete the milestone checks. |

Phase 0.1 is limited to the project files and their verification. Runtime
code, dummy applications, package installation, scanner configuration
changes, real scans, benchmarks, generated test images, AppImages, and CI
workflows belong to later work as appropriate.

## Implementation and distribution

| Phase | Scope | Acceptance |
| --- | --- | --- |
| 1 | [Scanner engine, device management, and asynchronous communication](#phase-1--scanner-engine). | Accept each headless subphase below and verify the full scanner-engine workflow before starting the UI. |
| 2 | [Main application and native KDE-compatible interface](#phase-2--main-application). | Accept the window and desktop integration, then verify the asynchronous scanner workflow through the interface. |
| 3 | [Image display, interactive preview, and image diagnostics](#phase-3--image-views-and-preview). | Verify independent zoom and scrolling, physical selection retained through scans, coverage against a measured flatbed fixture or a reported shortfall, and correct diagnostics across supported bit depths. |
| 4 | Profiles, ICC color management, image formats, the Save dialog, high-quality export, and [handoff to an external application](#phase-4--external-application-handoff). | Exercise profile management and device compatibility. Verify ICC association and transforms and exercise PNG, TIFF, and JPEG exports, including native precision, DPI, and profile preservation where supported. Verify lossless handoff and button states. |
| 5 | Automatic deskew and optional corrections. | Verify automatic and manual correction, preview, preserved corners and bit depth, and the unchanged path with corrections disabled. |
| 6 | PDF options in the Save dialog and single-page and multi-page PDF export. | Verify physical dimensions, image fidelity, page management, and temporary job cleanup after saving or discarding. |
| 7 | Advanced photo digitization with demonstrated quality gains. | Reconsider deferred techniques only with repeatable evidence or, for IT8 calibration, appropriate reference data. Document benefits, costs and hardware limits before adopting a technique. |
| 8 | Automatic document feeder and duplex. | Verify sequencing, simplex and duplex capture on available hardware, and retention of completed job pages after cancellation or a recoverable feeder error. |
| 9 | Distribution, compatibility, and final quality assurance. | Check the supported environments, the 8 GB RAM test scenario, reproducible builds, and package licensing and source obligations. Measure startup under comparable conditions, including the owner's observation that phase 3.2 felt slightly slower while remaining satisfactory. Perform full quality checks before any explicitly authorized release. |

### Phase 1 — Scanner engine

| Subphase | Scope | Acceptance |
| --- | --- | --- |
| 1.1 | [Headless controller, worker launch and bounded versioned control protocol](SCANNER-ENGINE.md). | Build reproducibly with C++20, Qt 6 Core, CMake and Ninja. A controlled worker exercises handshake, asynchronous events, connection state and shutdown. Tests reject malformed, oversized, stale or out-of-order messages and demonstrate a responsive controller during failed launch, timeout and worker exit. |
| 1.2 | [Direct libsane device sessions and dynamic options](SANE-SESSIONS.md). | Open remembered devices directly where supported and discover only on explicit request. Distinguish offline and unsupported devices. Verify typed capabilities, read/write availability, constraint changes, inexact setting results and read-back on a virtual device and representative available hardware. Expose geometry data to phase 3. |
| 1.3 | [Bounded capture, validation and private job storage](SCAN-CAPTURE.md). | Acquire and validate pages on the virtual backend, including 16-bit data, unknown height and multipart layouts that the backend can produce. Exercise malformed or incomplete frames, disk faults and exhaustion with controlled inputs. Document real native 16-bit hardware coverage separately. Verify that working memory stays bounded as payloads grow, only validated pages are published, and stale-job cleanup preserves active instances. |
| 1.4 | [Cancellation, timeouts and recovery](SCANNER-RECOVERY.md). | With a controlled worker and available real devices, exercise cancel during transfer, disconnect, stalled driver, unexpected exit, and successful reopen after the device becomes available. Reject late completions, remove partial data, and retain previously accepted pages. Record any untested driver or hardware scenario. |

Each subphase has its own focused verification, documentation, commit,
push and artifact cleanup. The [phase 1 acceptance report](PHASE-1-ACCEPTANCE.md)
covers the combined scanner engine. The Qt Widgets window belongs to phase 2,
physical preview selection to phase 3, format export to phases 4 and 6,
and ADF and duplex delivery to phase 8.

### Phase 2 — Main application

| Subphase | Scope | Acceptance |
| --- | --- | --- |
| 2.1 | [Qt Widgets main window, independent view tabs, permanent action bar, and native desktop integration](MAIN-WINDOW.md). | Verify startup without discovery, stable actions across tab switches, independent zoom entry, compact and expanded layouts, keyboard operation, theme and display scaling, saved window state, and English and German text. Keep a Release build for the project owner's visual acceptance. |
| 2.2 | Connect the main window to the scanner engine and implement the capture and result lifecycle. | Verify scanner selection and management, asynchronous connection and discovery on request, advertised options, capture progress, cancellation, and recovery. Check automatic activation of validated results, retention after failed or cancelled captures, and confirmation before replacing, discarding, or closing with an unsaved result. Confirm that slow or unreachable devices leave the window responsive. |

The [phase 2 acceptance report](PHASE-2-ACCEPTANCE.md) records the
milestone verification and the project owner's successful functional
acceptance.

### Phase 3 — Image views and preview

| Subphase | Scope | Acceptance |
| --- | --- | --- |
| 3.1 | [Image display and navigation](IMAGE-VIEW.md). | Show validated scans from read-only pages. Verify native and fitted zoom, pointer anchoring, pan, independent view state, HiDPI, and bounded asynchronous rendering. Keep the Release build for personal visual and functional acceptance. |
| 3.2 | [Preview scan and physical scan-area selection](SCAN-AREA.md). | Verify millimeter rulers, separate preview resolution, physical selection and numerical entry, safety margin, device read-back and retained preview. Check coverage with a measured fixture. |
| 3.3 | [Image diagnostics](IMAGE-DIAGNOSTICS.md) and [milestone acceptance](PHASE-3-ACCEPTANCE.md). | Verify histograms and clipping across bit depths. Run the full production suite once and consolidate the phase 3 acceptance evidence. |

Profiles, raster export and external application handoff are assigned
to phase 4, image corrections to phases 4 and 5, and PDF export to phase 6.

### Phase 4 — External application handoff

The [Open in requirements](REQUIREMENTS.md#open-in-an-external-application)
cover the permanent button between Discard and Save and the target
icon after its label. Verify the neutral fallback icon and disabled
tooltips, including the no-target, no-result, unavailable-target and
in-progress states. Exercise target selection from installed desktop
entries, manual program selection, immediate updates and removal,
and Flatpak compatibility.

Verify that the phase 4 export pipeline passes the image losslessly
while preserving native depth, DPI and any ICC profile. Check temporary
file access and cleanup, including a target that is already running,
and verify that the source result is retained.
