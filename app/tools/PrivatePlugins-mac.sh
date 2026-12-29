#!/bin/bash
# Invoked by Hwaddoru after the user confirms the selected vendor's terms.
# Exit codes for the wizard:
# 0 ready, 1 invalid request or working folder, 2 download, 3 checksum,
# 4 image or package, 5 signature, 6 destination conflict, 7 copy, 8 cleanup.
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

[[ $# == 2 ]] || exit 1
case "$1" in
    ott)
        url='https://xferrecords.com/product_downloads/24/freeware'
        sha256=fe1d10b79445c44a32f365fcbf2a420a2133ae205c8d75f09ba703c7dd42ec54
        package=Install_Xfer_OTT.pkg
        payload=com.xfer.OTT.VST3.pkg/Payload
        bundle=OTT.vst3
        identifier=com.xfer.OTT.VST3
        team=42K3SNWUP7
        ;;
    supermassive)
        url='https://valhallaproduction.s3.us-west-2.amazonaws.com/supermassive/ValhallaSupermassiveOSX_6_0_1v2.dmg'
        sha256=a300c8b400c5dbfa5387b7300468afc06d21367ea9d5f5932099170d417ee8a8
        package=ValhallaSupermassiveOSX.pkg
        payload=VST3.pkg/Payload/Library/Audio/Plug-Ins/VST3
        bundle=ValhallaSupermassive.vst3
        identifier=com.ValhallaDSP.ValhallaSupermassive
        team=8MV85B4Z2E
        ;;
    *) exit 1 ;;
esac

# The host passes an absolute per-user path. Never request elevated privileges.
[[ "$2" == /* && "$2" != / && ! -L "$2" ]] || exit 1
/bin/mkdir -p "$2" || exit 1
destination=$(cd -P "$2" && pwd -P) || exit 1
[[ "$destination" != / && -w "$destination" ]] || exit 1
target="$destination/$bundle"
requirement="anchor apple generic and identifier \"$identifier\" and certificate leaf[subject.OU] = \"$team\" and certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate leaf[field.1.2.840.113635.100.6.1.13] exists"

verify_bundle() {
    [[ -d "$1" && ! -L "$1" ]] &&
        /usr/bin/codesign --verify --strict --deep --all-architectures -R="$requirement" "$1"
}

if [[ -e "$target" || -L "$target" ]]; then
    verify_bundle "$target" || exit 6
    exit 0
fi

temp=$(/usr/bin/mktemp -d "${TMPDIR:-/tmp}/hwaddoru-$1.XXXXXXXX") || exit 1
mount_point="$temp/disk"
stage=''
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
    if [[ -n "$stage" ]]; then
        /bin/rm -rf "$stage" || result=8
    fi
    # Never descend into a volume we failed to unmount.
    detach_image && /bin/rm -rf "$temp" || result=8
    exit "$result"
}
trap cleanup EXIT
trap 'exit 8' HUP INT TERM PIPE

image="$temp/installer.dmg"
/usr/bin/curl -q --fail --silent --show-error --location --max-redirs 6 \
    --proto '=https' --proto-redir '=https' --connect-timeout 15 --max-time 120 \
    --max-filesize 67108864 --output "$image" "$url" || exit 2
check_session
digest=$(/usr/bin/openssl dgst -sha256 -r "$image") || exit 3
[[ "${digest%% *}" == "$sha256" ]] || exit 3

/bin/mkdir "$mount_point" || exit 4
/usr/bin/hdiutil attach -quiet -readonly -nobrowse -noautoopen \
    -mountpoint "$mount_point" "$image" || exit 4
[[ -f "$mount_point/$package" ]] || exit 4
# Expanding the pinned package neither runs its scripts nor installs other formats.
/usr/sbin/pkgutil --expand-full "$mount_point/$package" "$temp/expanded" || exit 4
detach_image || exit 8
source_bundle="$temp/expanded/$payload/$bundle"
[[ -d "$source_bundle" ]] || exit 4
verify_bundle "$source_bundle" || exit 5

# Stage on the destination filesystem, verify the staged copy and publish with
# a single no-clobber rename. Use the parent as the mv target to avoid nesting
# inside an existing bundle if a second instance wins the race.
stage=$(/usr/bin/mktemp -d "$destination/.hwaddoru-$1.XXXXXXXX") || exit 7
/usr/bin/ditto "$source_bundle" "$stage/$bundle" || exit 7
/bin/chmod -R go-w "$stage/$bundle" || exit 7
verify_bundle "$stage/$bundle" || exit 5
check_session
/bin/mv -n "$stage/$bundle" "$destination/" || exit 7
[[ ! -e "$stage/$bundle" ]] || exit 6
exit 0
