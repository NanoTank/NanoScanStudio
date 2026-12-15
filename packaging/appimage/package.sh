#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

export LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=1797358707
export QT_RCC_SOURCE_DATE_OVERRIDE="$SOURCE_DATE_EPOCH" QT_HASH_SEED=0
umask 022
cd /work
filename=NanoScanStudio-1.0.0-x86_64.AppImage

build() {
    local run=$1
    local builddir="/work/$run/build"
    local appdir="/work/$run/AppDir"
    cmake -S /source -B "$builddir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTING=OFF -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_CXX_FLAGS="-ffile-prefix-map=/source=. -ffile-prefix-map=/work/$run=."
    cmake --build "$builddir" --target nanoscanstudio --parallel 4
    DESTDIR="$appdir" cmake --install "$builddir" --prefix /usr --strip
    python3 /source/packaging/appimage/deploy.py "$appdir" /work/inputs
    desktop-file-validate "$appdir/io.github.nanotank.NanoScanStudio.desktop"

    # The pinned Type 2 runtime executes the SquashFS payload appended to it.
    # Normalize every entry, including files older than the build epoch.
    find "$appdir" -exec touch -h -d "@$SOURCE_DATE_EPOCH" '{}' +
    mksquashfs "$appdir" "/work/$run/filesystem.squashfs" -noappend -all-root \
        -no-xattrs -processors 1 -comp zstd -b 131072 -no-progress -quiet
    cat /work/inputs/runtime-x86_64 "/work/$run/filesystem.squashfs" > "/work/$run/$filename"
    chmod 755 "/work/$run/$filename"
}

build first
if [[ ${1-} == --verify ]]; then
    build second
    cmp "/work/first/$filename" "/work/second/$filename"
    echo "Independent build directories produced identical AppImages."
fi
if [[ ${1-} == --sources ]]; then
    bash /source/packaging/appimage/sources.sh \
        /work/first/AppDir/usr/share/licenses/nanoscanstudio \
        "/work/${filename%.AppImage}-third-party-sources.tar.gz"
fi
mv -- "/work/first/$filename" "$filename"
sha256sum "$filename" > "$filename.sha256"
