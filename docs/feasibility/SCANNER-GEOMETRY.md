# Phase 0.4 — Scanner options and physical geometry

Keep the user's selection in scanner-relative millimeters. Calculate a
separate device request from the current option constraints, then read
back all four accepted edges before scanning. Keep the requested region,
accepted region, and delivered raster available separately for validation
and display.

## Generic option model

Use the direct SANE descriptor list as a snapshot for the current device
session. Phase 0.2 already demonstrated dependent option activation and
`SANE_INFO_RELOAD_OPTIONS` on the virtual backend. This phase tested
geometry, `SANE_INFO_INEXACT`, and `SANE_INFO_RELOAD_PARAMS`. [Phase 0.2 findings](SANE-VS-KSANECORE.md)

| Information | Proposed handling |
| --- | --- |
| Identity and presentation | Use the backend's internal name for known semantics or session-scoped lookup. Keep the current index for SANE calls within that snapshot. Titles, descriptions, and groups are presentation metadata. Keep backend-specific options as descriptors without assigning them a standard meaning. |
| Value and unit | Preserve type, byte size, element count, and unit. Handle boolean, integer, 16.16 fixed-point, string, button, and group distinctly. Preserve native numeric precision for operations. SANE units include pixels, bits, millimeters, DPI, percent, microseconds, and unitless values. |
| Constraints | Preserve unconstrained values, ranges with minimum, maximum and quantization, and discrete numeric or string lists. Keep fixed-point grids in native words. A zero quantization means the descriptor supplies no step beyond numeric representation. |
| Access and availability | Track software read, software write, hardware selection, automatic mode, inactive state, emulation, and advanced presentation independently. A read-only option can inform the display. An inactive option can become available after a change. Represent a button as an action without a persistent value. |
| Complex values and unknown types | Validate sizes and list lengths before allocating or decoding. Keep known numeric arrays distinct from scalars. Retain descriptive metadata for unknown or unsupported controls, with no automatic write or speculative edit control. |
| Settings and persistence | Keep the requested value, set-call result, and device read-back separately. Revalidate profile values and capabilities when reopening a device or changing a source, mode, resolution, or another dependency. |

