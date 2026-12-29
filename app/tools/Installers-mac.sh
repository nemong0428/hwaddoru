#!/bin/bash
# Fetch a vendor's official installer and open it, after the user has seen the terms.
# The installer runs unchanged: its licence, format choice and password prompt are its own.
# Usage: Installers-mac.sh [--session FILE] ott|supermassive [IMAGE]   (an image must match the checksum)
# 0 opened, 1 local error, 2 download, 3 unexpected file, 4 image contents, 8 cleanup.
set -u
umask 077
export PATH=/usr/bin:/bin:/usr/sbin:/sbin LC_ALL=C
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

[[ $# == 1 || $# == 2 ]] || exit 1
[[ "$HOME" == /* && "$HOME" != / ]] || exit 1
case "$1" in
    ott)
        url='https://xferrecords.com/product_downloads/24/freeware'
        sha256=fe1d10b79445c44a32f365fcbf2a420a2133ae205c8d75f09ba703c7dd42ec54
        package=Install_Xfer_OTT.pkg
        ;;
    supermassive)
        url='https://valhallaproduction.s3.us-west-2.amazonaws.com/supermassive/ValhallaSupermassiveOSX_6_0_1v2.dmg'
        sha256=a300c8b400c5dbfa5387b7300468afc06d21367ea9d5f5932099170d417ee8a8
        package=ValhallaSupermassiveOSX.pkg
        ;;
    *) exit 1 ;;
esac

cache="$HOME/Library/Caches/Hwaddoru/Installers"
[[ ! -L "$HOME/Library/Caches/Hwaddoru" && ! -L "$cache" ]] || exit 1
/bin/mkdir -p "$cache" || exit 1
[[ -O "$cache" && -w "$cache" ]] || exit 1
# Installers opened earlier may still be running. Only remove copies older than a day.
/usr/bin/find "$cache" -mindepth 1 -maxdepth 1 -type d -name "$1.*" -mtime +1 -exec /bin/rm -rf {} +

temp=$(/usr/bin/mktemp -d "$cache/$1.XXXXXXXX") || exit 1
mount_point="$temp/disk"
image="$temp/installer.dmg"
opened=''
detach_image() {
    # Check the device first, including the case of a partially failed attach.
    [[ -d "$mount_point" ]] || return 0
    local outer inner
    outer=$(/usr/bin/stat -f %d "$temp") || return 1
    inner=$(/usr/bin/stat -f %d "$mount_point") || return 1
    [[ "$inner" != "$outer" ]] || return 0
    /usr/bin/hdiutil detach -quiet "$mount_point" ||
        /usr/bin/hdiutil detach -quiet -force "$mount_point"
}
cleanup() {
    local result=$?
    trap - EXIT
    trap '' HUP INT TERM PIPE
    # Never descend into a volume we failed to unmount.
    if ! detach_image; then
        result=8
    elif [[ -n "$opened" ]]; then
        /bin/rm -f "$image"
        /bin/rmdir "$mount_point" 2>/dev/null
    else
        /bin/rm -rf "$temp" || result=8
    fi
    exit "$result"
}
trap cleanup EXIT
trap 'exit 8' HUP INT TERM PIPE

if [[ $# == 2 ]]; then
    /bin/cp "$2" "$image" || exit 1
else
    /usr/bin/curl -q --fail --silent --show-error --location --max-redirs 6 \
        --proto '=https' --proto-redir '=https' --connect-timeout 15 --max-time 300 \
        --max-filesize 67108864 --output "$image" "$url" || exit 2
fi
check_session
digest=$(/usr/bin/openssl dgst -sha256 -r "$image") || exit 3
[[ "${digest%% *}" == "$sha256" ]] || exit 3

/bin/mkdir "$mount_point" || exit 1
/usr/bin/hdiutil attach -quiet -readonly -nobrowse -noautoopen \
    -mountpoint "$mount_point" "$image" || exit 4
[[ -f "$mount_point/$package" && ! -L "$mount_point/$package" ]] || exit 4
/bin/cp "$mount_point/$package" "$temp/$package" || exit 1
detach_image || exit 8
# macOS makes the same Gatekeeper check as for a file from the browser.
/usr/bin/xattr -w com.apple.quarantine "0083;$(/bin/date +%s | /usr/bin/xargs printf '%x');Hwaddoru;" "$temp/$package" || exit 1
check_session
if [[ -n "${HWADDORU_INSTALLER_DRY_RUN:-}" ]]; then
    echo "$temp/$package"
else
    /usr/bin/open "$temp/$package" || exit 1
fi
opened=yes
exit 0
