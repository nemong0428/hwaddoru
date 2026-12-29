#include "TextInput.h"
#include "Language.h"
namespace hw {
void installKoreanTranslations() {
    static constexpr auto korean = R"hwkorean(language: Korean
countries: kr
"Project" = "프로젝트"
"Save" = "저장"
"Undo" = "실행 취소"
"Redo" = "다시 실행"
"Export WAV" = "WAV 내보내기"
"Audio" = "오디오"
"Play" = "재생"
"Pause" = "일시정지"
"Stop" = "정지"
"Loop" = "루프"
"+ Track" = "+ 트랙"
"Load VST3..." = "VST3 악기 불러오기…"
"Edit instrument" = "악기 편집"
"M" = "Mute"
"S" = "Solo"
"Duplicate part" = "파트 복제"
"Delete part" = "파트 삭제"
"Duplicate" = "복제"
"Delete" = "삭제"
"Ready  /  Space: play  /  Click: draw note  /  Drag edge: length  /  Right-click: erase" = "준비됨"
"TRACKS" = "트랙"
"KEY" = "Key"
"VEL" = "Velocity"
"Double-click an empty lane above to create a MIDI part." = "위쪽 트랙의 빈 곳을 더블클릭하면 MIDI 파트가 생깁니다."
" note(s) selected / Q: quantize / Up-Down: transpose / Cmd-Ctrl+D: duplicate" = "개 음표 선택\nQ   Quantize\n↑↓   음높이 이동\nCmd/Ctrl+D   복제"
"Part is too short. Increase its length in the inspector first." = "‘트랙 설정’에서 파트 길이를 먼저 늘려 주세요."
"TEMPO" = "BPM"
"METER" = "박자"
"SNAP" = "Snap"
"External VST3..." = "외부 VST3…"
"External VST3" = "외부 VST3"
" bars" = "마디"
"SELECTED TRACK" = "선택한 트랙"
"INSTRUMENT" = "악기"
"LEVEL" = "Level"
"PAN" = "Pan"
"REVERB" = "Reverb"
"PART LENGTH" = "파트 길이"
"Press Enter to rename this track" = "트랙 이름을 수정한 후 Enter로 확정하세요."
"Double-click to rename this project" = "더블클릭해서 프로젝트 이름을 바꾸세요."
"Untitled orbit" = "새 프로젝트"
"Load an installed arm64 VST3 instrument, such as Serum 2" = "VST3 악기 불러오기\nMac은 Apple Silicon용, Windows는 x64용 악기를 선택하세요."
"Open the SANA or external instrument editor" = "선택한 악기의 편집창을 엽니다."
"Double-click empty lane: new part. Drag part: move. Right-click: duplicate/delete. Ruler: seek. Shift/Alt ruler: loop start/end." = "빈 곳 더블클릭  ·  파트 추가\n파트 드래그  ·  이동\n파트 우클릭  ·  복제·삭제\n눈금 클릭  ·  재생 위치 이동\nShift + 눈금 클릭  ·  루프 시작\nAlt + 눈금 클릭  ·  루프 끝"
"Shortening a part trims notes. Undo restores them." = "파트를 줄이면 범위 밖의 음표가 잘립니다. 실행 취소로 복원할 수 있습니다."
"KEY EDITOR  /  " = "Piano Roll · "
"KEY EDITOR  /  No part selected" = "Piano Roll · 선택한 파트 없음"
"Track " = "트랙 "
"Track" = "트랙"
"New project" = "새 프로젝트"
"Open project..." = "프로젝트 열기…"
"Save as..." = "다른 이름으로 저장…"
"Import MIDI as a new project..." = "MIDI를 새 프로젝트로 열기…"
"Delete selected track" = "선택한 트랙 삭제"
"Delete selected part" = "선택한 파트 삭제"
"Unsaved project" = "저장하지 않은 프로젝트"
"Save your changes before continuing?" = "변경한 내용을 저장할까요?"
"Discard" = "저장 안 함"
"Cancel" = "취소"
"Options..." = "검색 · 정리…"
"Name" = "이름"
"Format" = "형식"
"Category" = "분류"
"Manufacturer" = "제작사"
"Description" = "설명"
"Clear list" = "목록 비우기"
"Remove all XFMTX plug-ins" = "XFMTX 플러그인 모두 목록에서 제거"
"Remove selected plug-in from list" = "선택한 플러그인을 목록에서 제거"
"Remove any plug-ins whose files no longer exist" = "파일이 없는 플러그인을 목록에서 제거"
"Show folder containing selected plug-in" = "선택한 플러그인의 폴더 보기"
"Scan for new or updated XFMTX plug-ins" = "새 XFMTX 플러그인 검색"
"Remove plug-in from list" = "목록에서 제거"
"Show folder containing plug-in" = "플러그인 폴더 보기"
"Select folders to scan..." = "검색할 폴더 선택"
"Scan" = "검색"
"Plugin Scanning" = "플러그인 검색"
"Testing" = "확인 중"
"Scanning for plug-ins..." = "플러그인 검색 중"
"Searching for all possible plug-in files..." = "플러그인 파일을 찾는 중"
"Scan complete" = "검색 완료"
"Deactivated after failing to initialise correctly" = "초기화에 실패해 사용 중지됨"
"The following files encountered fatal errors during validation" = "확인 중 오류가 난 파일"
"The following files appeared to be plugin files, but failed to load correctly" = "불러오지 못한 플러그인 파일"
"OK" = "확인"
"Save Hwaddoru project" = "화또루 프로젝트 저장"
"New project ready" = "새 프로젝트 생성됨"
"Open project or MIDI" = "프로젝트 또는 MIDI 열기"
"MIDI imported / notes / initial tempo / quarter-note meter. CC and tempo changes are not imported yet." = "MIDI 불러옴"
"Opened " = "프로젝트 열림 · "
"Saved / " = "프로젝트 저장됨 · "
"Choose a VST3 instrument" = "VST3 악기 선택"
"Could not load this instrument." = "이 악기를 불러오지 못했습니다."
"Loaded " = "악기 불러옴 · "
" / existing notes preserved" = " · 기존 음표 유지"
"This instrument is unavailable on this computer." = "이 컴퓨터에서 해당 악기를 사용할 수 없습니다."
"Audio settings" = "오디오 설정"
"Export stereo WAV / 48 kHz / 24-bit" = "스테레오 WAV 내보내기 · 48 kHz · 24비트"
"Export stopped because an instrument is missing:\n" = "악기를 불러올 수 없어 내보내기를 중단했습니다.\n"
"    /    LOOP " = "    ·    루프 "
"Rendering WAV / " = "WAV 내보내는 중 · "
"WAV exported / 48 kHz / 24-bit stereo / full arrangement + 3-second tail" = "WAV 내보내기 완료 · 48 kHz · 24비트 스테레오 · 전체 편곡과 잔향 3초"
"New part" = "새 파트"
"Part" = "파트"
"This is not a supported Hwaddoru project." = "지원하지 않는 화또루 프로젝트 형식입니다."
"Invalid track list (maximum 512 tracks)." = "트랙 목록이 올바르지 않습니다. 최대 512개까지 지원합니다."
"Invalid clip list." = "파트 목록이 올바르지 않습니다."
"Unknown instrument type." = "알 수 없는 악기 종류입니다."
"Plugin state is too large." = "플러그인 설정 데이터가 너무 큽니다."
"Invalid MIDI part." = "MIDI 파트가 올바르지 않습니다."
"Project exceeds 1,000,000 notes." = "프로젝트의 음표가 100만 개를 초과합니다."
"Invalid note." = "음표 데이터가 올바르지 않습니다."
"Project is larger than 256 MB." = "프로젝트 파일이 256 MiB를 초과합니다."
"Could not write the project." = "프로젝트를 저장하지 못했습니다."
"Could not replace the project file." = "프로젝트 파일을 교체하지 못했습니다. 읽기 전용이거나 다른 프로그램에서 사용 중인지 확인하세요."
"Cannot read the MIDI file." = "MIDI 파일을 읽지 못했습니다."
"Invalid MIDI file." = "올바르지 않은 MIDI 파일입니다."
"SMPTE MIDI is not supported yet. Export a beat-based MIDI file." = "SMPTE 시간 형식은 아직 지원하지 않습니다. 박자 기준 MIDI로 내보내 주세요."
"MIDI exceeds 1,000,000 notes." = "MIDI 음표가 100만 개를 초과합니다."
"MIDI is too long." = "MIDI 파일의 재생 길이가 너무 깁니다."
"MIDI exceeds 512 tracks." = "MIDI 트랙이 512개를 초과합니다."
"The MIDI file contains no paired notes." = "MIDI 파일에 시작과 끝이 짝지어진 음표가 없습니다."
"Output" = "출력"
"Default" = "기본"
"Plugin is unavailable. MIDI is preserved." = "악기를 사용할 수 없습니다. MIDI 음표는 보존되었습니다."
"No compatible VST3 instrument found. On Apple Silicon, the plugin must include an arm64 version." = "호환되는 VST3 악기를 찾지 못했습니다. Mac은 Apple Silicon용, Windows는 x64용인지 확인하세요."
"Could not create the WAV file." = "WAV 파일을 만들지 못했습니다."
"Could not create the WAV writer." = "WAV 저장 기능을 시작하지 못했습니다."
"WAV write failed (check available disk space)." = "WAV 저장에 실패했습니다. 디스크 여유 공간을 확인해 주세요."
"Could not finish the WAV file." = "WAV 파일 저장을 마치지 못했습니다."
"none" = "없음"
"Show advanced settings..." = "고급 설정 보기…"
"Error when trying to open audio device!" = "오디오 장치를 열지 못했습니다."
"(no audio output channels found)" = "(오디오 출력 채널 없음)"
"(no audio input channels found)" = "(오디오 입력 채널 없음)"
"Active output channels:" = "사용할 출력 채널:"
"Active input channels:" = "사용할 입력 채널:"
"Control Panel" = "장치 설정"
"Opens the device's own control panel" = "장치의 설정창을 엽니다."
"Reset Device" = "장치 초기화"
"Resets the audio interface - sometimes needed after changing a device's properties in its custom control panel" = "장치 설정을 바꾼 후 소리가 나오지 않으면 오디오 장치를 초기화하세요."
"Output:" = "출력:"
"Device:" = "장치:"
"Test" = "소리 확인"
"Plays a test tone" = "확인용 소리를 재생합니다."
"Input:" = "입력:"
"Sample rate:" = "Sample Rate:"
"Audio buffer size:" = "오디오 버퍼 크기:"
"Audio device type:" = "오디오 장치 종류:"
"No MIDI inputs available" = "사용 가능한 MIDI 입력 없음"
"Active MIDI inputs:" = "사용할 MIDI 입력:"
"MIDI Output:" = "MIDI 출력:"
"OSCILLATOR" = "Oscillator"
"SweepType" = "Direction"
"PITCH SWEEP" = "Pitch Sweep"
"On" = "On"
"ON" = "On"
"OFF" = "Off"
"Attack-Deley-Switch" = "Attack / Delay"
"Attack / Deley" = "Attack / Delay"
"HarfTone" = "st"
"sec" = "s"
"hz" = "Hz"
"Deley" = "Delay"
"VIBRATO" = "Vibrato"
"StepTime" = "Step time"
"VOICING" = "Voicing"
"Tunes" = "Tuning"
"PB Range" = "Bend range"
"OPTIONS" = "Tuning"
"Vol Offset" = "Level offset"
"MIDI ECHO" = "MIDI Echo"
"Save to File" = "파일로 저장"
"Load from File" = "파일 열기"
"Browser" = "찾아보기"
"Save File As" = "파형 파일 저장"
"Load File From" = "파형 파일 열기"
"WAVEFORM MEMORY" = "Waveform Memory"
"HiCut: ON / OFF" = "High Cut"
"LowCut: ON / OFF" = "Low Cut"
"hicut" = "Cutoff"
"lowcut" = "Cutoff"
"FILTER" = "Filter"
"WavePatterns" = "Wave Pattern"
"Scope" = "Scope"
"Version " = "버전 "
"UP" = "상승"
"DOWN" = "하강"
"Waveform Memory" = "Waveform Memory"
)hwkorean";
    juce::LocalisedStrings::setCurrentMappings(new juce::LocalisedStrings(juce::String::fromUTF8(korean), false));
}
}

