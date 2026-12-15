# AppImage runtime and bundled library sources

The executable prefix is the upstream AppImage Type 2 Runtime release
20251108, source revision `dd6cebedcbddde9c82f89b011e8e1d40b6e43868`. The
release and its source include the runtime's build scripts and the libfuse
patch used upstream.
[Release and sources](https://github.com/AppImage/type2-runtime/releases/tag/20251108)

The upstream runtime links libfuse 3.15.0, squashfuse 0.5.2, and the Alpine
3.21 musl, zstd, zlib and mimalloc libraries. The corresponding upstream
license notices are in `appimage-runtime/`. The third-party source archive
released alongside the AppImage contains the pinned runtime, libfuse,
squashfuse and musl source archives. Use the runtime's upstream build recipe
and patch to rebuild or relink it with a modified libfuse. Alpine's build
recipes identify the source archives and patches for the system libraries.
[libfuse](https://github.com/libfuse/libfuse/releases/tag/fuse-3.15.0),
[squashfuse](https://github.com/vasi/squashfuse/tree/0.5.2),
[Alpine 3.21 sources](https://gitlab.alpinelinux.org/alpine/aports/-/tree/3.21-stable),
[musl](https://musl.libc.org/), [zstd](https://github.com/facebook/zstd),
[zlib](https://github.com/madler/zlib), [mimalloc](https://github.com/microsoft/mimalloc)

The dynamic library inventory lists each bundled binary and its Ubuntu
source package and version. The packaging recipe uses the Ubuntu Noble
snapshot at `20261214T000000Z`. The Ubuntu copyright files and referenced
common license texts accompany the package. The third-party source archive
contains the matching Ubuntu source packages under `ubuntu/`, including
their `.dsc` files and Debian patches. To retrieve them independently, use
`apt-get source PACKAGE=VERSION` with `deb-src` enabled at the snapshot.
The packaged shared libraries can be examined or replaced in an extracted
AppDir. The LGPL permits modifying those libraries and reverse engineering
the combined work to debug those modifications.
[Ubuntu snapshot archive](https://snapshot.ubuntu.com/ubuntu/20261214T000000Z/)

NanoScan Studio source and the packaging recipe are in the separate
`NanoScanStudio-1.0.0-source.tar.gz` archive from the same commit as the
binary. The system SANE stack is loaded from the host.
[NanoScan Studio source](https://github.com/NanoTank/NanoScanStudio)
