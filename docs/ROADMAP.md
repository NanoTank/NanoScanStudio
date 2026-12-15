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

## Completed implementation

The foundation, scanner engine, main application and image views are
accepted through phase 3. See the [phase 1](PHASE-1-ACCEPTANCE.md),
[phase 2](PHASE-2-ACCEPTANCE.md) and [phase 3](PHASE-3-ACCEPTANCE.md)
reports for the verification already performed.

### Phase 1 — Scanner engine

| Subphase | Scope | Acceptance |
| --- | --- | --- |
| 1.1 | [Headless controller, worker launch and bounded versioned control protocol](SCANNER-ENGINE.md). | Build reproducibly with C++20, Qt 6 Core, CMake and Ninja. A controlled worker exercises handshake, asynchronous events, connection state and shutdown. Tests reject malformed, oversized, stale or out-of-order messages and demonstrate a responsive controller during failed launch, timeout and worker exit. |
| 1.2 | [Direct libsane device sessions and dynamic options](SANE-SESSIONS.md). | Open remembered devices directly where supported and discover only on explicit request. Distinguish offline and unsupported devices. Verify typed capabilities, read/write availability, constraint changes, inexact setting results and read-back on a virtual device and representative available hardware. Expose geometry data to phase 3. |
| 1.3 | [Bounded capture, validation and private job storage](SCAN-CAPTURE.md). | Acquire and validate pages on the virtual backend, including 16-bit data, unknown height and multipart layouts that the backend can produce. Exercise malformed or incomplete frames, disk faults and exhaustion with controlled inputs. Document real native 16-bit hardware coverage separately. Verify that working memory stays bounded as payloads grow, only validated pages are published, and stale-job cleanup preserves active instances. |
| 1.4 | [Cancellation, timeouts and recovery](SCANNER-RECOVERY.md). | With a controlled worker and available real devices, exercise cancel during transfer, disconnect, stalled driver, unexpected exit, and successful reopen after the device becomes available. Reject late completions, remove partial data, and retain previously accepted pages. Record any untested driver or hardware scenario. |

Each subphase has its own focused verification, documentation, commit,
push and artifact cleanup. The [phase 1 acceptance report](PHASE-1-ACCEPTANCE.md)
covers the combined scanner engine. The Qt Widgets window belongs to
phase 2 and physical preview selection to phase 3.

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

## Version 1.0

Prioritize the features needed for a reliable daily scanning workflow.
Data integrity, scan quality and reliability remain acceptance criteria.
Use focused tests for the changed workflow, reuse verified results and
run the full suite at defined milestones. Schedule research, convenience
features and optimization only when a release requirement or an observed
problem justifies the work.

| Phase | Scope | Acceptance |
| --- | --- | --- |
| 4.1 | Implemented [image export and the Save dialog](IMAGE-EXPORT.md) for PNG, TIFF and JPEG. | Accepted by the project owner. The external check found identical PNG and TIFF RGB samples and minor JPEG deviations. |
| 4.2 | Implemented [external application handoff](EXTERNAL-APPLICATIONS.md) and scan source preferences. | Personally accepted by the project owner. |
| 4.3 | Implemented [scan profiles and scanner ICC assignment](SCAN-PROFILES.md). | Personally accepted, including the per-scanner default profile. [Phase 4 acceptance](PHASE-4-ACCEPTANCE.md) |
| 5 | Implemented [single-page and multipage PDF export](PDF-EXPORT.md). | The [phase 5 milestone report](PHASE-5-ACCEPTANCE.md) records verification and provides the Release acceptance build. |
| 5.1 | Implemented [same-setting multi-sampling](MULTI-SAMPLING.md) and a local acceptance tool. | Personally accepted by the project owner using the comparison images and measurements. [Multi-sampling milestone](PHASE-5-MULTI-SAMPLING-ACCEPTANCE.md) |
| 5.2 | Integrated [automatic flatbed multi-sampling](MULTI-SAMPLING.md#scanning-in-the-application), scan profiles, recovery and 16-bit results. | [Multi-sampling milestone](PHASE-5-MULTI-SAMPLING-ACCEPTANCE.md) records verification and the Release acceptance build. Personally accepted by the project owner. Worker reconnection remains a Phase 6.2 check. |
| 6.1 | Build the [Linux x86_64 AppImage](APPIMAGE.md) with Qt SVG, the scanner worker and desktop integration. | [Targeted package verification](PHASE-6.1-ACCEPTANCE.md) completed. Local Release Candidate supplied for acceptance. |
| 6.2 | Complete final acceptance for version 1.0. | Run the full suite and the final hardware checks, including reconnect after forced worker exit. |

### Open acceptance checks

- **6** Compare startup under equivalent conditions. The owner
  reported that phase 3.2 felt slightly slower than earlier builds
  and still found startup satisfactory.
- **6** Check absolute physical coverage using a measured flatbed
  reference when available. The phase 3 evidence uses reported
  coordinates and delivered raster dimensions. Independent
  measurement remains open.

### Later versions

Exposure bracketing remains outside the roadmap. The existing Brother
research favored repeated scans with identical settings for multi-sampling.

Automatic deskew, advanced image corrections, experimental scan
methods, automatic document feeding and duplex remain in the
[long-term requirements](REQUIREMENTS.md). Schedule them after version
1.0 according to practical needs, suitable hardware and evidence of
benefit.
