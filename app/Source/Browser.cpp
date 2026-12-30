#include "SearchText.h"
#include "PixelIcons.h"
#include "EditorStyle21.h"
#include "InstrumentLabel.h"
#include "SetupScan.h"
#include "Browser.h"
#include "SampleLibrary.h"
#include "Studio.h"
#include <array>
#include <bitset>

namespace hw {
using namespace juce;
using namespace studio_ui;
namespace {
String ko(const char* text) { return String::fromUTF8(text); }

enum Source { all, favourites, salamander, vcsl, vsco, gm, chip, mong, sourceCount };
String sourceName(int index) {
    static const StringArray names{ko("전체"), ko("즐겨찾기"), "Salamander", "VCSL", "VSCO 2 CE", "General MIDI", "Synths", "Monginst"};
    return names[index];
}
Colour sourceColour(int index) {
    static constexpr int colours[]{0, 1, 0, 4, 5, 2, 3, 0};
    return trackColour(colours[index]);
}

// Normalise separators for names like "8-bit", "VSCO 2" and "FAMISYNTH-II".
String normalise(const String& text) {
    return replaceText(replaceText(displayText(text).toLowerCase(), ko("Ⅱ"), "ii"), ko("ⅱ"), "ii")
            .removeCharacters(ko(" -_./&·,()'’–—"));
}

// Roles describe the existing patches. Membership is intentionally plural, e.g.
// pizzicato strings are useful both as strings and as short plucked sounds.
enum class Role { any, keys, bells, chips, pluck, lead, pad, strings, winds, bass, drums, synth, fx, count };
using Roles = std::bitset<(size_t)Role::count>;
struct RoleInfo { const char* title; const char* keywords; };
constexpr RoleInfo roles[] = {
    {"모든 소리", ""},
    {"피아노 · 건반", "건반 키보드 keys keyboard"},
    {"벨 · 말렛", "벨 말렛 bell mallet"},
    {"칩튠", "칩튠 칩 사운드 8비트 패미컴 chiptune chip 8bit 8bits famicom"},
    {"플럭 · 기타", "플럭 플러크 발현 pluck plucked"},
    {"리드", "신스 리드 synth lead"},
    {"패드 · 공간감", "패드 공간감 앰비언트 앰비언스 pad atmosphere ambient"},
    {"스트링", "현악기 현악 스트링 strings"},
    {"관악기", "관악기 관악 winds"},
    {"베이스", "베이스 bass"},
    {"드럼 · 퍼커션", "타악기 퍼커션 drums percussion"},
    {"신스", "신스 신디사이저 synth synthesizer"},
    {"효과음", "효과음 사운드이펙트 sfx fx sound effects"}
};
static_assert(std::size(roles)==(size_t)Role::count);
String roleTitle(Role tag) { return ko(roles[(size_t)tag].title); }

Roles classify(const String& kind,const String& title,int program,bool kit,int source) {
    Roles tags;
    auto add=[&](Role role){tags.set((size_t)role);};
    const auto name=normalise(title);
    auto has=[&](std::initializer_list<const char*> words) {
        for (auto* word:words) if (name.contains(word)) return true;
        return false;
    };
    if (kind=="sana" || kind=="fami") {
        add(Role::chips); add(Role::synth); add(Role::lead);
    } else if (kind=="vst3") {
        add(source==mong ? Role::keys : Role::synth);
    } else if (kind=="gm") {
        // GM programme IDs are zero-based here. Use IDs rather than the display
        // language or broad GM bank labels (Bassoon is a wind, not a Bass).
        if (kit) { add(Role::drums); return tags; }
        const auto between=[&](int a,int b){return a<=program && program<=b;};
        if (between(0,7) || between(16,21) || program==23) add(Role::keys);
        if (between(8,15) || program==108 || between(112,114)) add(Role::bells);
        if (between(24,31) || between(45,46) || between(104,108)) add(Role::pluck);
        if (between(32,39) || program==43 || program==87) add(Role::bass);
        if (between(40,46) || between(48,51) || program==110) add(Role::strings);
        if (program==47 || between(113,119)) add(Role::drums);
        if (between(52,54) || between(88,103)) add(Role::pad);
        if (program==22 || between(56,79) || program==109 || program==111) add(Role::winds);
        if (between(80,87)) add(Role::lead);
        if (between(38,39) || between(50,51) || program==54 || between(62,63) ||
            between(80,103) || program==118) add(Role::synth);
        if (program==55 || between(96,103) || program>=119) add(Role::fx);
    } else if (kind=="salamander") {
        add(Role::keys);
    } else {
        if (has({"piano","organ","harpsichord","tx81z"})) add(Role::keys);
        if (has({"tx81z"})) add(Role::synth);
        if (has({"violin","viola","cello","contrabass","dantranh","psaltery","strumstick"}) ||
            (name.contains("harp") && !name.contains("harpsichord"))) add(Role::strings);
        if (has({"pizzicato","dantranh","strumstick","kalimba","mbira","nyunga"}) ||
            (name.contains("harp") && !name.contains("harpsichord")) ||
            (name.contains("psaltery") && (name.endsWith("pluck") || name.endsWith("keyswitch")))) add(Role::pluck);
        if (name.contains("contrabass")) add(Role::bass);
        if (has({"recorder","flute","piccolo","clarinet","oboe","bassoon","horn","tuba","sax",
                 "trombone","trumpet","ocarina","whistle","harmonica","didgeridoo"})) add(Role::winds);
        if (has({"bell","chimes","glockenspiel","balafon","marimba","xylophone","vibraphone",
                 "marktrees","kalimba","mbira","nyunga","wineglasses"})) add(Role::bells);
        if (has({"drum","bongo","conga","darbuka","snare","tom","timpani","cajon","gmpercussion",
                 "agogo","cowbell","sleighbell","anvil","cabasa","clap","cymbal","claves","gong",
                 "guiro","ratchet","shaker","slapstick","tambourine","triangle","vibraslap","woodblock"}))
            add(Role::drums);
        if (has({"siren","whistle","flexatone","wineglasses","oceandrum","dantranhfx"})) add(Role::fx);
        if (has({"wineglasses","oceandrum"})) add(Role::pad);
    }
    return tags;
}

String aliases(const String& name) {
    static const std::pair<const char*, const char*> keywords[]{
        {"piano", "피아노 건반"}, {"keys", "건반"}, {"strings", "현악기 스트링"},
        {"violin", "바이올린"}, {"viola", "비올라"}, {"cello", "첼로"}, {"harpsichord", "하프시코드 쳄발로"},
        {"organ", "오르간"}, {"wind", "관악기"}, {"woodwind", "목관악기"}, {"brass", "금관악기 브라스"},
        {"trumpet", "트럼펫"}, {"trombone", "트롬본"}, {"horn", "호른"}, {"oboe", "오보에"},
        {"flute", "플루트 플룻"}, {"clarinet", "클라리넷"}, {"sax", "색소폰"}, {"bassoon", "바순"},
        {"guitar", "기타"}, {"glockenspiel", "글로켄슈필 글로켄 철금"},
        {"bell", "벨 종"}, {"percuss", "타악기 퍼커션"}, {"drum", "드럼 타악기"}, {"kick", "킥"},
        {"snare", "스네어"}, {"cymbal", "심벌"}, {"mallet", "말렛"}, {"marimba", "마림바"},
        {"synth", "신스"}, {"lead", "리드"}, {"pad", "패드"}, {"chip", "칩튠 신스 8bit"},
        {"sana", "사나"}, {"fami", "파미신스 패미신스"}, {"salamander", "살라맨더"},
        {"stac", "스타카토"}, {"pizzicato", "피치카토 피지카토 pizz"}, {"vibrato", "비브라토"},
        {"sustain", "서스테인"}, {"keyswitch", "키스위치 ks"}, {"effects", "효과음 fx"},
        {"celesta","첼레스타 셀레스타"}, {"music box","오르골 뮤직박스"},
        {"kalimba","칼림바"}, {"chime","차임"}, {"xylophone","실로폰 목금"},
        {"vibraphone","비브라폰"}, {"tubular","튜블러 튜뷸러"}, {"wine glasses","와인잔 유리잔 glass"},
        {"tuba","튜바"}, {"recorder","리코더"}, {"harmonica","하모니카"},
        {"accordion","아코디언"}, {"ocarina","오카리나"}, {"piccolo","피콜로"},
        {"timpani","팀파니"}, {"claps","박수"}, {"shaker","셰이커 쉐이커"}, {"hi-hat","하이햇"},
        {"tambourine","탬버린"}, {"choir","합창 성가대 코러스"},
        {"voice","목소리 보컬"}, {"spiccato","스피카토"}, {"tremolo","트레몰로"},
        {"section","섹션 합주"}, {"solo","솔로 독주"}, {"electric piano","일렉피아노 전자피아노 ep"},
        {"grand piano","그랜드피아노"}, {"upright","업라이트"}, {"natural","내추럴"},
        {"retuned","리튠"}, {"yamaha","야마하"}, {"kawai","카와이"}, {"steinway","스타인웨이"},
        {"warm","따뜻한 웜"}, {"sci-fi","우주 공상과학 sf"}, {"square","사각파 펄스"},
        {"sawtooth","톱니파"}, {"contrabass","콘트라베이스 더블베이스 double bass"},
        {"electric guitar","일렉기타"}, {"acoustic guitar","통기타 어쿠스틱기타"},
        {"bass drum","큰북 킥 kick"}, {"wavetable","웨이브테이블"}
    };
    String result;
    for (const auto& [token, translated] : keywords)
        if (name.containsIgnoreCase(token)) result << " " << ko(translated);
    if (name.containsIgnoreCase("harp") && !name.containsIgnoreCase("harpsichord")) result << ko(" 하프");
    return result;
}

struct Preset {
    int source = all;
    String kind, patch, title, group;
    int program = 0;
    bool drums = false;
    int sound = -1; // of Monginst
    String key, searchable, range, pluginXml;
    String displayName, titleKey;
    Roles tags;

