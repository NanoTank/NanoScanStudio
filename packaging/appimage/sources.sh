#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

notices=$1
archive=$2
mkdir -p third-party-sources/{ubuntu,appimage-runtime}
cp inputs/*.tar.{gz,xz} third-party-sources/appimage-runtime/
cd third-party-sources
cp -a "$notices" licenses

# Use the source versions of the binaries that actually entered the bundle.
awk -F '\t' 'NR > 1 {print $4 "=" $5}' licenses/bundled-files.tsv | sort -u > ubuntu/packages.txt
mapfile -t packages < ubuntu/packages.txt
test "${#packages[@]}" -gt 0
(
    cd ubuntu
    apt-get -o Acquire::Retries=3 -o "Acquire::https::CaInfo=${SSL_CERT_FILE:-/etc/ssl/certs/ca-certificates.crt}" \
        source --only-source --download-only "${packages[@]}"
)
tar -czf "$archive" licenses appimage-runtime ubuntu
