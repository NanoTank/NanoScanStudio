#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

if (( $# < 1 || $# > 2 )) || [[ ${2-} != "" && ${2-} != --verify && ${2-} != --sources ]]; then
    echo "Usage: $0 OUTPUT_DIRECTORY [--verify|--sources]" >&2
    exit 2
fi
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd -P)
output=$(realpath -m -- "$1")
ca_bundle=$(realpath -- "${SSL_CERT_FILE:-/etc/ssl/certs/ca-certificates.crt}")
mode=${2-}
image=ubuntu@sha256:168a88cc61bdd95c8f871e3903d4e0a525e340c2b28a70dadd6d1503ecc7c391
filename=NanoScanStudio-1.0.0-x86_64.AppImage
sources=${filename%.AppImage}-third-party-sources.tar.gz
outputs=("$filename" "$filename.sha256")
if [[ $mode == --sources ]]; then
    outputs+=("$sources")
fi
mkdir -p -- "$output"
exec 8<"$output"
flock -n 8 || { echo "Another package build is using the output directory." >&2; exit 1; }
for name in "${outputs[@]}"; do
    if [[ -e "$output/$name" || -L "$output/$name" ]]; then
        echo "Choose an output directory without $name." >&2
        exit 2
    fi
done

work=$(mktemp -d -- "${TMPDIR:-/tmp}/nanoscan-appimage.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/inputs"
while read -r sha name url; do
    [[ -z "$sha" || "$sha" == "#" ]] && continue
    curl -fsSL --retry 3 "$url" -o "$work/inputs/$name"
    printf '%s  %s\n' "$sha" "$work/inputs/$name" | sha256sum --check --status
done < "$root/packaging/appimage/inputs.txt"

docker run --rm --platform linux/amd64 --mount "type=bind,src=$root,dst=/source,readonly" \
    --mount "type=bind,src=$work,dst=/work" \
    --mount "type=bind,src=$ca_bundle,dst=/run/nanoscan-ca.pem,readonly" "$image" \
    bash /source/packaging/appimage/container.sh "$(id -u)" "$(id -g)" "$mode"
install -m 755 -- "$work/$filename" "$output/$filename"
install -m 644 -- "$work/$filename.sha256" "$output/$filename.sha256"
if [[ $mode == --sources ]]; then
    install -m 644 -- "$work/$sources" "$output/$sources"
fi