    bool fits(Role tag) const { return tag==Role::any || tags.test((size_t)tag); }
    bool layerable() const {
        return isSampleLibrary(kind) || kind=="gm" || kind=="sana" ||
               (kind=="vst3" && (key=="vst3|Vial" || sound>=0) && pluginXml.isNotEmpty());
    }
    String shortTitle() const {
        if (source!=vcsl && source!=vsco) return title;
        return title.replace("Harmonica-Hohner-Special20-","Hohner Special 20 ")
                    .replace("Harmonica-Hohner-Super64","Hohner Super 64")
                    .replace("Psaltery, Bowed and Plucked","Psaltery")
                    .replace(" - Keyswitch",ko(" · KS"))
                    .replace(" - Sustain Vibrato",ko(" · Sus Vib"))
                    .replace(" - Sustain Non-Vibrato",ko(" · Sus Non-Vib"))
                    .replace(" - ",ko(" · "));
    }
    bool matchesNormalised(const StringArray& terms) const {
        for (const auto& term : terms) {
            if ((term=="bass" || term==ko("베이스")) && !terms.contains("drum") && !terms.contains(ko("드럼"))) {
                if (!fits(Role::bass)) return false;
            } else if (term=="chip" || term=="chiptune" || term=="8bit") {
                if (!fits(Role::chips)) return false;
            } else if (!holdsText(searchable,term)) return false;
        }
        return true;
    }
    bool matches(const StringArray& terms) const {
        StringArray normalised;
        for (const auto& term:terms) normalised.add(normalise(term));
        return matchesNormalised(normalised);
    }
    bool loaded(const Track& t) const {
        if (t.instrument != kind || t.frozenFile.isNotEmpty()) return false;
        if (kind == "vst3") return sound<0 ? t.pluginXml == pluginXml : isMonginst(t) && monginstSound(t.pluginState)==sound;
        if (kind == "gm")
            return t.gmProgram == program && (t.midiChannel == 10) == drums && t.pluginXml.isEmpty();
        if (isSampleLibrary(kind))
            return t.samplePatch == patch || (t.samplePatch.isEmpty() && samplePatches(kind)[0] == patch);
        return true;
    }
    void assign(Track& t) const {
        // Another sound of Monginst keeps the knobs of both. The saved plug-in path may be old.
        const bool sameLibrary = sound>=0 && isMonginst(t);
        // Only GM drums require a reserved channel. Preserve other channel routing and MIDI events.
        if (drums) t.midiChannel = 10;
        else if (t.midiChannel == 10 && (t.instrument == "gm" || kind == "gm")) t.midiChannel = 0;
        t.grid={};t.drumPads.clear();
        t.instrument = kind;
        t.samplePatch = patch;
        t.sampleSwitch = -1;
        t.gmProgram = program;
        t.pluginState = sound>=0 ? withMonginstSound(sameLibrary ? t.pluginState : String(),sound) : String();
        t.pluginXml = pluginXml;
        t.frozenFile.clear();
        t.freezeStamp.clear();
    }
};

std::vector<Preset> buildCatalog(const KnownPluginList* installed=nullptr) {
    std::vector<Preset> result;
    auto add = [&](int source, String kind, String patch, String title, String group, int program = 0, bool drums = false) {
        Preset p;
        p.source = source;
        p.kind = kind;
        p.patch = patch;
        p.title = title;
        p.group = group;
        p.program = program;
        p.drums = drums;
        p.tags=classify(kind,title,program,drums,source);
        p.displayName=p.shortTitle();
        p.titleKey=normalise(title);
        p.key = kind + "|" + (drums ? String("drums") : kind == "gm" ? String(program) : patch);
        String terms = title + " " + group + " " + sourceName(source) + " " + kind;
        if (isSampleLibrary(kind)) {
            terms << " " << sampleLibraryName(kind);
            const auto keys = sampleNoteRange(kind, patch);
            if (!keys.isEmpty()) p.range = pitchName(keys.getStart()) + " - " + pitchName(keys.getEnd() - 1);
        } else if (kind == "gm") {
            terms << " SoundFont";
            p.range = drums ? "Ch 10" : "GM " + String(program + 1).paddedLeft('0', 3);
        }
        auto searchTitle=title;
        if (source==salamander) searchTitle+=" "+group;
        String synonyms=aliases(searchTitle);
        if (source==salamander) synonyms << ko(" 살라맨더 샐러맨더");
        if (source==gm && drums) synonyms << ko(" 드럼킷 드럼세트 킥 스네어 하이햇 kick snare hihat");
        if (source==vsco && p.tags.test((size_t)Role::winds))
            synonyms << (group=="Brass" ? ko(" 금관악기 브라스") : ko(" 목관악기"));
        if (source==gm && !drums && program>=56 && program<=63) synonyms << ko(" 금관악기 브라스");
        if (source==gm && !drums && program>=64 && program<=79) synonyms << ko(" 목관악기");
        if (kind=="fami") synonyms << ko(" 파미신스2 패미신스2 famisynth2 fami2");
        if (kind=="sana") synonyms << ko(" 사나8비트");
        for (size_t i=1;i<std::size(roles);++i)
            if (p.tags.test(i)) synonyms << " " << ko(roles[i].keywords);
        p.searchable=normalise(terms+" "+p.range+" "+patch+" "+synonyms+" "+p.displayName);
        result.push_back(std::move(p));
    };
    for (String kind : {"salamander", "vcsl", "vsco2"}) {
        const int source = kind == "salamander" ? salamander : kind == "vcsl" ? vcsl : vsco;
        for (const auto& patch : samplePatches(kind)) {
            const auto prefix = source == salamander ? String("Grand Piano - ") : String();
            add(source, kind, patch, prefix + samplePatchName(kind, patch), samplePatchGroup(kind, patch));
        }
    }
    for (int i = 0; i < 128; ++i)
        add(gm, "gm", {}, MidiMessage::getGMInstrumentName(i), MidiMessage::getGMInstrumentBankName(i / 8), i);
    add(gm, "gm", {}, "Standard Drum Kit", "Drums", 0, true);
    for (String kind : {"sana", "fami"})
        add(chip, kind, {}, instrumentName(kind), "Chiptune");
    if(installed) {
        const auto d=setup::monginst();
        if(File(d.fileOrIdentifier).exists()){
            // The first sound had this key before there were others. Favourites still use it.
            const char* words[]{"히카리 그랜드 PopCutGrand 팝컷 그랜드 릴리즈컷 Jpop","노조미 재즈 Jazz 어쿠스틱 acoustic"};
            for(int i=0;i<monginstSounds().size();++i){
                add(mong,"vst3",{},monginstSounds()[i],"Piano");
                auto& p=result.back();
                p.key=i?"vst3|Monginst|"+monginstSounds()[i]:String("vst3|Monginst");
                p.sound=i;
                p.pluginXml=d.createXml()->toString();
                p.searchable+=normalise(ko("Monginst 몽인스트 피아노 piano ")+ko(words[i]));
            }
        }
    }
    if(installed)for(const auto& d:installed->getTypes())
        if(d.name=="Vial" && d.isInstrument && d.fileOrIdentifier==setup::bundledFolder().getChildFile("Vial.vst3").getFullPathName()){
            add(chip,"vst3",{},"Vial","Wavetable");
            auto& p=result.back(); p.key="vst3|Vial"; p.pluginXml=d.createXml()->toString();
            p.searchable+=normalise(ko("바이알 바이얼 웨이브테이블 wavetable"));break;
        }
    return result;
}

void drawText(Graphics& g, const String& text, Rectangle<int> r, Colour c, float size = 14,
              int align = Justification::centredLeft) {
    g.setFont(FontOptions(size));
    g.setColour(c);
    g.drawText(text, r, align, true);
}
} // namespace

class LibraryBrowser final : public Component, private ListBoxModel, private Timer {
  public:
    explicit LibraryBrowser(Studio& owner) : studio(owner), catalog(buildCatalog(&owner.audio.plugins)),
            favouritesFile(owner.studioData("browser-favourites.txt")) {
        setWantsKeyboardFocus(true);
        setOpaque(true);
        for(auto* action:{&samples,&presetButton,&layers,&reset})editor21::style(*action);
        for(auto* action:{&audition,&create,&append})editor21::style(*action,"field");
        editor21::style(role);editor21::style(group);
        for (auto* component : std::initializer_list<Component*>{&search, &role, &group, &reset, &presetButton,
                 &samples, &layers, &list, &audition, &preview, &create, &append, &apply})
            addAndMakeVisible(component);
        if (favouritesFile.getSize() <= 1024 * 1024)
            saved = StringArray::fromLines(favouritesFile.loadFileAsString());
        saved.removeEmptyStrings();
        for (int i = 0; i < sourceCount; ++i) {
            auto& b = sources[(size_t)i];
            b.setButtonText(sourceName(i));
            editor21::style(b);
            b.setWantsKeyboardFocus(false);
            b.onClick = [this, i] { selectSource(i); };
            addAndMakeVisible(b);
        }
        search.setFont(FontOptions(15));
        search.setTextToShowWhenEmpty(ko("악기 · 음색 검색"), keyWhite);
        search.setTitle(ko("악기 검색"));
        search.setTooltip(ko("음색이나 주법으로 검색   Cmd/Ctrl+F\n예  바이올린 피치카토 · GM Pad · 8비트"));
        search.setJustification(Justification::centredLeft);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this] { list.grabKeyboardFocus(); };
        search.onEscapeKey = [this] { search.clear(); list.grabKeyboardFocus(); };
        role.setTitle(ko("소리 종류"));
        role.setTooltip(ko("여러 라이브러리에서 같은 종류의 소리 찾기"));
        role.onChange = [this] { updateCategories(); filter(); };
        group.setTitle(ko("라이브러리 세부 분류"));
        group.onChange = [this] { filter(); };
        reset.onClick = [this] {
            search.setText({}, false);
            role.setSelectedId(1,dontSendNotification);
            selectSource(all);
            search.grabKeyboardFocus();
        };
        list.setModel(this);
        list.setRowHeight(43);
        list.setColour(ListBox::backgroundColourId, editor21::base);
        list.setMultipleSelectionEnabled(false);
        list.setClickingTogglesRowSelection(false);
        list.setOutlineThickness(0);
        audition.setWantsKeyboardFocus(false);
        audition.setTooltip(ko("트랙을 바꾸지 않고 한 음 듣기 · Space"));
        audition.onClick=[this]{listen();};
        preview.setTooltip(ko("음색을 적용하거나 새 트랙을 만든 직후 한 음 듣기"));
        for (auto* b:{&presetButton,&samples,&layers,&append,&apply,&create,&reset}) b->setWantsKeyboardFocus(false);
        addChildComponent(library);
        editor21::style(library);
        library.onClick=[this]{studio.openUpdates();};
        samples.setTooltip(ko("오디오 샘플 찾아보기"));
        samples.onClick = [this] { studio.audio.stopAudition(); studio.openSampleBrowser(); };
        layers.setTooltip(ko("선택 트랙의 Layer 편집"));
        layers.onClick = [this] {
            if (!validTarget()) { refreshActions(); return; }
            studio.audio.stopAudition();
            studio.openLayers();
        };
        append.onClick = [this] { addLayer(); };
        create.onClick = [this] { load(true); };
        apply.onClick = [this] { load(false); };
        create.setTooltip(ko("Song은 현재 마디부터 4마디 추가\nPattern은 선택한 패턴에 맞춰 추가"));
        apply.setTooltip(ko("선택 트랙의 악기만 변경\nMIDI와 믹서 설정은 유지"));
        apply.setColour(TextButton::buttonColourId, accent);
        apply.setColour(TextButton::textColourOffId, bg);
        presetButton.onClick=[this]{studio.openPresets(false);};
        setSize(720, 560);
        selectSource(all);
        if (const auto* target = studio.track())
            for (int i = 0; i < getNumRows(); ++i)
                if (at(i)->loaded(*target)) { list.selectRow(i); break; }
        startTimerHz(6);
    }

