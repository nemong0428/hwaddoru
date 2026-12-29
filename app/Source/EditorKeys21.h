#pragma once
// Included by CustomKeys18.h. Stable IDs belong to the file format; numeric
// row and window indices only live for the current process.
enum class Area { playlist,piano,mixer,audio,rack,browser,samples,control,arranger,
                  timeline,layer,chip,sound,eq,matrix,output,reference,presets,
                  automation,lanes,library,sana,fami,analysis,recording,stream,
                  diagnostics,exportAudio,help,settings,setup,count };
struct EditorInfo {const char* id; const char* name;};
constexpr EditorInfo editors[]{
    {"playlist","Playlist"},{"piano","Piano Roll"},{"mixer","Mixer"},
    {"audio","Audio Editor"},{"rack","Step Grid"},{"browser","Browser"},
    {"samples","샘플 브라우저"},{"control","MIDI 컨트롤 트랙"},
    {"arranger","Arranger · 곡 구간"},{"timeline","타임라인 편집기"},
    {"layer","Layer"},{"chip","Layer · SANA 8BIT"},{"sound","Sound FX"},
    {"eq","Parametric EQ"},{"matrix","그룹 · Send"},{"output","출력 설정"},
    {"reference","레퍼런스 비교"},{"presets","프리셋 라이브러리"},
    {"automation","Automation"},{"lanes","Automation · 전체 레인"},
    {"library","샘플 악기"},{"sana","SANA 8BIT"},
    {"fami","FAMISYNTH-II"},{"analysis","출력 분석"},{"recording","녹음 설정"},
    {"stream","오디오 진단"},{"diagnostics","플러그인 점검"},
    {"export","오디오 내보내기"},{"help","화또루 도움말"},
    {"settings","작업 환경 관리"},{"setup","추천 설정"}
};
static_assert(std::size(editors)==(int)Area::count);

