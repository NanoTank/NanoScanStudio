# Scan profiles and scanner ICC assignment

## Scan profiles

Set up the scanner in the normal Scan settings, preview and area controls.
Set the preview resolution in **Settings → Scan preview** and the
safety margin under **Advanced scanner settings → Geometry**.
To record export defaults, choose them in Save and accept the dialog.
Use the menu next to **Scan profile** to create a named profile from the
current settings. The same menu updates a selected profile from the live
controls and supports renaming, duplication and deletion. The list persists
locally and is available on restart. Selecting a stored profile explicitly
applies it to the connected scanner.

A profile records the source, main and preview resolutions, mode, native
bit depth, [scan passes](MULTI-SAMPLING.md#scanning-in-the-application),
backend paper format and window settings where available, the
physical selection, safety margin and the other active readable and
writable scanner options. Read-only acquisition settings can be recorded
for comparison. The profile also keeps the Save dialog's destination, format
and options. Paper sizes and device-specific controls depend on the
connected backend. Profiles created before phase 5.2 apply one scan pass.

The app reads the current scanner descriptors before each write. It sets
source and mode before dependent settings and widens the scanner window before
moving an edge inward. It checks the resulting options against the profile.
A setting the current backend cannot represent is left at its available
value. Any differences, including driver-adjusted values and unavailable
preview resolutions, areas or destination folders, are shown before
scanning can resume. Compatible settings remain applied. Profile application
and temporary scan changes leave the last explicitly chosen device source
preference intact.

## Default profile for a scanner

Select a saved profile and choose **Set as default for this scanner** in
the profile menu. A star marks the default for the selected scanner.
Setting another profile replaces the assignment for that scanner.
**Clear default for this scanner** removes the assignment regardless of
which profile is selected. Deleting a profile clears every scanner
assignment that refers to it.

After the remembered scanner connects at startup, the app applies its
default through the same compatibility and read-back checks as a manual
selection. This restores the saved scanner, area, preview and export
settings. Start a scan with the regular Scan button when ready. Changes
made by applying profiles manually and the last manually chosen scan
source are independent of the default assignment.

## Scanner ICC profile

Use **ICC profile…** in the result toolbar to attach or remove an input
profile for the current scan. Choose a profile made for the scanner and
the scan mode. The app checks the size, ICC header, input device class,
RGB or grayscale sample layout and tag bounds. The user supplies the
scanner-specific match. The assignment describes the existing samples and
leaves their values, dimensions and resolution intact. Changing the
attachment marks the result unsaved so another export can carry the change.
[ICC profile format](https://www.color.org/iccprofile/)

The native SANE capture starts unprofiled unless a source provides a profile.
PNG, TIFF, JPEG and the external TIFF handoff can carry the assigned bytes.
An ICC transform would calculate new sample values from the profile.
Transforms, calibration and automatic corrections are deferred.