    ~LibraryBrowser() override { studio.audio.stopAudition();stopTimer(); list.setModel(nullptr); }

    void resized() override {
        auto tools = Rectangle<int>(12, 11, getWidth() - 24, 31);
        const bool narrow=getWidth()<680;
        const int button=narrow?67:80;
        layers.setBounds(tools.removeFromRight(narrow?82:98));
        tools.removeFromRight(5);
        presetButton.setBounds(tools.removeFromRight(button));
        tools.removeFromRight(5);
        samples.setBounds(tools.removeFromRight(button));
        tools.removeFromRight(12);
        reset.setBounds(tools.removeFromRight(button));
        tools.removeFromRight(5);
        search.setBounds(tools);
        auto filters=Rectangle<int>(sidebar+7,59,getWidth()-sidebar-19,28);
        role.setBounds(filters.removeFromLeft(jlimit(146,191,getWidth()/4)));
        filters.removeFromLeft(7);
        group.setBounds(filters.removeFromLeft(jmin(252,filters.getWidth()-76)));
        const int x = 12;
        const int spacing=jlimit(22,34,(getHeight()-header-footer-12)/sourceCount);
        for (int i = 0; i < sourceCount; ++i)
            sources[(size_t)i].setBounds(x, header+4 + spacing * i + (i >= 2 ? 8 : 0), sidebar - 24, spacing-4);
        list.setBounds(sidebar, header, getWidth() - sidebar - 8, getHeight() - header - footer);
        library.setBounds(list.getBounds().withSizeKeepingCentre(188,32).translated(0,20));
        auto actions = Rectangle<int>(14, getHeight() - 43, getWidth() - 28, 31);
        apply.setBounds(actions.removeFromRight(narrow?144:155));
        actions.removeFromRight(6);
        append.setBounds(actions.removeFromRight(narrow?80:99));
        actions.removeFromRight(6);
        create.setBounds(actions.removeFromRight(narrow?92:109));
        audition.setBounds(actions.removeFromLeft(narrow?94:103));actions.removeFromLeft(4);
        preview.setBounds(actions.removeFromLeft(jmin(144,actions.getWidth())));
    }
    void paint(Graphics& g) override {
        const int w = getWidth(), h = getHeight();
        g.fillAll(editor21::base);
        g.setColour(editor21::surface);
        g.fillRect(0, 0, w, header);
        g.fillRect(0, header, sidebar, h - header);
        g.fillRect(0, h - footer, w, footer);
        g.setColour(editor21::divider);
        g.drawHorizontalLine(52, 0.f, (float)w);
        g.drawHorizontalLine(header-1, 0.f, (float)w);
        g.drawHorizontalLine(header+70, 12.f, (float)sidebar - 12.f);
        g.drawVerticalLine(sidebar - 1, 52.f, (float)(h - footer));
        g.drawHorizontalLine(h - footer, 0.f, (float)w);
        drawText(g, ko("라이브러리"), {14, 59, sidebar - 22, 28}, editor21::secondary);
        drawText(g, String(getNumRows())+ko("개"), {w-81,59,64,28}, accent,14,Justification::centredRight);
        g.setColour(sourceColour(selectedSource));
        g.fillRoundedRectangle(5.f, (float)sources[(size_t)selectedSource].getY() + 4, 3.f, 21.f, 1.5f);
        if(hasTarget&&studio.track()){
            g.setColour(displayTrackColour(studio.track()->colour));
            g.fillRect(15,h-footer+10,3,14);
        }
        drawText(g, targetLabel, {hasTarget?26:14, h - footer + 3, w - (hasTarget?40:28), 29}, hasTarget ? editor21::secondary : warning);
        if (visible.empty()) {
            if(library.isVisible()){
                drawText(g,sourceName(selectedSource)+ko(" · 설치하거나 기존 폴더를 연결하세요."),
                         list.getBounds().translated(0,-20),keyWhite,14,Justification::centred);
                return;
            }
            const auto text=selectedSource==favourites && saved.isEmpty() ?
                ko("음색 왼쪽의 별표를 눌러 즐겨찾기에 추가하세요.") :
                ko("검색 결과가 없습니다. ‘초기화’로 검색 조건을 지워 보세요.");
            drawText(g,text,list.getBounds().reduced(8),keyWhite,14,Justification::centred);
        }
    }
    bool keyPressed(const KeyPress& key) override {
        if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'F' || key.getKeyCode() == 'f')) {
            search.grabKeyboardFocus(); search.selectAll(); return true;
        }
        if (key == KeyPress::escapeKey || key == KeyPress::F8Key) {
            if (auto* window = findParentComponentOfClass<DocumentWindow>()) window->closeButtonPressed();
            return true;
        }
        if (studio.openWindowFor(key)) return true;
        if (key.getModifiers().isCommandDown() && String("SON").containsChar((juce_wchar)key.getKeyCode())) return studio.keyPressed(key);
        if (search.hasKeyboardFocus(true)) return false;
        if (key.getModifiers().isCommandDown() && key.getKeyCode()=='L') { addLayer(); return true; }
        if(key.getKeyCode()==KeyPress::spaceKey){listen();return true;}
        if (key.getModifiers().isCommandDown() && (key.getKeyCode() == 'Z' || key.getKeyCode() == 'z')) {
            if (key.getModifiers().isShiftDown()) studio.redo();
            else studio.undo();
            return true;
        }
        return false;
    }

  private:
    static constexpr int sidebar = 156, header=94, footer = 78;
    Studio& studio;
    int64 sampleRevision=sampleSources21();
    std::vector<Preset> catalog;
    bool famiAvailable=setup::famisynthInstalled();
    int pluginRevision=studio.pluginRevision28;
    TextButton library{ko("소리 라이브러리…")};
    const File favouritesFile;
    StringArray saved;
    std::vector<int> visible;
    int selectedSource = all;
    editor21::SearchField search;
    ComboBox role,group;
    TextButton samples{ko("샘플")}, layers{ko("Layer 편집")}, append{"+ Layer"};
    TextButton presetButton{ko("프리셋")},reset{ko("초기화")}, create{ko("+ 새 트랙")}, apply{ko("선택 트랙에 적용")};
    TextButton audition{ko("미리 듣기")};
    ToggleButton preview{ko("적용 후 듣기")};
    std::array<TextButton, sourceCount> sources;
    ListBox list{"Presets"};
    String targetLabel, targetId;
    bool hasTarget = false;
    bool programChanges = false;
    uint64_t lastRevision = 0;

    int getNumRows() override { return (int)visible.size(); }
    const Preset* at(int row) const {
        return isPositiveAndBelow(row, (int)visible.size()) ? &catalog[(size_t)visible[(size_t)row]] : nullptr;
    }
    const Preset* current() const { return at(list.getSelectedRow()); }
    bool accepts(const Preset& p) const {
        return selectedSource == all || p.source == selectedSource || (selectedSource == favourites && saved.contains(p.key));
    }
    Role selectedRole() const { return (Role)jmax(0,role.getSelectedId()-1); }
    void selectSource(int index) {
        const auto preferred=selectedRole();
        selectedSource = index;
        for (int i = 0; i < sourceCount; ++i)
            sources[(size_t)i].setToggleState(i == index, dontSendNotification);
        Roles available;
        for (const auto& p : catalog) if (accepts(p)) available |= p.tags;
        role.clear(dontSendNotification);
        role.addItem(roleTitle(Role::any),1);
        for (size_t i=1;i<std::size(roles);++i) {
            if (!available.test(i)) continue;
            role.addItem(roleTitle((Role)i),(int)i+1);
        }
        role.setSelectedId(available.test((size_t)preferred)?(int)preferred+1:1,dontSendNotification);
        updateCategories();
        filter();
    }
    void updateCategories() {
        StringArray categories;
        const auto tag=selectedRole();
        for (const auto& p : catalog)
            if (p.group.isNotEmpty() && accepts(p) && p.fits(tag)) categories.addIfNotAlreadyThere(p.group);
        categories.sortNatural();
        group.clear(dontSendNotification);
        group.addItem(ko("전체 분류"), 1);
        group.addItemList(categories, 2);
        group.setSelectedId(1, dontSendNotification);
    }
    void filter() {
        auto* previous = current();
        auto query = normalise(search.getText());
        StringArray terms;
        for (const auto& item : StringArray::fromTokens(search.getText().trim(), false))
            if (auto term=normalise(item); term.isNotEmpty()) terms.add(std::move(term));
        const auto tag=selectedRole();
        visible.clear();
        for (int i = 0; i < (int)catalog.size(); ++i) {
            const auto& p = catalog[(size_t)i];
            if (!accepts(p) || !p.fits(tag) || (group.getSelectedId() > 1 && group.getText() != p.group) ||
                !p.matchesNormalised(terms)) continue;
            visible.push_back(i);
        }
        // Put exact names first, followed by prefix and alias hits. Preserve
        // source/program order among tied matches and whenever search is empty.
        if (query.isNotEmpty()) {
            auto rank=[&](int id) {
                const auto& title=catalog[(size_t)id].titleKey;
                return title==query ? 0 : startsWithText(title,query) ? 1 : holdsText(title,query) ? 2 : 3;
            };
            std::stable_sort(visible.begin(),visible.end(),[&](int a,int b){return rank(a)<rank(b);});
        }
        int selected=0;
        for (size_t i=0; i<visible.size(); ++i) {
            if (&catalog[(size_t)visible[i]]!=previous) continue;
            if (query.isEmpty() || at(0)->titleKey!=query || previous->titleKey==query) selected=(int)i;
            break;
        }
        const bool sampled=selectedSource==salamander||selectedSource==vsco||selectedSource==vcsl;
        library.setVisible(sampled&&visible.empty()&&std::none_of(catalog.begin(),catalog.end(),
            [this](const Preset& p){return p.source==selectedSource;}));
        list.setVisible(!visible.empty());
        list.updateContent();
        list.repaint();
        if (visible.empty()) list.deselectAllRows();
        else { list.selectRow(selected); list.scrollToEnsureRowIsOnscreen(selected); }
        refreshActions();
        repaint();
    }

    void paintListBoxItem(int row, Graphics& g, int w, int h, bool selected) override {
        const auto* p = at(row);
        if (!p) return;
        g.fillAll(selected ? selection : (row % 2 ? editor21::surface : editor21::base));
        auto tint = sourceColour(p->source);
        if (selected) {
            g.setColour(tint);
            g.fillRect(0, 0, 3, h);
        }
        const bool starred=saved.contains(p->key);
        g.setColour(starred?warning:keyWhite);
        pixel::centred(g,starred?pixel::star:pixel::starOutline,19.f,h*.5f);
        const auto hint=p->kind=="fami"&&!famiAvailable?ko("선택 설치"):p->range;
        const int textWidth=w-(hint.isEmpty()?49:144);
        drawText(g, p->displayName, {38, 2, textWidth, 21}, ink, 15);
        drawText(g, sourceName(p->source) + ko("  ·  ") + p->group, {38, 22, textWidth, 18},
                     tint.interpolatedWith(ink, .29f), 12.5f);
        drawText(g, hint, {w - 105, 0, 95, h}, selected ? ink : keyWhite, 13, Justification::centredRight);
    }
    String getTooltipForRow(int row) override {
        const auto* p = at(row);
        if (!p) return {};
        if(p->kind=="fami"&&!famiAvailable)return ko("FAMISYNTH-II · 더블클릭으로 설치 방법 보기");
        StringArray types;
        for (size_t i=1; i<std::size(roles); ++i)
            if (p->tags.test(i)) types.add(roleTitle((Role)i));
        return p->title+"\n"+types.joinIntoString(ko("   ·   "))+ko("\n더블클릭으로 선택 트랙에 적용");
    }
    String getNameForRow(int row) override {
        const auto* p = at(row);
        return p ? sourceName(p->source) + " " + p->title : String();
    }
    void selectedRowsChanged(int) override { refreshActions(); }
    void listBoxItemClicked(int row, const MouseEvent& e) override {
        const auto* p = at(row);
        if (!p || e.x >= 36 || e.getNumberOfClicks() > 1) return;
        auto updated = saved;
        if (updated.contains(p->key)) updated.removeString(p->key);
        else updated.add(p->key);
        TemporaryFile tmp(favouritesFile);
        if (!tmp.getFile().replaceWithText(updated.joinIntoString("\n")) || !tmp.overwriteTargetFileWithTemporary()) {
            studio.showError(ko("즐겨찾기를 저장할 수 없습니다."));
            return;
        }
        saved = std::move(updated);
        if (selectedSource == favourites) selectSource(favourites);
        else list.repaintRow(row);
    }
    void listBoxItemDoubleClicked(int row, const MouseEvent& e) override {
        if (e.x >= 36 && row == list.getSelectedRow()) load(false);
    }
    void returnKeyPressed(int row) override { if (row == list.getSelectedRow()) load(false); }

    bool canEdit() const { return !studio.busy() && !studio.audio.isRecording() && !studio.audio.midiRecording(); }
    bool validTarget() const {
        const auto* t=studio.track();
        return canEdit() && t && t->id==targetId && t->instrument!="audio" && !t->reference && t->frozenFile.isEmpty();
    }
    void addLayer() {
        auto* selected=current();
        if (!validTarget() || !selected || !selected->layerable() || studio.track()->layers.size()>=3) {
            refreshActions();
            return;
        }
        Track voice;
        selected->assign(voice);
        voice.name=selected->title;
        studio.audio.stopAudition();
        const int index=studio.selectedTrack;
        const auto savedTarget=targetId;
        const bool listenAfter=preview.getToggleState();
        const auto note=isSampleLibrary(voice.instrument) ? samplePreviewNote(voice.instrument,voice.samplePatch,-1,96)
                                                         : selected->drums ? 36 : 60;
        const Component::SafePointer<LibraryBrowser> safe(this);
        if (!studio.addInstrumentLayer(voice) || !safe) return;
        if (listenAfter && studio.track() && studio.track()->id==savedTarget && studio.selectedTrack==index)
            studio.audio.preview(index,note,96.f/127.f);
        refreshActions();
    }
    void timerCallback() override {
        if(const auto revision=sampleSources21();revision!=sampleRevision||pluginRevision!=studio.pluginRevision28){
            const auto key=current()?current()->key:String();
            const auto category=group.getText();
            auto updated=buildCatalog(&studio.audio.plugins);
            visible.clear(); // Rows index the old catalogue until filter() runs.
            catalog=std::move(updated);
            sampleRevision=revision;
            pluginRevision=studio.pluginRevision28;famiAvailable=setup::famisynthInstalled();
            selectSource(selectedSource);
            for(int i=1;i<group.getNumItems();++i)if(group.getItemText(i)==category){
                group.setSelectedItemIndex(i,dontSendNotification);
                filter();
                break;
            }
            for(int row=0;row<getNumRows();++row)if(at(row)->key==key){
                list.selectRow(row);
                list.scrollToEnsureRowIsOnscreen(row);
                break;
            }
        }
        refreshActions();
    }
    void refreshActions() {
        const auto* t = studio.track();
        hasTarget = t && t->instrument != "audio" && !t->reference && t->frozenFile.isEmpty();
        if (t && (t->id != targetId || lastRevision != studio.revision())) {
            lastRevision = studio.revision();
            programChanges = std::any_of(t->clips.begin(), t->clips.end(), [](const Clip& clip) {
                return std::any_of(clip.controls.begin(), clip.controls.end(), [](MidiControl event) {
                    return event.controller == 130;
                });
            });
        }
        targetId = t ? t->id : String();
        const bool available = canEdit();
        const bool offer=current()&&current()->kind=="fami"&&!famiAvailable;
        const bool ready = available && current() && !offer;
        apply.setButtonText(offer?ko("설치 방법 보기…"):ko("선택 트랙에 적용"));
        create.setEnabled(ready && studio.project.tracks.size() < limits21::tracks);
        audition.setEnabled(ready);
        apply.setEnabled((available&&offer)||(ready&&hasTarget));
        layers.setEnabled(available && hasTarget);
        append.setEnabled(ready && hasTarget && current()->layerable() && t->layers.size()<3);
        append.setTooltip(!hasTarget ? ko("편집할 MIDI 트랙을 선택하세요.") :
            t->layers.size()>=3 ? ko("Layer가 가득 찼습니다. ‘Layer 편집’에서 정리하세요.") :
            current() && !current()->layerable() ? ko("이 악기는 기본 악기로만 사용할 수 있습니다.") :
            ko("기본 악기를 유지하고 같은 음표로 함께 연주   Cmd/Ctrl+L"));
        String caption;
        if (!available) caption = ko("녹음이나 내보내기가 끝나면 적용할 수 있습니다.");
        else if (offer) caption=ko("FAMISYNTH-II · 선택 설치");
        else if (t && t->frozenFile.isNotEmpty()) caption = ko("선택한 트랙의 Freeze를 해제하거나 새 트랙에 추가하세요.");
        else if (!hasTarget) caption = ko("MIDI 트랙을 선택하거나 새 트랙에 추가하세요.");
        else if (programChanges && current() && current()->kind == "gm")
            caption = ko("트랙 ") + String(studio.selectedTrack + 1) + ko("   ·   MIDI Program Change가 재생 중 음색을 바꿀 수 있습니다.");
        else {
            caption = ko("선택 트랙  ") + String(studio.selectedTrack + 1) + "  " + displayText(t->name) + ko("   ·   ");
            if (isSampleLibrary(t->instrument))
                caption << instrumentLabel(*t) << "  " << samplePatchName(t->instrument, t->samplePatch);
            else if (t->instrument == "gm")
                caption << "GM  " << (t->midiChannel == 10 ? "Drum Kit" : MidiMessage::getGMInstrumentName(t->gmProgram));
            else caption << soundLabel(*t);
            if (!t->layers.empty()) caption << ko("   ·   Layer ") << String((int)t->layers.size()) << "/3";
        }
        if (targetLabel != caption) {
            apply.setTooltip(hasTarget&&!offer?caption+ko("\n선택 트랙의 악기만 변경합니다. MIDI와 믹서 설정은 유지됩니다."):caption);
            targetLabel = caption;
            repaint(0, getHeight() - footer, getWidth(), footer);
        }
    }

    void listen(){
        if(!current()||!canEdit()||(current()->kind=="fami"&&!famiAvailable))return;
        const auto preset=*current(); // A plug-in may pump messages during loading.
        const auto* p=&preset;
        Track target;p->assign(target);
        const int key=isSampleLibrary(p->kind)?samplePreviewNote(p->kind,p->patch,-1,96):(p->drums?36:60);
        auto result=studio.audio.audition(target,key);
        if(result.failed())studio.showError(result.getErrorMessage());
        else studio.showStatus(ko("미리 듣기 · ")+p->title);
    }

    void load(bool addTrack) {
        studio.audio.stopAudition();
        if (!current() || !canEdit()) return;
        const auto preset=*current();
        const auto* p=&preset;
        if (p->kind=="fami"&&!setup::famisynthInstalled()) {
            studio.openSetup({setup::AddOn::famisynth});
            return;
        }
        auto* t = studio.track();
        auto& project = studio.project;
        if (addTrack && project.tracks.size() >= limits21::tracks) return;
        if (!addTrack && !validTarget()) {
            refreshActions();
            return;
        }
        const int index = addTrack ? (int)project.tracks.size() : studio.selectedTrack;
        if (addTrack || !p->loaded(*t) || !studio.audio.processor(index)) {
            studio.pollEdits25(true);
            if (!addTrack) {
                studio.audio.captureStates(project,index);
                studio.closeTrackEditor23(t->id);
            }
            auto candidate = project;
            if (addTrack) {
                Track track;
                track.name = p->title;
                if(isSampleLibrary(p->kind))track.gain=sampleGain25(p->kind,p->patch);
                track.colour = trackColour(index);
                if (p->drums) track.space = 0;
                Clip clip;
                clip.name = track.name + " 01";
                if (const auto* anchor = studio.clip(); studio.inPatternMode() && anchor) {
                    clip.start = anchor->start;
                    clip.length = anchor->length;
                    clip.name = anchor->name;
                } else {
                    clip.start = project.barStart(jlimit(0., 65532., studio.audio.position()));
                    clip.length = jmin(65536., project.beatForBar(project.barNumber(clip.start) + 3)) - clip.start;
                }
                track.clips.push_back(std::move(clip));
                candidate.tracks.push_back(std::move(track));
            }
            p->assign(candidate.tracks[(size_t)index]);
            candidate.validateSidechains();
            // The sounds of Monginst differ only in their state.
            const auto error = !addTrack && p->sound>=0 && isMonginst(*t) ? studio.audio.switchSound(project,candidate)
                                                                          : studio.audio.setProject(candidate);
            if (!studio.audio.processor(index)) {
                studio.audio.setProject(project, true);
                studio.refreshInspector();
                studio.showError(error.isEmpty() ? ko("악기 파일을 열 수 없습니다.") : error);
                return;
            }
            // Commit one undo step only after the engine has actually loaded the new processor.
            studio.recordUndo();
            if (addTrack) {
                project.tracks.push_back(std::move(candidate.tracks.back()));
                studio.arrangement.clearSelection();
                studio.arrangement.resized();
                studio.select(index, 0);
            } else {
                p->assign(*t);
                project.validateSidechains();
            }
            studio.dirty = true;
            studio.refreshInspector();
            studio.arrangement.repaint();
            studio.piano.repaint();
            studio.showStatus((addTrack ? ko("트랙 추가됨 · ") : ko("악기 변경됨 · ")) + p->title);
        }
        if (preview.getToggleState()) {
            const auto& target = project.tracks[(size_t)index];
            const int key = isSampleLibrary(p->kind) ? samplePreviewNote(p->kind, p->patch, target.sampleSwitch, 96)
                                                     : p->drums ? 36 : 60;
            studio.audio.preview(index, key, 96.f / 127.f);
        }
        refreshActions();
    }
};

