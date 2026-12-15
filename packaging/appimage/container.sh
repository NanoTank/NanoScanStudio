#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

export DEBIAN_FRONTEND=noninteractive
export SSL_CERT_FILE=/run/nanoscan-ca.pem
cat > /etc/apt/sources.list.d/ubuntu.sources <<'SOURCES'
Types: deb
URIs: https://snapshot.ubuntu.com/ubuntu/20261214T000000Z/
Suites: noble noble-updates noble-security
Components: main universe
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
Check-Valid-Until: no
SOURCES
if [[ $3 == --sources ]]; then
    sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/ubuntu.sources
fi

apt=(apt-get -o Acquire::Retries=3 -o "Acquire::https::CaInfo=$SSL_CERT_FILE")
"${apt[@]}" -o APT::Update::Error-Mode=any update
"${apt[@]}" install -y --no-install-recommends \
    cmake ninja-build g++ pkg-config patchelf python3 squashfs-tools desktop-file-utils \
    qt6-base-dev qt6-tools-dev qt6-svg-dev qt6-wayland qt6-translations-l10n \
    libsane-dev libglib2.0-dev libpng-dev libtiff-dev libjpeg-turbo8-dev zlib1g-dev

# Use a numeric, unprivileged user for compilation and all host-side output.
exec setpriv --reuid "$1" --regid "$2" --clear-groups \
    bash /source/packaging/appimage/package.sh "$3"
