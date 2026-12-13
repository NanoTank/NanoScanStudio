# Third-party notices

Phase 0.1 contains no vendored third-party software, linked libraries, or
distributed binaries. The [LICENSE](LICENSE) file contains the GNU General
Public License, version 3, published by the Free Software Foundation. The
project's own licensing identifier is `GPL-3.0-or-later`.

The libraries in the [architecture document](docs/ARCHITECTURE.md) are
candidates. Add a notice when a component becomes part of a build or
distribution, based on the actual version, license, and manner of use.
Record its upstream source, applicable license texts and attribution, local
modifications, and relevant source and redistribution obligations.

Check license compatibility before adopting a dependency. Before distributing
binaries or an AppImage, inventory the actual bundled components, including
transitive dependencies, and satisfy their notice, license, and corresponding
source obligations. Bundle proprietary vendor drivers only where the necessary
redistribution rights have been established.