Component* makeBrowser(Studio& studio) { return new LibraryBrowser(studio); }

bool verifyBrowserCatalog() {
    const auto presets = buildCatalog();
    std::set<String> keys;
    int programs = 0, kits = 0, chips = 0;
    Track t;
    t.clips.emplace_back();
    t.clips.back().controls.push_back({0, 7, 82});
    t.midiChannel = 4;
    const auto clips = t.clips;
    for (const auto& p : presets) {
        if (!keys.insert(p.key).second || p.title.isEmpty()) return false;
        p.assign(t);
        if (!p.loaded(t) || t.clips != clips) return false;
        if (p.drums) {
            if (t.midiChannel != 10 || !p.matches({"GM", ko("드럼")})) return false;
            ++kits;
        } else if (p.kind == "gm") {
            if (t.midiChannel != 4 || t.gmProgram != programs++) return false;
        } else if (p.source == chip) {
            if (!p.matches({ko("칩튠")}) || t.midiChannel == 10) return false;
            ++chips;
        }
    }
    return programs == 128 && kits == 1 && chips == 2;
}

bool verifyBrowser10() {
    KnownPluginList plugins;
    PluginDescription vial;
    vial.name="Vial";
    vial.pluginFormatName="VST3";
    vial.manufacturerName="Vial Audio";
    vial.uniqueId=42;
    vial.isInstrument=true;
    vial.fileOrIdentifier=setup::bundledFolder().getChildFile("Vial.vst3").getFullPathName();
    plugins.addType(vial);
    const auto presets=buildCatalog(&plugins);
    Roles found;
    int chips=0;
    for (const auto& p:presets) {
        if (p.tags.none() || !p.fits(Role::any) || p.shortTitle().isEmpty()) return false;
        found |= p.tags;
        if (p.fits(Role::chips)) ++chips;
        if (p.layerable() == (p.kind=="fami")) return false;
        if (p.layerable()) {
            Track layer;
            p.assign(layer);
            if (!p.loaded(layer) || !layer.clips.empty() || !layer.audioClips.empty() ||
                !layer.layers.empty() || monginstSound(layer.pluginState)!=jmax(0,p.sound) || !layer.frozenFile.isEmpty()) return false;
        }
    }
    auto match=[&](String id,Role tag,StringArray words) {
        return std::any_of(presets.begin(),presets.end(),[&](const Preset& p) {
            return p.key==id && p.fits(tag) && p.matches(words);
        });
    };
    if (File(setup::monginst().fileOrIdentifier).exists() &&
        (!match("vst3|Monginst",Role::keys,{"Monginst","Hikari Grand",ko("히카리그랜드"),"piano",ko("릴리즈컷")}) ||
         !match("vst3|Monginst",Role::keys,{"popcutgrand",ko("팝컷그랜드")}) ||
          match("vst3|Monginst",Role::synth,{}) || match("vst3|Monginst",Role::keys,StringArray(ko("노조미"))) ||
         !match("vst3|Monginst|Nozomi Jazz",Role::keys,{"Monginst",ko("노조미재즈"),"piano"}))) return false;
    if (chips!=2 || found.count()!=std::size(roles)-1 ||
        !match("gm|0",Role::keys,{ko("건반"),"Piano"}) ||
        !match("gm|10",Role::bells,{ko("오르골"),"GM"}) ||
        !match("gm|45",Role::pluck,{ko("피치카토"),"strings"}) ||
        !match("gm|89",Role::pad,{ko("패드"),"warm"}) ||
        !match("gm|drums",Role::drums,{ko("킥"),"snare"}) ||
        !match("sana|",Role::chips,{"8-bit",ko("사나")}) ||
        !match("fami|",Role::chips,{ko("FAMISYNTH-Ⅱ")}) ||
        !match("vst3|Vial",Role::synth,{ko("바이알"),"wavetable"}) ||
        match("gm|70",Role::bass,{}) || match("gm|drums",Role::keys,{}) ||
        match("vst3|Vial",Role::chips,{})) return false;
    const auto test=[&](const char* name,Role tag) {
        return classify("vcsl",name,0,false,vcsl).test((size_t)tag);
    };
    return test("Wine Glasses - Slow",Role::bells) && test("TX81Z - FM Piano",Role::synth) &&
           test("Solo Violin - Pizzicato",Role::pluck) && test("Solo Violin - Pizzicato",Role::strings) &&
           test("GM Percussion",Role::drums) && !test("Bass Drum 2",Role::bass) &&
           !test("Harpsichord, French",Role::pluck);
}
} // namespace hw
