#!/bin/bash
# Invoked by Hwaddoru after the user agrees to the vendor's terms.
# Usage: FAMISYNTH-II-mac.sh DESTINATION [ARCHIVE]   (an archive must match the same checksum)
# Exit codes for the wizard, shared with PrivatePlugins-mac.sh:
# 0 ready, 1 invalid request or working folder, 2 download, 3 checksum,
# 4 archive contents, 6 destination conflict, 7 copy, 8 cleanup.
set -u
umask 077
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset CDPATH
exec </dev/null

# The app removes its session file on cancel. Let EXIT traps clean up;
# killing a shell with a mounted installer could leave the image attached.
session=''
if [[ ${1:-} == --session ]]; then
    [[ $# -ge 2 && "$2" == /* ]] || exit 1
    session=$2
    shift 2
fi
check_session() {
    [[ -z "$session" || ( -f "$session" && ! -L "$session" ) ]] || exit 1
}
check_session

url='https://mu-station.chillout.jp/plugins/FAMISYNTH-II/FAMISYNTH-II_MacAU.zip'
sha256=c97ebe7775d7c38372301c5c918c8e0ab642f918856c6f192b5f359c37be2341

[[ $# == 1 || $# == 2 ]] || exit 1
[[ "$1" == /* && "$1" != / && ! -L "$1" ]] || exit 1
parent=${1%/*}
/bin/mkdir -p "$parent" || exit 1
parent=$(cd -P "$parent" && pwd -P) || exit 1
target="$parent/${1##*/}"
[[ "$parent" != / && -w "$parent" ]] || exit 1
[[ ! -d "$target/FAMISYNTH-II.component" ]] || exit 0
[[ ! -e "$target" && ! -L "$target" ]] || exit 6

stage=$(/usr/bin/mktemp -d "$parent/.hwaddoru-fami.XXXXXXXX") || exit 1
cleanup() {
    local result=$?
    trap - EXIT
    trap '' HUP INT TERM PIPE
    /bin/rm -rf "$stage" || result=8
    exit "$result"
}
trap cleanup EXIT
trap 'exit 8' HUP INT TERM PIPE

archive="$stage/vendor.zip"
if [[ $# == 2 ]]; then
    /bin/cp "$2" "$archive" || exit 1
else
    /usr/bin/curl -q --fail --silent --show-error --location --max-redirs 6 \
        --proto '=https' --proto-redir '=https' --connect-timeout 15 --max-time 120 \
        --max-filesize 16777216 --output "$archive" "$url" || exit 2
fi
check_session
digest=$(/usr/bin/openssl dgst -sha256 -r "$archive") || exit 3
[[ "${digest%% *}" == "$sha256" ]] || exit 3

/usr/bin/ditto -x -k "$archive" "$stage/vendor" || exit 4
component=$(/usr/bin/find "$stage/vendor" -type d -path '*/into component folder/FAMISYNTH-II.component' -not -path '*/__MACOSX/*' | /usr/bin/head -1)
[[ -d "$component" && -f "$component/sem list.txt" ]] || exit 4
ready="$stage/ready"
/bin/mkdir -p "$ready/Presets" || exit 7
/bin/mv "$component" "$ready/" || exit 7
/bin/cp "$ready/FAMISYNTH-II.component/sem list.txt" "$ready/" || exit 7
/usr/bin/find "$stage/vendor" -type f -not -path '*/__MACOSX/*' -name '*.aupreset' -exec /bin/cp {} "$ready/Presets/" \; || exit 7
/usr/bin/find "$stage/vendor" -type f -not -path '*/__MACOSX/*' -name '*.pdf' -exec /bin/cp {} "$ready/How to install - mu-station.pdf" \; || exit 7
[[ -f "$ready/FAMISYNTH-II.component/Contents/MacOS/SeAu" && -n "$(/bin/ls "$ready/Presets")" ]] || exit 4
/bin/chmod u+x "$ready/FAMISYNTH-II.component/Contents/MacOS/SeAu"
check_session
/bin/mv -n "$ready" "$target" || exit 7
[[ ! -e "$ready" ]] || exit 6
exit 0
