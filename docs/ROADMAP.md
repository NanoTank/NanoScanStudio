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
| 0.6 | Decide on the architecture and accept phase 0. | Record the scanner interface and worker decisions with evidence, limitations, and agreed follow-ups. Confirm or agree revisions to later phases and run the applicable milestone checks. |

Phase 0.1 is limited to the project files and their verification. Runtime
code, dummy applications, package installation, scanner configuration
changes, real scans, benchmarks, generated test images, AppImages, and CI
workflows belong to later work as appropriate.

## Implementation and distribution

| Phase | Scope | Acceptance |
| --- | --- | --- |
| 1 | Scanner engine, device management, and asynchronous communication. | Open remembered devices where supported, discover devices on request, and expose dynamic capabilities. Verify cancellation, device unavailability, and recovery under the chosen architecture. |
| 2 | Main application and native KDE-compatible interface. | Verify a usable initial window against the startup target and confirm that slow or unreachable devices leave it responsive. Check window and layout persistence, system themes, and display scaling. |
| 3 | High-quality preview and precise scan area selection. | Verify that selection coordinates remain stable across view changes and that the delivered scan covers the selected area or the application reports the shortfall. |
| 4 | Profiles, image formats, and high-quality export. | Exercise profile management and device compatibility. Verify PNG, TIFF, and JPEG exports, including precision, DPI, and color-profile handling where supported. |
| 5 | Automatic deskew and optional corrections. | Verify automatic and manual correction, preview, preserved corners and bit depth, and the unchanged path with corrections disabled. |
| 6 | Single-page and multi-page PDF export. | Verify physical dimensions, image fidelity, page management, and temporary job cleanup after saving or discarding. |
| 7 | Advanced photo digitization with demonstrated quality gains. | Adopt only techniques with a repeatable, measured improvement. Document costs, limits, and results. |
| 8 | Automatic document feeder and duplex. | Verify sequencing, simplex and duplex capture on available hardware, and retention of completed job pages after cancellation or a recoverable feeder error. |
| 9 | Distribution, compatibility, and final quality assurance. | Check the supported environments, the 8 GB RAM test scenario, reproducible builds, and package licensing and source obligations. Perform full quality checks before any explicitly authorized release. |
