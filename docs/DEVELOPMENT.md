# Development

The canonical public repository is [NanoTank/NanoScanStudio](https://github.com/NanoTank/NanoScanStudio).
Its SSH remote is `git@github.com:NanoTank/NanoScanStudio.git`. The
[binding project rules](../AGENTS.md) govern privacy, Git, testing, and
cleanup.

## Development environment

Phase 0 established Linux x86_64, C++20, CMake, Ninja and Qt 6 for
implementation. The headless scanner engine uses Qt Core and direct
libsane. The user interface uses Qt Widgets and links Qt SVG for the
toolbar icons. For image export, install the development packages for
libpng, LibTIFF 4.5 or later, and libjpeg with the ICC writing API
(such as libjpeg-turbo). The Linux desktop launcher uses GIO Unix 2.60
or later, discovered with pkg-config. The [architecture document](ARCHITECTURE.md) assigns later dependencies
to the phases that need them. The
[scanner-engine guide](SCANNER-ENGINE.md#build-and-test) and the
[main window guide](MAIN-WINDOW.md#build-and-run) give the targeted build
and test commands. Python analysis and the
KSaneCore comparison remain development probes.

Use the conventions in [.editorconfig](../.editorconfig). Future project-owned
source files should use an appropriate comment such as
`// SPDX-License-Identifier: GPL-3.0-or-later` for C++. Preserve upstream
copyright and licensing notices. Follow the
[third-party notice process](../THIRD_PARTY_NOTICES.md) when adding dependencies.

Store development settings, generated files, and scan data outside version
control. The [.gitignore](../.gitignore) covers common local output and image
formats. Review any future fixture in an ignored format before adding it.
Keep exceptions limited to the required files.

## Phase and Git workflow

1. Select the agreed phase or subphase and its criteria in the
   [roadmap](ROADMAP.md). For work after 0.1, start a separate development
   branch from the agreed base.
2. Record choices, evidence, and unresolved questions with the related
   documentation. Keep generated data reproducible where practical.
3. Perform the relevant [checks](TESTING.md) and inspect changes for
   private material before staging.
4. Verify the effective Git author and committer as specified in
   [AGENTS.md](../AGENTS.md). Commit only the checked changes with a message
   that identifies the completed work.
5. Before pushing, verify the identities again and review outgoing contents,
   commit metadata, and refs. Push the exact development branch promptly.
   The documented 0.1 exception permits the initial push to an empty
   repository's `main` branch.
6. Clean up reproducible artifacts after their last use. Record the test
   result, commit, push status, and storage measurements at closeout.

For external contributions, see [CONTRIBUTING.md](../CONTRIBUTING.md).