Area forWindow(const String& name){
    if(name==label("Master · Parametric EQ"))return Area::eq;
    if(name=="Salamander Grand Piano"||name=="VSCO 2 Community Edition"||
       name==label("VCSL · Versilian Community Sample Library"))return Area::library;
    if(name=="SANA 8bit VST")return Area::sana;
    for(int i=1;i<(int)Area::count;++i)
        if(name==label(editors[i].name))return static_cast<Area>(i);
    return Area::count;
}
void appendEditorActions(std::vector<Action>& result){
    constexpr int sh=ModifierKeys::shiftModifier,cmd=ModifierKeys::commandModifier,alt=ModifierKeys::altModifier;
    auto area=Area::piano;
    auto add=[&](const char* id,const char* title,int key,int modifiers=0){
        result.push_back({id,label(title),key,modifiers,(int)area,{}});
    };
    auto button=[&](const char* id,const char* title,const char* control){
        result.push_back({id,label(title),0,0,(int)area,label(control)});
    };
    auto play=[&]{add("play","재생 · 일시정지",KeyPress::spaceKey);};
    auto undo=[&]{add("undo","실행 취소",'Z',cmd); add("redo","다시 실행",'Z',cmd|sh);};
    auto find=[&]{add("search","검색",'F',cmd);};
    auto ab=[&]{add("a","A 적용",'A');add("b","B 적용",'B');};
    auto close=[&]{add("escape","취소 · 닫기",KeyPress::escapeKey);};
    play();undo();find();
    add("smart","기본 도구",'0');add("select","선택 도구",'1');add("draw","그리기",'2');
    add("erase","지우기",'3');add("slice","나누기",'4');add("brush","브러시",'5');
    add("snap","Snap",'B');add("ghost","Ghost",'G');add("multi","Multi",'T');
    add("follow","Follow",'F');add("pan","Note Pan",'N');add("lane","Velocity · 이전 레인",'V');
    add("velocity","Velocity 편집",'V',sh);add("mute","선택 음표 Mute",'M');
    add("tools","MIDI 도구",'Q',sh);add("quantize","Quantize",'Q');
    add("motifs","모티프 보관함",'B',sh);add("transform","MIDI Transform",'T',sh);
    add("glue","음표 합치기",'G',sh);add("trim","겹친 음표 정리",'J');
    add("selectAll","전체 선택",'A',cmd);add("invert","선택 반전",'I');
    add("pitch","같은 음높이 추가",'H');add("pitchClass","같은 음이름 추가",'H',sh);
    add("fit","선택에 맞춤",'Z');add("fitPart","파트 전체에 맞춤",'Z',sh);
    add("copy","복사",'C',cmd);add("cut","잘라내기",'X',cmd);add("paste","붙여넣기",'V',cmd);
    add("duplicate","복제",'D',cmd);add("delete","선택 삭제",KeyPress::deleteKey);
    add("prev","이전 음표",KeyPress::leftKey,alt);add("next","다음 음표",KeyPress::rightKey,alt);
    add("up","반음 올리기",KeyPress::upKey);add("down","반음 내리기",KeyPress::downKey);
    add("octaveUp","한 옥타브 올리기",KeyPress::upKey,sh);add("octaveDown","한 옥타브 내리기",KeyPress::downKey,sh);
    add("left","한 칸 앞당기기",KeyPress::leftKey);add("right","한 칸 뒤로",KeyPress::rightKey);
    add("prevPart","이전 파트",KeyPress::pageUpKey);add("nextPart","다음 파트",KeyPress::pageDownKey);
    add("start","파트 시작으로",KeyPress::homeKey);
    add("events","이벤트 · MPE",'E',sh);

    area=Area::mixer;play();undo();find();ab();
    add("mute","Mute",'M');add("solo","Solo",'S');add("muteOff","모든 Mute 해제",'M',sh);
    add("soloOff","모든 Solo 해제",'S',sh);add("link","전체 채널 묶기",'A',cmd);
    button("inspect","채널 설정 열기 · 닫기","mixInspect");
    button("compare","믹스 A/B 열기 · 닫기","mixCompare");
    button("tone","EQ · FX","mixTone");button("comp","Comp","mixComp");
    button("inserts","Insert","mixInserts");button("routing","Routing","mixRouting");
    button("release","묶기 해제","mixUngroup");
    add("fx","Sound FX",KeyPress::F9Key,sh);add("master","출력 설정",KeyPress::F10Key,sh);

    area=Area::audio;play();undo();close();
    button("basic","기본 편집","audioBasic");button("warp","Warp","audioWarp");
    button("stretch","Time · Pitch","audioTimePitch");
    button("comp","Comp","audioComp");button("fade","페이드 연결","crossfadeTab");
    button("reverse","Reverse","audioReverse");button("normalize","Normalize","audioNormalize");
    button("crop","선택만 유지","audioCrop");button("fit","전체 파형","audioFit");
    add("prev","Warp 이전 Transient",KeyPress::leftKey);
    add("next","Warp 다음 Transient",KeyPress::rightKey);

    area=Area::rack;play();undo();add("piano","Piano Roll 열기",KeyPress::returnKey);
    add("prev","이전 마디",KeyPress::leftKey);add("next","다음 마디",KeyPress::rightKey);
    add("row","현재 행 선택",'A',cmd);add("all","표시된 모든 행 선택",'A',cmd|sh);
    add("copy","스텝 복사",'C',cmd);add("paste","스텝 붙여넣기",'V',cmd);
    add("mute","선택 스텝 Mute",'M');add("delete","선택 스텝 삭제",KeyPress::deleteKey);
    add("louder","Velocity +5",KeyPress::upKey,sh);add("softer","Velocity −5",KeyPress::downKey,sh);
    button("select","영역 선택 모드","rackSelect");button("release","선택 해제","rackDeselect");

    area=Area::browser;find();undo();add("listen","미리 듣기",KeyPress::spaceKey);
    add("layer","Layer 추가",'L',cmd);button("samples","샘플 브라우저","=샘플");
    button("presets","프리셋 라이브러리","=프리셋");button("create","새 트랙에 적용","=+ 새 트랙");
    button("apply","선택 트랙에 적용","=선택 트랙에 적용");
    area=Area::samples;find();add("listen","미리 듣기",KeyPress::spaceKey);
    add("stop","미리 듣기 정지",KeyPress::escapeKey);add("up","상위 폴더",KeyPress::backspaceKey);
    button("reload","새로고침","=새로고침");button("home","시작 폴더","=처음");

    area=Area::control;play();undo();add("mute","Mute",'M');add("delete","점 삭제",KeyPress::deleteKey);
    add("prev","이전 점",KeyPress::leftKey);add("next","다음 점",KeyPress::rightKey);
    button("fit","전체에 맞춤","ccFit");button("snap","Snap","ccSnap");
    button("zoomIn","확대","ccZoomIn");button("zoomOut","축소","ccZoomOut");
    area=Area::arranger;play();undo();add("duplicate","구간 복제",'D',cmd);
    add("visit","선택 구간으로 이동",KeyPress::returnKey);
    button("loop","구간 루프","arrLoop");button("select","구간 선택","arrSelect");
    button("earlier","구간 앞으로","arrEarlier");button("later","구간 뒤로","arrLater");
    area=Area::timeline;play();undo();button("jump","이동","=이동");button("now","현재 위치","=현재 위치");
    button("new","새 지점","=+ 새 지점");
    area=Area::layer;play();undo();ab();add("audition","건반 미리 듣기",KeyPress::returnKey);
    add("up","이전 Layer",KeyPress::upKey);add("down","다음 Layer",KeyPress::downKey);
    button("chip","칩 편집","editChip");
    area=Area::chip;ab();undo();add("listen","편집 음색 미리 듣기",KeyPress::spaceKey);
    add("copy","파형 코드 복사",'C',cmd);add("paste","파형 코드 붙여넣기",'V',cmd);
    button("memory","Waveform Memory","chipMemory");button("shelf","파형 보관함","chipWaveLibrary");
    area=Area::sound;play();undo();ab();add("prev","이전 트랙",KeyPress::upKey);add("next","다음 트랙",KeyPress::downKey);
    button("bypass","FX Bypass","fxBypass");button("swap","좌우 교환","swapStereo");
    area=Area::eq;play();undo();
    for(int i=0;i<6;++i)result.push_back({"band"+String(i+1),"Band "+String(i+1),'1'+i,0,(int)area,{}});
    add("left","Frequency 내리기",KeyPress::leftKey);add("right","Frequency 올리기",KeyPress::rightKey);
    add("up","Gain · Q 올리기",KeyPress::upKey);add("down","Gain · Q 내리기",KeyPress::downKey);
    area=Area::matrix;play();undo();button("ad","Bus A–D","sendAD");button("eh","Bus E–H","sendEH");
    button("all","모든 트랙 선택","=모두");button("clear","선택 해제","=해제");
    area=Area::output;play();undo();add("stereo","Stereo",KeyPress::escapeKey);
    button("mid","Mono · Mid","monitorMid");button("side","Side","monitorSide");
    button("left","L","monitorLeft");button("right","R","monitorRight");button("reset","미터 초기화","masterMeterReset");
    area=Area::reference;play();add("a","내 믹스",'A');add("b","레퍼런스",'B');
    button("table","측정표","refHistory");button("range","구간 측정","refRange");
    area=Area::presets;play();undo();ab();find();add("save","프리셋 저장",'S',cmd);
    button("layers","Layer만 적용","presetLayers");
    area=Area::automation;play();undo();close();
    area=Area::lanes;button("up","이전 페이지","lanesUp");button("down","다음 페이지","lanesDown");
    button("mute","Mute","lanesMute");button("invert","상하 반전","lanesInvert");
    area=Area::library;play();undo();add("save","프로젝트 저장",'S',cmd);
    button("listen","건반 미리 듣기","=미리 듣기");
    area=Area::sana;button("wave","Wave","=Wave");button("fx","Mod / FX","=Mod / FX");
    // Keep IDs cross-platform, even for commands hidden on this computer.
    area=Area::fami;button("listen","소리 확인","=소리 확인");
    area=Area::analysis;button("hold","Hold","=Hold");button("peak","Peak Hold","=Peak Hold");
    button("reset","초기화","=초기화");
    area=Area::recording;button("device","오디오 설정","=오디오 설정");
    button("split","분리 녹음","recordingSplit");
    area=Area::stream;button("reset","측정 초기화","diagnosticsReset");button("copy","보고서 복사","diagnosticsCopy");
    area=Area::diagnostics;button("stop","점검 중지","checkStop");button("copy","보고서 복사","checkCopy");
    area=Area::exportAudio;button("wav","WAV","=WAV");button("flac","FLAC","=FLAC");button("mp3","MP3","=MP3");
    area=Area::help;add("prev","이전 페이지",KeyPress::pageUpKey);add("next","다음 페이지",KeyPress::pageDownKey);
    add("home","맨 위",KeyPress::homeKey);add("end","맨 아래",KeyPress::endKey);
    area=Area::settings;button("samples","샘플 폴더 열기","revealSamples");
    button("snapshots","자동 저장 폴더 열기","openSnapshots");button("location","선택한 버전 위치 보기","locateBuild");
    area=Area::setup;button("diagnostics","플러그인 점검","setupDiagnostics");button("list","목록","=목록");
}
