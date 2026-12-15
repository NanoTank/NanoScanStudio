# Multi-sampling milestone acceptance

The project owner personally accepted Phase 5.1 on the basis of the local
lossless comparison images and recorded measurements. The accepted
baseline is `c32c4ea74f2e85408acdef397e49aecb9109294205cb192de12eb4371a427322`.
The historical research comparison used two reliable inputs from three
available scans. It reduced measured noise by a median of 32%, with changes
of 0.05 and 0.08 pixels in the two measured edge transition widths.
[Method and Phase 5.1 measurements](MULTI-SAMPLING.md#practical-verification)

## Phase 5.2 verification

The Release build used the production scanner worker and virtual SANE
backends. A three-pass series rejected one unsuitable input and produced
a 16-bit PNG. The decoded samples, image dimensions and resolution were
checked. A five-pass series corrected an initial shortfall and then
reused the corrected area for all five valid acquisitions. The result
became a single PDF page with 16-bit image samples.

The focused GUI checks also covered the one-pass default, a one-pass
preview, rejection of feeder, binary and error-diffusion modes, profile
application and restart, legacy profiles, and progress during capture
and processing. Cancellation in both phases, a failed pass, changed
scanner settings and an unregistrable set exercised the recovery
choices, preservation of the prior result and cleanup of temporary
rasters. The registration implementation and its thresholds remained
at the accepted baseline.

The full nine-target Release CTest suite ran once in an isolated D-Bus
session. Seven targets passed on the first run. The layout check expected
the previous number of controls. The desktop handoff fixture also needed
an explicit application search directory after GIO had cached its
directories. Both targeted reruns passed after the test corrections.
The full run took 57.19 s and its largest recorded peak resident set size
was 76,468 KiB.

An opt-in test with the installed GIMP 3.2.6 Flatpak opened a lossless
TIFF from a three-pass result through the desktop document portal. GIMP
reported the expected dimensions and unsigned 16-bit precision.
The existing export checks covered TIFF pixels, ICC bytes, PNG, JPEG
conversion and PDF output.

The project owner personally accepted Phase 5.2. The owner observed no
visible quality gain with three or five passes. Multi-sampling remains
optional and one pass remains the default. The owner also reported a
forced worker exit. Confirmation that the scanner reconnects after that
exit remains a Phase 6.2 hardware check.

## Release acceptance build

The local Release installation includes the application, scanner worker,
desktop entry and icons. It uses the installed Qt, image codec and SANE
libraries. An isolated startup check passed. The comparison images from
Phase 5.1 remain local.

```bash
./build-multiscan-5.2-acceptance/bin/nanoscanstudio
```
