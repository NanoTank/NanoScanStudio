# Third-party notices

Phase 0 contains feasibility probe sources and documentation. Probe builds
link locally available libraries. The project has no distributed binaries
or vendored third-party libraries at this milestone. The [LICENSE](LICENSE)
file contains the GNU General Public License, version 3, published by the
Free Software Foundation. The project's own licensing identifier is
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
source obligations. Bundle proprietary vendor drivers only where the necessary
redistribution rights have been established.

## SANE

The phase 1.2 worker dynamically links the host's libsane. The
development build used the SANE Backends 1.4.0 headers and runtime.
The project does not vendor or modify that library. The SANE Project's
licensing notes describe the linking exception in relevant backend
sources and additional terms for individual backends.
[Upstream source](https://gitlab.com/sane-project/backends),
[SANE licensing notes](https://sane-project.gitlab.io/website/license.html)
