# Product requirements

These are planned product requirements. The [roadmap](ROADMAP.md) assigns
them to development phases, and the [architecture document](ARCHITECTURE.md)
records the accepted technical architecture.

## Purpose and platform

NanoScan Studio is an independent scanner application for precise photo
digitization and convenient document scanning. The workflow moves from
setting up a scan in the preview to reviewing the validated result.
Priorities are speed, reliability, ease of use, precision,
maximum useful capture quality, privacy, hardware independence,
maintainability, and low resource use.

- Target Linux x86_64 on Wayland and X11. Prefer KDE Plasma and a native
  Widgets interface while avoiding a dependency on a specific distribution
  or KDE version where practicable.
- Support suitable SANE-compatible USB and network scanners across vendors
  and backends. Accommodate differing sources, resolutions, and bit depths.
- Support different display sizes and HiDPI scale factors, light and dark
  system themes, machines without dedicated graphics, and constrained RAM.
- Keep personal paths, IP addresses, usernames, and fixed hardware
  assumptions out of the application. The initial local acceptance setup
  represents one configuration.

## Startup and device handling

- Aim for a visible, usable window within one second. Display the interface
  without waiting for scanner communication or discovery.
- Persist multiple known scanners and open a known device directly if its
  backend permits. Run full discovery only during initial setup or on
  explicit user request.
- Keep the window responsive when scanners are off, disconnected, or blocked
  in driver operations. Provide understandable connection and error states
  and let users cancel an active scan. Exclude webcams from automatic
  document-scanner selection.
- Query the selected scanner's advertised options at runtime, including
  resolution, color mode, bit depth, source, scan area, brightness, contrast,
  gamma, feeder, duplex, and vendor-specific controls. Refresh option values
  and constraints when another setting changes their availability. Offer
  all resolutions supported by the selected backend in the current mode.
- Offer hardware settings only when supported and distinguish software
  corrections from those settings. Validate reported geometry, resolutions,
  and bit depths against constraints and observed results where possible.

## Main window

| Area | Planned controls and information |
| --- | --- |
| Top | Bounded scanner selector with adjacent connection status, scanner management, and application settings |
| Left | Profile, source, resolution, color mode, bit depth when selectable, paper size, scan area, and advanced scanner settings |
| Right | Separate Scan Preview and Scan Result tabs, each with its own zoom percentage field, scroll position, and view settings |
| Bottom | Permanent action bar below the divider. Preview, Scan, and Cancel sit on the left. Discard, Open in and Save sit on the right in that order. Open in is assigned to phase 4.2. Progress, status, and a remaining-time estimate when reliable use the space between the action groups. On compact windows they can wrap below. |

Keep advanced controls out of the way of the standard workflow. The
permanent buttons use icons and full labels. Their positions stay
fixed when switching views. Align the image tools to the left above the
canvas. Persist window size, layout, scan profiles, and relevant
preferences. Restore window position within the limits of the active
display server. Use the approved NanoScan Studio icon in the window,
taskbar and desktop entry.

## Scan workflow

1. Create a preview.
2. Select the scan area.
3. Configure scan settings.
4. Run the scan.
5. Switch automatically to Scan Result after successful validation.
6. Review and optionally correct the result.
7. Save the result, open it in a configured application, discard it, or scan again.

Retain the preview and its selection while scanning. Replace the prior
result only after a new capture validates and the user confirms
replacement when the prior result is unsaved. Preserve the prior
result after failed or cancelled scans. Prompt before replacing or
discarding an unsaved result and before closing the application with
an unsaved result. Cancel stops the active scan. Discard removes the
displayed result. The preview and result hold independent read-only
page references and use bounded image buffers.

## Preview and scan geometry

- Provide continuous pointer-centered mouse-wheel zoom, editable zoom,
  panning, scrolling, fit to view and 100% native-pixel display.
  Fit accounts for the two scan DPI axes. The native-pixel command maps
  one source pixel to one physical display pixel, including HiDPI.
  Supply a movable, resizable selection with precise edge and corner
  handles, millimeter rulers, numerical position and size, and keyboard
  fine adjustment.
- Keep the selection in physical coordinates independently of zoom, window
  size, display resolution, and scaling. Configure preview resolution
  independently of final scan resolution. Consider an optional
  higher-resolution detail preview and optional single-original detection.
- Use a configurable safety margin with a proposed default of 1 mm.
  When hardware quantizes coordinates, round the requested area outward.
  Read back the accepted coordinates and verify that they cover the request.
  Use a larger supported area if necessary. Warn the user if the device
  cannot cover the full requested area. Never silently shrink the selection
  or cut off image information.

## Capture quality and deskew

- Capture high-resolution images at the device's available bit depths,
  including 16 bits per channel when offered, and preserve the native
  precision through processing and compatible exports. Preserve suitable
  metadata and color profiles and write correct DPI metadata.
- Prioritize faithful reproduction for archival scans. Avoid unintended
  tone or color changes, sharpening, denoising, AI processing, and invented
  detail. Make image corrections explicitly switchable. Use lossless
  processing where technically possible. Higher internal precision may
  prevent processing loss. Label any 8-to-16-bit conversion accurately.
