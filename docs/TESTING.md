# Testing

Follow the [binding project rules](../AGENTS.md#verbindliche-teststrategie-und-tokenökonomie).
Choose checks based on the change and its failure modes, and report the scope,
result, and any unverified behavior.

## Check selection

| Change or checkpoint | Check |
| --- | --- |
| Documentation only | Review the changed documents and relevant repository checks. |
| Cosmetic change | Use at most a targeted check appropriate to the change. |
| Small functional change or fix | Test the affected behavior and any directly affected callers. For a fix, reproduce the issue and repeat the failing check after correction. |
| Subphase acceptance | Run only the checks relevant to its [acceptance criteria](ROADMAP.md). |
| Main phase or defined milestone | Run the entire existing suite once and perform the relevant manual acceptance checks. |
| Explicitly authorized release | Complete the full quality check, including distribution and license obligations. |

For phase 0.1, review the requested file set, requirements and rule
consistency, the official license text and SPDX identifier, accidental
publication of private or confidential data, Git whitespace, and Git status.
Verify the repository state once after pushing. Software tests, GUI tests, and
builds are outside the 0.1 checks.

For the phase 0 milestone, build the existing C++ probes and run the
documented virtual SANE/KSaneCore comparisons, process lifecycle and
transport scenarios, and geometry math and virtual capture once. With
the photo tools, check synthetic image measurements and virtual capture.
Review the requirements, accepted architecture, roadmap and feasibility
reports together, along with license, privacy, links and Git state.
Reuse the recorded physical measurements for unchanged hardware
scenarios. The [phase 0 acceptance record](feasibility/PHASE-0-ACCEPTANCE.md)
gives the executed checks and their limits.

For phase 1.1, run the [scanner-engine CTest label](SCANNER-ENGINE.md#build-and-test)
with the production worker and the synthetic peer. Physical scanner
acceptance starts with later scanner-engine subphases.

For phase 1.2, run the [SANE session tests](SANE-SESSIONS.md#verification)
on the virtual backend. Check the existing codec and worker lifecycle
tests when their shared protocol changes. Use the opt-in read-only
hardware check when a physical scanner is available.

For phase 1.3, run the [capture CTest label](SCAN-CAPTURE.md#verification)
on a supported local filesystem. The capture tests use the virtual SANE
device, controlled frame and disk faults, and a synthetic protocol peer.
Run the session and lifecycle checks when a change touches their paths.

For phase 1.4, use the capture target for cancellation, timeout and
recovery scenarios. At the phase 1 milestone, run the full production
CTest suite once and record the targeted physical results in the
[acceptance report](PHASE-1-ACCEPTANCE.md). The physical capture check is
opt-in and uses the existing local SANE configuration.

For phase 2.1, run the focused GUI target and check the Release window on
the available desktop platforms and scale factors. Record first-window
startup independently of hardware. The [main window guide](MAIN-WINDOW.md#verification)
lists the layout, keyboard, palette and settings checks.

For phase 2.2, use the GUI integration target with the virtual SANE
backend and controlled driver faults. Run the entire production suite
once at the phase 2 milestone. Run the opt-in physical test for a single
targeted flatbed capture when a scanner is available. Record device
workflows and the separate startup and desktop checks in the
[phase 2 acceptance report](PHASE-2-ACCEPTANCE.md).

For phase 3.1, test the [image view](IMAGE-VIEW.md#verification) using
validated synthetic pages and the virtual SANE backend. Exercise source
interpretation, view state, HiDPI, cancellation and retention across an
actual virtual capture, and rendering resource bounds. The full phase 3
milestone test run belongs to phase 3.3.

For phase 3.2, run the focused GUI and capture checks in
[Scan area](SCAN-AREA.md#verification). Use the opt-in flatbed check
for one full preview and a selected capture, plus a measured reference
for physical coverage when available.

For phase 3.3, the image-view target checks histogram bins, endpoint
counts, source preservation, view integration, theme palettes and
worker resource bounds. The phase 3 milestone includes one full
production CTest run and reuses the relevant hardware checks from
phase 3.2. See [Phase 3 acceptance](PHASE-3-ACCEPTANCE.md).

For phase 4.1, run the focused [export and Save checks](IMAGE-EXPORT.md#verification)
on a supported local filesystem. They round-trip synthetic samples and
metadata, force read and destination failures, and exercise cancellation,
overwrite protection and saving in the virtual scanner workflow.

For phase 4.2, run the focused [handoff and scan-source checks](EXTERNAL-APPLICATIONS.md#verification).
Use an isolated D-Bus for the already-running fixture and the local
document portal for the opt-in Flatpak GIMP check.

For phase 4.3, the scanner-window target exercises profile CRUD, reloading
the settings on restart, a backend with fewer supported depths and the
ICC assignment path through Save and Open in. The phase 4 milestone uses
one full production CTest run. A separate opt-in check uses the desktop
document portal for Flatpak GIMP. [Phase 4 acceptance](PHASE-4-ACCEPTANCE.md)

For phase 5, use qpdf for independent PDF image stream and structure
checks. The production suite includes document editing, rotation, raster
precision, fallback DPI and multi-page resource tests. Run the full suite
once at the phase 5 milestone. [Phase 5 acceptance](PHASE-5-ACCEPTANCE.md)

## Planned test coverage

As implementation progresses, consider Qt Test and CTest for fast,
deterministic checks of physical-coordinate math, option dependencies,
image metadata, profile validation, and job state. Use controlled backends
or worker substitutes where appropriate to exercise timeouts, cancellation,
and recovery reproducibly. Real-device checks validate behavior that depends
on specific hardware or backend versions.

For milestone checks, use a small, justified sample of USB and network
devices, Wayland and X11 sessions, and relevant display and theme settings.
Check startup separately from discovery or reconnect time, including
unreachable devices. For quality and performance work, record conditions
for measurements such as image size, bit depth, peak memory on an 8 GB
system, delivered coverage, and preserved DPI and profiles. Exercise
temporary-file access and cleanup, including multiple running instances,
when the job implementation is available.

## Automation and reporting

Keep GitHub Actions focused on selected checks. Schedule or trigger wider
matrices for a defined milestone or a specific risk. Reuse verified results
for unchanged behavior, use incremental builds when sufficient, and avoid
duplicating full local and CI runs without a documented reason. Repeat only
affected checks after a correction unless a broader regression is plausible.

Summarize successes once and use full logs only for failures or a documented
investigation. Keep diagnostics free of private values and scans.
Document any unavailable environment, untested assumption, or unresolved
failure. Follow the [cleanup rules](../AGENTS.md#verbindliche-speicherplatz--und-bereinigungsstrategie)
after each completed step.
