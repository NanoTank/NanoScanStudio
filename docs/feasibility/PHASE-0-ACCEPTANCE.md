# Phase 0 — Feasibility acceptance

The feasibility milestone is accepted. The
[architecture](../ARCHITECTURE.md) defines the application and scanner
worker boundary and assigns the remaining technical and hardware checks.
The [roadmap](../ROADMAP.md#phase-1--scanner-engine) defines four separately
verifiable scanner-engine subphases. Application implementation starts
with phase 1.

## Evidence and decisions

| Phase | Result carried forward |
| --- | --- |
| 0.1 | The product scope remains a local Linux scanner application and export workflow. The requirements, privacy and development rules, and licensing define the implementation boundary. |
| 0.2 | Both APIs preserved the same 16-bit RGB virtual fixture. Direct libsane exposes native frames, option controls and SANE status to the worker with fewer dependencies. The previously tested device routes opened directly without full discovery. [Scanner-interface comparison](SANE-VS-KSANECORE.md) |
| 0.3 | Synthetic tests demonstrated a responsive controller, cancellation escalation, restart, exact payload verification, and rejection of an incomplete file. The application uses asynchronous QProcess, bounded control messages on process pipes, and private disk-backed image files. The file timing probe used tmpfs. [Process and transport evidence](PROCESS-ISOLATION.md) |
| 0.4 | Outward quantization, inexact setting detection, unchanged physical selection during preview zoom, and virtual raster validation support the physical geometry design. Device-specific coverage remains subject to a physical fixture. [Geometry evidence](SCANNER-GEOMETRY.md) |
| 0.5 | Fine print benefited at 1200 dpi on the tested scanner. The tested downsampling and repeat results justify optional high resolutions, diagnostic histograms and clipping indicators, and deferral of automatic oversampling, multisampling and subpixel reconstruction. Real captures delivered 8-bit RGB. Absolute resolution and calibrated color remain unverified. [Photo measurements](PHOTO-QUALITY.md) |

## Milestone checks performed

| Check | Result and coverage |
| --- | --- |
| Repository and documentation | Reviewed the product requirements, architecture, roadmap, bilingual overviews and feasibility reports for consistent scope, decisions and open checks. Checked internal links, whitespace, the license and SPDX identifier, and outgoing changes for private content. The license file matched the [GNU GPL v3 text](https://www.gnu.org/licenses/gpl-3.0.txt) byte for byte. |
| C++ probe builds | Built all three CMake probe projects in Release mode with GCC 15, Qt 6.10.2, CMake 4.2.3 and Ninja 1.13.2. Extracted the required SANE and KSaneCore development headers temporarily and linked the existing runtimes. |
| Scanner APIs | Passed six documented virtual scenarios per API, covering discovery, options, 16-bit capture, cancellation, read failure and open failure. The direct and KSaneCore image fingerprints matched. |
| Worker and transports | Passed the documented lifecycle scenarios and all five payload scenarios. The sandbox denied the Unix-socket listener, and the isolated 64 MiB socket rerun outside that restriction passed. The file cases ran on tmpfs. |
| Geometry | Passed the coordinate math checks and the isolated virtual capture with accepted coordinates and verified payload size. |
| Photo tools | Passed local synthetic checks for 8- and 16-bit precision, rejection of a truncated raster, known shifts, averaging, downsampling, edges and gap corroboration. Passed virtual SANE capture with read-back and rejection of an overwrite and incomplete capture. |
| Physical acceptance evidence | Reviewed photos, fine print, and backend and geometry findings through the existing aggregate reports. No physical scans were repeated for this milestone. Real-driver interruption, disk-backed resource limits, calibrated flatbed geometry, native 16-bit hardware, ICC, ADF/duplex and AppImage compatibility remain [open product checks](../ARCHITECTURE.md#outstanding-technical-and-hardware-checks). |

The feasibility repository has no registered CTest cases. The milestone
ran the documented executable probes and photo-tool checks. It did
not validate a production application or distribution package.