- Provide diagnostic histograms and clipping indicators. Keep automatic
  tonal correction outside the workflow. Preserve applicable ICC
  profiles and support configured color transforms.
- Support explicitly enabled automatic skew detection for individual photos
  and documents, manual angle correction, and a result preview. Apply final
  deskew to the original high-resolution scan with high-quality interpolation
  while retaining its bit depth. Enlarge the canvas when needed to preserve
  corners. Offer optional cropping and a safety margin.
- Allow the user to disable deskew entirely. Minimize resampling, since
  arbitrary-angle rotation changes samples and cannot be advertised as
  fully lossless. Any crop must be intentional.
- Use Scan Result for detail inspection at 100% and higher zoom levels.
  Provide histogram and clipping indicators, color management and optional
  color corrections, automatic and manual deskew, optional cropping, and
  comparison between the original and the corrected result. Apply
  corrections using the unchanged source data.

## Export and active jobs

- Set the output format, file name, destination folder, compression,
  export bit depth and output profile in the Save dialog.
- Provide lossless PNG and TIFF for archival output and adjustable JPEG
  quality. TIFF must support the required bit depths and color profiles.
  Incompatible format options must not silently reduce quality.
- Export single-page and multi-page PDFs with the correct physical page
  size and resolution, appropriate compression, and no unintended quality
  reduction. During an active job, let users add pages manually, remove
  pages, reorder them, and rotate individual pages before a single export.
- Keep a job's successfully captured pages available during a recoverable
  feeder fault, such as a paper jam, or a canceled scan. Provide a clear
  distinction between stopping capture and discarding the active job.
- Consider automatic document feeding and duplex in the architecture.
  Both are planned after the first working version.

## Open in an external application

Phase 4.2 adds a permanent **Open in** button (**Öffnen in** in German)
between **Discard** and **Save…**. The configured application's icon
appears after the button text. Use the neutral, embedded `open-external`
icon when the target has no available icon.

Application settings let the user choose an installed desktop application
or select a program manually. Apply changes immediately and allow the
user to remove the target at any time. Account for application discovery,
launch and local file access in a Flatpak sandbox.

Open in uses the phase 4.1 export pipeline to create a lossless handoff file
with native bit depth, DPI and an embedded ICC profile when present. The
original result and its metadata remain available. Manage the handoff
file securely and keep it available for the target to open even if that
application was already running.

| State | Open in button |
| --- | --- |
| No target configured | Disabled. Tooltip “Set a target application in Settings.” German “Setze eine Zielanwendung in den Einstellungen.” |
| No scan result | Disabled. |
| Target unavailable | Disabled. Tooltip explains that the target is unavailable. |
| Handoff in progress | Disabled. |
| Valid scan result and available target | Enabled. |

Tooltips remain available while the button is disabled.

## Profiles

Let users create any number of profiles and edit, duplicate, or delete them.
A profile may store resolution, color mode, bit depth, scan source, paper
size, scan area, format, compression, destination, safety margin, software
corrections, deskew settings, and relevant scanner options. Validate a profile
against the selected device. Report unavailable settings and disclose any
substitution that would lower quality before applying it.

## Local data and privacy

- Processing and storage are local. A network scanner may be contacted on
  the local network. Internet access, cloud services, external APIs,
  telemetry, user accounts, and automatic transfer of images or documents
  are outside the application scope.
- Keep image data and temporary files only for active scan jobs, for example
  to manage memory during a multi-page job. Release memory and delete
  temporary files after successful saving or explicit discard. Exported
  files remain in the destination selected by the user.
- Protect temporary data against other local users. After a crash, safely
  clean stale job files at the next suitable startup while preserving
  active instances' files. Promise no physical erasure on SSDs or other
  storage media.
- Persist only preferences, scanner configurations, profiles, and user-
  requested configuration or calibration data. Exclude document databases,
  scan history, persistent previews, and permanent recovery of prior jobs.

## Responsiveness and resource use

- Use an 8 GB RAM system as the initial constrained test environment.
  Avoid unnecessary full-image copies. Process large scans within a
  reasonable memory budget and use temporary files when they reduce peak
  memory.
- Keep blocking device calls and image processing off the GUI thread.
  Provide progress and cancellation for long-running work. Avoid mandatory
  GPU acceleration and unnecessary persistent background processes.

## Research and exclusions

Investigate actual optical detail, backend differences, sensor noise,
scan-to-scan reproducibility, multisampling and averaging, subpixel
reconstruction from repeated scans, high-resolution capture followed by
downsampling, histogram clipping, IT8 calibration, and ICC profiles.
The [photo-quality findings](feasibility/PHOTO-QUALITY.md) apply to the
tested hardware and originals. Defer automatic oversampling and subpixel
reconstruction. Phase 5.1 implements
[same-setting multi-sampling](MULTI-SAMPLING.md) with local acceptance.
Defer IT8 calibration until calibrated reference materials are available.
Adopt research techniques only when measured practical benefits justify
the cost. File size alone cannot establish extra detail.

Document management, photo catalogs, scan history, multi-photo detection
and separation, AI restoration, cloud integration, and Windows, macOS,
and ARM support are excluded. OCR, searchable PDF, PDF/A, multi-page TIFF,
QR codes, barcodes, and extended batch automation are deferred.
