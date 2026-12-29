#!/bin/bash
# Open the official interactive installer. Authentication, the EULA and the
# choice of formats belong to the vendor. No personal licence URL is used.
# 0 launched, 1 local error, 2 download failed, 3 untrusted or unsupported file.
set -u
umask 077
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
unset CDPATH TAR_OPTIONS ZIPINFO ZIPINFOOPT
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
[[ $# == 0 && "$HOME" == /* && "$HOME" != / ]] || exit 1

url='https://kilohearts.com/data/install/_/mac'
name='Kilohearts Installer.app'
cache="$HOME/Library/Caches/Hwaddoru/Kilohearts"
# The official URL moves with each release. Pin the Developer ID issuer,
# Kilohearts AB team and organisation, then ask Gatekeeper about the bundle.
requirement='anchor apple generic and certificate leaf[subject.OU] = "GKA3B8J2B5" and certificate leaf[subject.O] = "Kilohearts AB" and certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate leaf[field.1.2.840.113635.100.6.1.13] exists'

verify() {
    [[ -d "$1" && ! -L "$1" && -f "$1/Contents/Info.plist" ]] &&
        /usr/bin/codesign --verify --strict --deep --all-architectures "$1" &&
        /usr/bin/codesign --verify --strict --all-architectures -R="$requirement" "$1" &&
        /usr/sbin/spctl --assess --type execute "$1"
}

launch() {
    check_session
    /usr/bin/open "$1" || exit 1
    exit 0
}

# An official installer already in Applications can update itself.
for app in "/Applications/$name" "$HOME/Applications/$name"; do
    if verify "$app"; then launch "$app"; fi
done
[[ ! -L "$HOME/Library/Caches/Hwaddoru" && ! -L "$cache" ]] || exit 1
/bin/mkdir -p "$cache" || exit 1
[[ -O "$cache" && -w "$cache" ]] || exit 1
if [[ -e "$cache/$name" || -L "$cache/$name" ]]; then
    if verify "$cache/$name"; then launch "$cache/$name"; fi
    # A damaged copy in our own cache would fail every retry. Fetch it again.
    [[ -d "$cache/$name" && ! -L "$cache/$name" && -O "$cache/$name" ]] || exit 3
    check_session
    /bin/rm -rf "$cache/$name" || exit 1
fi

stage=$(/usr/bin/mktemp -d "$cache/.fetch.XXXXXXXX") || exit 1
mount_point="$stage/disk"
archive="$stage/installer.dmg"
detach_image() {
    [[ -d "$mount_point" ]] || return 0
    local outer inner
    outer=$(/usr/bin/stat -f %d "$stage") || return 1
    inner=$(/usr/bin/stat -f %d "$mount_point") || return 1
    [[ "$outer" == "$inner" ]] || /usr/bin/hdiutil detach -quiet "$mount_point"
}
cleanup() {
    local result=$?
    trap - EXIT
    trap '' HUP INT TERM PIPE
    # Never traverse an image that failed to detach.
    detach_image && /bin/rm -rf "$stage"
    exit "$result"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM PIPE

/usr/bin/curl -q --fail --silent --show-error --location --max-redirs 5 \
    --proto '=https' --proto-redir '=https' --connect-timeout 15 --max-time 120 \
    --max-filesize 134217728 --output "$archive" "$url" || exit 2
check_session
bytes=$(/usr/bin/stat -f %z "$archive") || exit 3
(( bytes > 0 && bytes <= 134217728 )) || exit 3

# Only extract the expected app bundle. No package scripts or contents of
# the download are run during extraction.
if [[ "$(/usr/bin/head -c 4 "$archive")" == $'PK\003\004' ]]; then
    totals=$(/usr/bin/zipinfo -t "$archive") || exit 3
    [[ "$totals" =~ ^([0-9]+)\ files?,\ ([0-9]+)\ bytes?\ uncompressed, ]] || exit 3
    (( BASH_REMATCH[1] <= 10000 && BASH_REMATCH[2] <= 268435456 )) || exit 3
    /usr/bin/tar -xf "$archive" -C "$stage" --no-same-owner --no-same-permissions "$name" || exit 3
elif [[ "$(/usr/bin/tail -c 512 "$archive" | /usr/bin/head -c 4)" == koly ]]; then
    /bin/mkdir "$mount_point" || exit 1
    /usr/bin/hdiutil attach -quiet -readonly -nobrowse -noautoopen -noautofsck \
        -mountpoint "$mount_point" "$archive" || exit 3
    [[ -d "$mount_point/$name" && ! -L "$mount_point/$name" ]] || exit 3
    size=$(/usr/bin/du -skx "$mount_point/$name" | /usr/bin/cut -f 1) || exit 3
    [[ "$size" =~ ^[0-9]+$ ]] && (( size <= 262144 )) || exit 3
    /usr/bin/ditto -X "$mount_point/$name" "$stage/$name" || exit 1
    detach_image || exit 1
else
    exit 3
fi

# The vendor's image carries Finder display data on the app, which a strict
# signature check refuses. It is not signed content. Drop it from our copy
# only, then verify everything before the app is opened.
for attribute in com.apple.FinderInfo com.apple.ResourceFork; do
    /usr/bin/xattr -drs "$attribute" "$stage/$name" 2>/dev/null
done
verify "$stage/$name" || exit 3
# Keep the verified app alive after this script returns to Hwaddoru.
check_session
/bin/mv -n "$stage/$name" "$cache/" || exit 1
[[ ! -e "$stage/$name" ]] || exit 1
verify "$cache/$name" || exit 3
launch "$cache/$name"