namespace hw {
using namespace juce;
namespace {
// In UTF-8 the byte ED followed by A0..BF only ever starts half of a UTF-16 pair.
bool halfAt(const char* p, size_t left) {
    return left >= 3 && (uint8)p[0] == 0xed && (uint8)p[1] >= 0xa0 && (uint8)p[1] <= 0xbf && ((uint8)p[2] & 0xc0) == 0x80;
}
bool repairBytes(const char* data, size_t size, MemoryOutputStream& out) {
    size_t copied = 0;
    for (size_t i = 0; i < size;) {
        const auto* next = static_cast<const char*>(std::memchr(data + i, 0xed, size - i));
        if (!next) break;
        i = (size_t)(next - data);
        if (!halfAt(data + i, size - i)) { ++i; continue; }
        const auto value = [&](size_t at) { return 0xd000 | ((uint8)data[at + 1] & 0x3f) << 6 | ((uint8)data[at + 2] & 0x3f); };
        out.write(data + copied, i - copied);
        const int first = value(i);
        i += 3;
        juce_wchar c = 0xfffd;
        if (first < 0xdc00 && halfAt(data + i, size - i) && value(i) >= 0xdc00) {
            c = (juce_wchar)(0x10000 + ((first - 0xd800) << 10) + (value(i) - 0xdc00));
            i += 3;
        }
        const auto text = String::charToString(c);
        out.write(text.toRawUTF8(), text.getNumBytesAsUTF8());
        copied = i;
    }
    if (copied == 0) return false;
    out.write(data + copied, size - copied);
    return true;
}
}
String repairText(const String& text) {
    MemoryOutputStream out;
    return repairBytes(text.toRawUTF8(), text.getNumBytesAsUTF8(), out) ? String::fromUTF8((const char*)out.getData(), (int)out.getDataSize()) : text;
}
String readText(const File& file) {
    MemoryBlock data;
    if (!file.loadFileAsData(data)) return {};
    // Leave UTF-16 files to JUCE, where these bytes can be ordinary text.
    const auto* bytes = static_cast<const uint8*>(data.getData());
    const bool wide = data.getSize() >= 2 && (CharPointer_UTF16::isByteOrderMarkBigEndian(bytes) || CharPointer_UTF16::isByteOrderMarkLittleEndian(bytes));
    MemoryOutputStream out;
    if (!wide && repairBytes(static_cast<const char*>(data.getData()), data.getSize(), out))
        return String::createStringFromData(out.getData(), (int)out.getDataSize());
    return String::createStringFromData(data.getData(), (int)data.getSize());
}
bool verifyTextRepair(const File& folder) {
    using Result = SurrogateJoiner::Result;
    SurrogateJoiner keys;
    if (keys.feed(0xd55c) != Result::pass || keys.feed(0xd83c) != Result::held || keys.feed(0xdf19) != Result::joined || keys.text != 0x1f319 ||
        keys.feed(0xdf19) != Result::dropped || keys.feed(0xd83c) != Result::held || keys.feed('a') != Result::pass || keys.feed(0xdf19) != Result::dropped)
        return false;
    const auto good = String::fromUTF8("\xed\x94\xbc\xec\x95\x84\xeb\x85\xb8 \xf0\x9f\x8e\xb9 \xed\x9e\xa3"); // Hangul also uses ED
    const String halves = String::charToString(0xd83c) + String::charToString(0xdfb9);
    const auto broken = good.replace(String::charToString(0x1f3b9), halves);
    if (repairText(good) != good || broken == good || repairText(broken) != good || repairText({}).isNotEmpty() ||
        repairText(String::charToString(0xdfb9) + "a" + String::charToString(0xd83c)) != String::charToString(0xfffd) + "a" + String::charToString(0xfffd))
        return false;
    const auto file = folder.getChildFile("text-repair.txt");
    const auto load = [&](const String& text) { return file.replaceWithData(text.toRawUTF8(), text.getNumBytesAsUTF8()) ? readText(file) : String(); };
    return load(good) == good && load(broken) == good && file.deleteFile() && readText(file).isEmpty();
}
}