Process a successful set's flags independently. `SANE_INFO_RELOAD_OPTIONS`
invalidates the current descriptor and value snapshot. Re-read it, resolve
names to the current indices, and revalidate any remaining writes.
`SANE_INFO_RELOAD_PARAMS` invalidates the estimated raster. Fetch frame
parameters after a successful `sane_start()` for the actual raster.
`SANE_INFO_INEXACT` indicates that the returned argument was adjusted.
Record the adjustment and read back the final geometry after all writes.
In particular, one edge or the resolution may have changed another edge.
Require verifiable read-back for a coverage guarantee. [SANE option and parameter API](https://sane-project.gitlab.io/standard/api.html)

## Physical selection and validation

1. Interpret `tl-x`, `tl-y`, `br-x`, and `br-y` in the scanner's
   coordinate frame. SANE defines their units as millimeters or pixels,
   with one unit across the four edges. Decode integer and fixed-point
   words accordingly. For pixel coordinates use the accepted mapping
   for each axis. A known X/Y resolution permits conversion by
   `pixels × 25.4 / dpi` for the corresponding axis. Unverified units or
   pixel mappings require a conservative fallback.
2. Expand the authoritative selection by the configurable margin,
   initially 1 mm. For a quantized range, select the greatest admissible
   point at or below the left and top targets and the least admissible
   point at or above the right and bottom targets. Anchor the grid to
   the descriptor's minimum, including nonzero origins. Respect its last
   reachable step. Apply the same directional rule to discrete lists.
3. Keep the resulting device request separate from the selection. If
   the domain clips a requested edge, distinguish loss of the margin
   from loss of the selected area. Read back the entire rectangle with
   the current axis scales. If coverage is incomplete, report how it
   falls short. Try a larger supported rectangle or offer a full-frame
   scan when available. Coverage of the selection cannot be implied from
   a successful set call.
4. If edges are missing, inactive, read-only, or lack a trustworthy
   physical mapping, use known fixed or whole-frame capture where
   available. Clearly disable unsupported physical area selection.
   Cropping known captured pixels is a separate operation.
5. Project the unchanged millimeter selection into the preview using its
   accepted origin and extent, actual pixel dimensions, zoom, and pan.
   Invert the transform when the user changes a selection. View changes
   and device rounding have no write-back path into the physical
   selection. Preserve fractional coordinates through the transform.

The nominal pixel dimensions are the accepted extent in millimeters
times the axis-specific DPI, divided by 25.4. Use this estimate to catch
unexpected metadata. Use the actual frame dimensions and row stride for
buffering, and validate byte counts where the frame height is known.
Pixel dimensions alone cannot establish the exact physical origin or
whether the driver delivered the promised field of view. [SANE scan area options](https://sane-project.gitlab.io/standard/api.html#scan-area-options)

## Practical results

The [C++20 probe](../../probes/scanner-geometry) used SANE's virtual
`test` backend in an isolated configuration and the installed libsane
1.2.1 runtime. The development headers were extracted temporarily from
`libsane-dev` 1.4.0. No system package installation was required.

| Scenario | Result |
| --- | --- |
| Interior selection and outward rounding | The virtual range started at 2.5 mm, with 0.25 mm steps. The requested selection was (10.60, 12.90)–(30.10, 34.42) mm. After a 1 mm margin and outward rounding, all four edges read back as (9.50, 11.75)–(31.25, 35.50) mm. |
| Boundary and off-grid limits | At the 2.5 mm left limit the first selection retained its full area and lost part of the margin. A selection beginning at 2.25 mm was flagged as clipped. The synthetic integer check also rejected rounding to a range maximum that lay beyond the last grid point. |
| Inexact driver acceptance | A deliberately unrounded 10.14 mm left edge changed to 10.25 mm in the set-call argument and the subsequent read. The driver set `INEXACT` and `RELOAD_PARAMS`. The coverage check detected lost selection at that edge. |
| Axis scales, lists, and view stability | Simulated pixel domains at 200 dpi horizontally and 100 dpi vertically produced edges (75, 45)–(245, 145) px with an irregular vertical word list. One hundred alternating preview projections and inverses at different preview resolutions and zoom levels preserved the physical coordinates within 10⁻⁹ mm and produced the same device request. A missing edge disabled planning. |
| Virtual capture and dimensions | At 75 dpi the accepted extent implied about 64.22 × 70.13 px. The driver estimated and delivered 64 × 70 pixels in one 8-bit gray frame, with 4,480 bytes received. The buffer was discarded without creating an image file. |

### Real backend descriptor comparison

Two configured routes to the same scanner were opened once each. The
probe read the descriptors and current values of the standardized
geometry and resolution controls without changing options or capturing
an image. Local device identifiers and current settings were omitted.

| Advertised capability | Route A | Route B |
| --- | --- | --- |
| Four area edges | Active, readable and writable fixed-point values in mm | Active, readable and writable fixed-point values in mm |
| Reported X bounds | 0–211.9 mm | 0–215.9 mm |
| Reported Y bounds | 0–355.6 mm | 0–297.18 mm |
| Reported area quantization | Approximately 0.1 mm on all edges | Zero quantization in the descriptor on all edges |
| Resolution descriptors | Shared discrete DPI option with 10 entries, 100–9600 dpi | Shared discrete DPI option with 3 entries, 100–300 dpi |
| Standard separate X/Y resolution options | Absent | Absent |

The bounds and DPI values describe the backend responses for these
sessions. The larger reported bounds do not establish larger usable
flatbed coverage. Real-device writes and read-back, edge clipping,
axis scales, the physical extent and origin, and the relationship between
nominal and delivered geometry remain unverified. Measuring actual
coverage requires a suitable reference placed on the flatbed and was
outside the available setup. Feeder tests and high-resolution capture
were not part of this phase.

## Reproduce

Build with CMake, Ninja, a C++20 compiler, and SANE development files.
If using extracted headers and a compatible installed runtime, set
`SANE_INCLUDE_DIR` and `SANE_LIBRARY` during configuration.

```bash
GEOMETRY_BUILD=$(mktemp -d)
cmake -S probes/scanner-geometry -B "$GEOMETRY_BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$GEOMETRY_BUILD"
"$GEOMETRY_BUILD/probe-scanner-geometry" math
SANE_CONFIG_DIR="$PWD/probes/scanner-geometry/virtual" \
    timeout --kill-after=2s 10s "$GEOMETRY_BUILD/probe-scanner-geometry" virtual
```

For read-only hardware inspection, supply a known device name privately
through `NANOSCAN_PROBE_DEVICE` and run `probe-scanner-geometry inspect`
under the normal SANE configuration with a deadline. Keep the device
name and backend diagnostics private. Remove the temporary build when
done.
