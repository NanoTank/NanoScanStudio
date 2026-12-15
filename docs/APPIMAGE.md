# AppImage and desktop integration

`NanoScanStudio-1.0.0-x86_64.AppImage` is the Linux x86_64 package for 1.0.0.
The SHA-256 file accompanies the executable.

```bash
sha256sum -c NanoScanStudio-1.0.0-x86_64.AppImage.sha256
chmod +x NanoScanStudio-1.0.0-x86_64.AppImage
./NanoScanStudio-1.0.0-x86_64.AppImage
```

The desktop entry, installed application icon and Qt desktop file name use
the ID `io.github.nanotank.NanoScanStudio`. The app uses the display name
**NanoScan Studio** and its existing light and dark toolbar icons.
A desktop environment or an existing AppImage integration tool can use
the desktop entry and icon at the AppImage root. A regular start works
from any current directory and requires no administrator privileges.
Qt supplies native Wayland and X11 platform plugins. To select X11 under a
Wayland desktop, set `QT_QPA_PLATFORM=xcb` when XWayland is available.

The build targets glibc 2.39 and the Ubuntu 24.04 runtime ABI. It still
requires a desktop system with compatible graphics, Wayland or X11,
GIO and SANE libraries, and an installed SANE backend for the scanner.
The exact remaining library SONAMEs and their Ubuntu packages are in
`usr/share/licenses/nanoscanstudio/host-library-abi.tsv`. Scanner jobs
use a writable [private disk-backed cache](SCAN-CAPTURE.md).
The Type 2 runtime normally mounts with FUSE. Where FUSE mounting is
unavailable, run the same file with `--appimage-extract-and-run`.
Phase 6.1 verified desktop integration on Ubuntu 26.04 with KDE Plasma
under Wayland and XWayland. The window can show the wrong icon under
KDE Wayland. Ubuntu 24.04 was checked for offscreen startup in the build
container. Standalone Xorg, other desktops and other distributions were
untested. [Release notes](RELEASE-NOTES-1.0.0.md)
[AppImage runtime](https://docs.appimage.org/user-guide/run-appimages.html)

## System SANE and Brother color mode

The launcher does not add a global library or plugin search path.
The GUI and its plugins load bundled Qt libraries using paths relative
to the installed files. The worker has a separate search path for its
Qt Core runtime. It loads the host's libsane, libraries, backends and
SANE configuration. USB device permissions, network reachability and
vendor driver setup remain system responsibilities. The scanner worker
is located next to the executable inside the AppImage. External handoff,
including a Flatpak GIMP document-portal transfer, uses the desktop
session and its host programs.

For the tested Brother MFC-9142CDN with brscan4 1.0.7, the existing
research verified an optional configuration change. To expose
`24bit Color`, an administrator can back up the driver's INI files and
change the model code from `217` to `17` on the `MFC-9142CDN` entry in
`models4/ext_12.ini` under `/opt/brother/scanner/brscan4/`. The tested row
after the change was:

```ini
0x0370,17,1,"MFC-9142CDN",133,4
```

In `Brsane4.ini`, `compression=0` requests `C=NONE`.
`compression=1` requests `C=RLENGTH`; the existing research observed
full YCbCr 4:4:4 payloads in that mode for this device. Choose
`24bit Color` for the tested full-color route. `24bit Color[Fast]`
uses JPEG on this device. NanoScan Studio reads the available modes from
the driver. Any INI edits are manual and outside the app.

## Reproduce the package

On a Linux x86_64 build host with Docker, Bash, curl, a CA bundle, flock
and standard coreutils, run from the project checkout:

```bash
bash packaging/appimage/build.sh dist --verify
(cd dist && sha256sum -c NanoScanStudio-1.0.0-x86_64.AppImage.sha256)
```

The output directory must have unused filenames. The build fixes the
Ubuntu 24.04 base image digest, signed Ubuntu archive snapshot and
AppImage Runtime SHA-256. `--verify` compiles in two separate build
directories and compares the complete AppImages. The recipe normalizes
the SquashFS timestamp, ownership and attributes. It uses a single
compression worker. The package includes the GUI and worker, Qt 6.4.2 and
Qt SVG, Wayland and X11 plugins, required image codecs, English source
strings, and the German app and Qt translations. The launcher retains
the installed desktop environment for external applications.

The package records bundled files and their exact Ubuntu binary and
source versions in `usr/share/licenses/nanoscanstudio/bundled-files.tsv`.
The same folder contains copyright, license texts, and runtime source
and build information. To retrieve a bundled Ubuntu source package,
enable `deb-src` at the pinned archive snapshot and use the exact source
package and version from that list. See the [third-party notices](../THIRD_PARTY_NOTICES.md)
and [Ubuntu snapshot documentation](https://ubuntu.com/server/docs/how-to/software/snapshot-service/).
Use `bash packaging/appimage/build.sh dist --sources` to produce the
third-party source archive alongside the AppImage in a single build.

## Manual GitHub Actions build

The workflow file must be present on the repository's default branch
before GitHub enables manual dispatch.
[GitHub manual workflow runs](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/manually-run-a-workflow)

After the release changes have been merged, open **Actions → AppImage →
Run workflow**, select `main`, and start the run. The job builds once on
an Ubuntu 24.04 x86_64 runner, gathers the exact Ubuntu source packages
and pinned runtime sources, archives the selected Git commit, and verifies
the AppImage SHA-256 checksum before upload.

Download and unzip **NanoScanStudio-1.0.0-x86_64** under **Artifacts**
on the completed run. The download is retained for seven days. For
distribution, publish all four files together and keep both source
archives accessible for as long as the AppImage is offered.

- `NanoScanStudio-1.0.0-x86_64.AppImage`
- `NanoScanStudio-1.0.0-x86_64.AppImage.sha256`
- `NanoScanStudio-1.0.0-source.tar.gz`
- `NanoScanStudio-1.0.0-x86_64-third-party-sources.tar.gz`
