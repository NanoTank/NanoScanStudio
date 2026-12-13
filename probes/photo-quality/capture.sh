#!/usr/bin/env bash
# Two-step SANE probe. All device arguments and output stay in a private run.
set -euo pipefail
umask 077
ulimit -c 0
export LC_ALL=C

usage() {
    cat >&2 <<'EOF'
Usage:
  capture.sh options RUN_DIR LEFT_MM TOP_MM WIDTH_MM HEIGHT_MM [--option=value ...]
  capture.sh scan RUN_DIR

Set NANOSCAN_PHOTO_DEVICE privately. For options, pass backend settings in
dependency order, for example --source=Flatbed --mode=Color --resolution=1200.
Inspect RUN_DIR/options.txt and RUN_DIR/options.log before starting a scan.
EOF
    exit 2
}

if (( $# < 2 )); then
    usage
fi

action=$1
run_dir=$2
shift 2
case "$action" in
    options)
        (( $# >= 5 )) || usage
        : "${NANOSCAN_PHOTO_DEVICE:?Set the device name privately}"
        geometry=(-l "$1" -t "$2" -x "$3" -y "$4")
        for value in "$1" "$2" "$3" "$4"; do
            [[ "$value" =~ ^[0-9]+([.][0-9]+)?$ ]] || usage
        done
        shift 4
        for option in "$@"; do
            [[ "$option" =~ ^--[a-z][a-z0-9-]*=.+$ ]] || usage
            case "${option%%=*}" in
                --accept-md5-only|--all-options|--batch*|--buffer-size|--device-name|--dont-scan|\
                --format|--formatted-device-list|--help|--icc-profile|--list-devices|\
                --output-file|--progress|--test|--verbose|--version) usage ;;
            esac
        done
        mkdir -m 700 -- "$run_dir"
        command=(scanimage --device-name="$NANOSCAN_PHOTO_DEVICE" --format=pnm
                 "$@" "${geometry[@]}")
        if timeout --kill-after=5s 45s "${command[@]}" --all-options \
                > "$run_dir/options.txt" 2> "$run_dir/options.log"; then
            printf '%s\0' "${command[@]}" > "$run_dir/request"
        else
            printf '%s\n' 'Option read-back failed. Inspect the private options.log.' >&2
            exit 1
        fi
        ;;
    scan)
        (( $# == 0 )) || usage
        [[ -s "$run_dir/request" && ! -L "$run_dir" ]] || usage
        mkdir -m 700 -- "$run_dir/capture"
        mapfile -d '' -t command < "$run_dir/request"
        capture_dir=$run_dir/capture
        if /usr/bin/time -f 'wall_seconds=%e\npeak_rss_kib=%M' -o "$capture_dir/time.txt" \
                timeout --kill-after=5s "${NANOSCAN_PHOTO_TIMEOUT:-300}s" "${command[@]}" -vv \
                > "$capture_dir/image.partial" 2> "$capture_dir/scan.log"; then
            mv -- "$capture_dir/image.partial" "$capture_dir/image.ppm"
        else
            printf '%s\n' 'Capture failed. Inspect the private scan.log.' >&2
            exit 1
        fi
        ;;
    *)
        usage
        ;;
esac
