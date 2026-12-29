#!/bin/bash
# Run from the Hwaddoru project root or invoke this script by its full path.
# Requires macOS, CMake >= 3.24, Ninja, Git, Python 3 and Apple command line tools.
# Missing JUCE and SANA sources are downloaded into work/deps. FAMISYNTH-II is optional.
set -euo pipefail
fail() { printf '%s\n' "$*" >&2; exit 1; }
if [[ $# != 1 || ( $1 != mac && $1 != win ) ]]; then
    printf 'Usage: bash dev-build.sh mac | win\n' >&2
    exit 2
fi
platform=$1
root="$(cd -P -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)"
cd "$root"
work="$root/work"
out="$work/dev-build/$platform"
juce="$work/deps/JUCE"
sana="$work/deps/SANA_8BIT_VST"
command -v python3 >/dev/null || fail 'Python 3가 필요합니다.'
if [[ ! -e "$juce" || ! -e "$sana" || -e "$sana/.git" ]]; then
    python3 "$root/app/tools/fetch_deps.py"
fi
cmp -s "$sana/Source/DSP/DspUtils.h" "$root/app/ThirdParty/Hwaddoru-SANA-DspUtils.h" ||
    fail 'SANA 소스가 이 버전과 다릅니다. app/BUILD.txt의 의존성 준비 절차를 확인하세요.'
[[ -f "$sana/Source/PluginProcessor.cpp" && -f "$sana/Source/BaseAudioProcessor.cpp" ]] ||
    fail "SANA 소스 파일을 확인하세요. $sana/Source"
[[ -f "$root/app/CMakeLists.txt" && -f "$juce/CMakeLists.txt" && -d "$sana/Source" ]] ||
    fail '화또루 프로젝트 루트에 스크립트를 두고 app, JUCE, SANA 경로를 확인하세요.'
for folder in "$work" "$work/dev-build" "$out"; do
    [[ ! -L "$folder" ]] || fail "빌드 폴더의 심볼릭 링크를 확인하세요. $folder"
done
command -v cmake >/dev/null || fail 'CMake 3.24 이상이 필요합니다.'
command -v ninja >/dev/null || fail 'Ninja가 필요합니다.'
options=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DJUCE_DIR=$juce" "-DSANA_DIR=$sana")
case "$platform" in
    mac)
        fami="$work/deps/FAMISYNTH-II/mac"
        options+=(-DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 "-DFAMI_DIR=$fami")
        product=Hwaddoru.app
        ;;
    win)
        llvm="$work/release-050/toolchain/llvm-mingw-20261020-ucrt-macos-universal"
        sdk="$work/sampler-040/win-tools/windows-sdk"
        [[ -x "$llvm/bin/clang-cl" && -x "$llvm/bin/lld-link" && -x "$llvm/bin/llvm-rc" ]] ||
            fail "Windows용 LLVM 도구를 확인하세요. $llvm"
        [[ -d "$sdk/crt/lib/x86_64" && -d "$sdk/sdk/lib/ucrt/x86_64" && -d "$sdk/sdk/lib/um/x86_64" ]] ||
            fail "Windows SDK 경로를 확인하세요. $sdk"
        options+=("-DCMAKE_TOOLCHAIN_FILE=$root/app/cmake/windows-x64-clang.cmake"
                  "-DHWADDORU_LLVM_ROOT=$llvm" "-DHWADDORU_WINSDK_ROOT=$sdk")
        product=Hwaddoru.exe
        ;;
esac
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
# JUCE keeps a nested cache that refuses a new source path, and CMake reads the
# toolchain's linker flags only once. Drop generated files when the project or
# JUCE folder has moved, or the toolchain file is newer than the cache.
moved() { [[ -f "$1" ]] && ! grep -qxF "CMAKE_HOME_DIRECTORY:INTERNAL=$2" "$1"; }
if moved "$out/CMakeCache.txt" "$root/app" || moved "$out/JUCE/tools/CMakeCache.txt" "$juce" ||
    [[ $platform == win && -f "$out/CMakeCache.txt" && "$root/app/cmake/windows-x64-clang.cmake" -nt "$out/CMakeCache.txt" ]]; then
    printf '소스 경로나 빌드 도구 설정이 바뀌어 빌드 캐시를 새로 만듭니다.\n'
    rm -rf -- "$out/JUCE" "$out/CMakeFiles" "$out/CMakeCache.txt"
fi
cmake -S "$root/app" -B "$out" "${options[@]}"
cmake --build "$out" --target Hwaddoru --parallel "$CMAKE_BUILD_PARALLEL_LEVEL"
built="$out/Hwaddoru_artefacts/Release/$product"
printf '빌드 결과  %s\n' "$built"
banks="$work/sampler-040/SampleLibraries"
if [[ $platform == mac && -f "$banks/catalog.json" ]]; then
    link="$built/Contents/Resources/SampleLibraries"
    if [[ ! -e "$link" && ! -L "$link" ]]; then
        ln -s "$(python3 -c 'import os,sys;print(os.path.relpath(sys.argv[1],sys.argv[2]))' "$banks" "$(dirname "$link")")" "$link"
    fi
    [[ "$link" -ef "$banks" ]] || fail "개발용 샘플 경로를 확인하세요. $link"
    printf '개발용 샘플  %s\n' "$banks"
fi
printf '배포용 패키지와 서명은 별도 단계입니다.\n'
