# Third-party notices

The [LICENSE](LICENSE) file contains the GNU General Public License,
version 3, published by the Free Software Foundation. The project's own licensing identifier is
`GPL-3.0-or-later`.

The [architecture document](docs/ARCHITECTURE.md) records selected
application dependencies and those awaiting later verification. Add a
notice when a component becomes part of an application build or
distribution, based on the actual version, license, and manner of use.
Record its upstream source, applicable license texts and attribution, local
modifications, and relevant source and redistribution obligations.

Check license compatibility before adopting a dependency. Before distributing
binaries or an AppImage, inventory the actual bundled components, including
transitive dependencies, and satisfy their notice, license, and corresponding
source obligations. The AppImage includes the versioned Qt and codec
libraries selected by the packaging recipe. Its
`usr/share/licenses/nanoscanstudio/` directory records their Ubuntu
binary and source versions, copyright and license texts, and the upstream
AppImage runtime notices. The project and third-party source archives
accompany the binary distribution. The third-party archive contains the
exact Ubuntu source packages and the pinned AppImage runtime sources and
build scripts. SANE and vendor backends remain part of the host system.
[AppImage distribution files](docs/APPIMAGE.md#manual-github-actions-build)

## SANE

The phase 1.2 worker dynamically links the host's libsane. The
development build used the SANE Backends 1.4.0 headers and runtime.
The project does not vendor or modify that library. The SANE Project's
licensing notes describe the linking exception in relevant backend
sources and additional terms for individual backends.
[Upstream source](https://gitlab.com/sane-project/backends),
[SANE licensing notes](https://sane-project.gitlab.io/website/license.html)

## Qt

The GUI links the host's Qt SVG library to render its embedded toolbar
icons. The local Release build uses Qt SVG 6.10.2 from the distribution.
The AppImage dynamically links Qt 6.4.2 libraries under the LGPL version 3
option, including Qt SVG and the Qt platform plugins, and ships its own
SVG artwork. Packaging adjusts library search paths with `patchelf`.
The libraries can be replaced in the extracted AppDir.
[Qt licensing](https://www.qt.io/licensing/open-source-lgpl-obligations),
[Qt SVG licensing](https://doc.qt.io/qt-6/qtsvg-index.html#licenses-and-attributions)

## Raster codecs

The local phase 4.1 Release build dynamically links the distribution's
libpng 1.6.57 (PNG Reference Library License version 2), LibTIFF 4.7.0
(libtiff license), and libjpeg-turbo 2.1.5 (the IJG, BSD 3-Clause and
zlib licenses cover different parts of the upstream project). NanoScan
Studio uses the host libraries without local modifications.
[libpng source and license](https://github.com/pnggroup/libpng/blob/libpng16/LICENSE)
[LibTIFF license](https://libtiff.gitlab.io/libtiff/license.html)
[libjpeg-turbo license](https://github.com/libjpeg-turbo/libjpeg-turbo/blob/2.1.5/LICENSE.md)

## GIO

The phase 4.2 Release build dynamically links the host's GIO library
from GLib 2.88.0 for desktop application discovery and launch. GLib is
available under LGPL 2.1 or later and is used without local modifications.
[GLib source and license](https://gitlab.gnome.org/GNOME/glib/-/blob/main/COPYING)
