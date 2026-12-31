#include "Groove11.h"
#include "PixelIcons.h"
#include "SampleLibrary.h"
#include "Studio.h"
#include "Patterns.h"
#include "Mpe22.h"

namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;

void caption(Graphics& g, const String& value, Rectangle<int> area, Colour colour,
             Justification align = Justification::centredLeft) {
    g.setColour(colour);
    g.setFont(FontOptions(13.f));
    g.drawText(value, area, align, true);
}

String drumName(int pitch) {
    switch (pitch) {
    case 35:
        return "Kick 2";
    case 36:
        return "Kick";
    case 37:
        return "Rim";
    case 38:
        return "Snare";
    case 39:
        return "Clap";
    case 40:
        return "Snare 2";
    case 41:
        return "Floor Tom";
    case 42:
        return "Hat Cl.";
    case 43:
        return "Tom Low";
    case 44:
        return "Pedal Hat";
    case 45:
        return "Tom 1";
    case 46:
        return "Hat Op.";
    case 47:
        return "Tom 2";
    case 48:
        return "Tom 3";
    case 49:
        return "Crash";
    case 50:
        return "Tom 4";
    case 51:
        return "Ride";
    case 52:
        return "China";
    case 53:
        return "Bell";
    case 54:
        return "Tamb.";
    case 55:
        return "Splash";
    case 56:
        return "Cowbell";
    case 57:
        return "Crash 2";
    case 59:
        return "Ride 2";
    default:
        return pitchName(pitch);
    }
}

bool isKit(const Track* track) {
    return track && (track->instrument == "drumsampler" || (track->instrument == "gm" && track->midiChannel == 10) ||
                     (track->instrument == "vsco2" && track->samplePatch == "GM-StylePerc.sfz"));
}
String kitName(const Track& track, int pitch) {
    if (auto it=track.grid.names.find(pitch);it!=track.grid.names.end())return it->second;
    if (track.instrument!="drumsampler")return drumName(pitch);
    const auto it=track.drumPads.find(pitch);
    if (it==track.drumPads.end())return pitchName(pitch);
    return it->second.name.isNotEmpty()?it->second.name:File(it->second.file).getFileNameWithoutExtension();
}
constexpr int notePanLane = -2, velocityLane = -1, bendLane = 128, pressureLane = 129;
constexpr int perKeyFirst = 131, perKeyLast = perKeyFirst + 127;
constexpr int clearLaneAction = 1000, linearLaneAction = 1001, selectPanAction = 1002;
constexpr int curveBase = 1010, selectLaneAction = 1020, removeRangeAction = 1021;
constexpr int editBase = 1030;
enum class LaneEdit { set, offset, reset, invert, reverse, smooth, thin, straight, slow, fast, sCurve };
enum class Curve { straight, slow, fast, smooth };
double curveAt(Curve shape, double t) {
    if (shape == Curve::slow) return t * t;
    if (shape == Curve::fast) return t * (2. - t);
    if (shape == Curve::smooth) return t * t * (3. - 2. * t);
    return t;
}
edit::Marquee marqueeMode(const ModifierKeys& mods) {
    if (mods.isAltDown()) return edit::Marquee::subtract;
    if (mods.isShiftDown()) return mods.isCommandDown() ? edit::Marquee::toggle : edit::Marquee::add;
    return edit::Marquee::replace;
}
// Compare actual pointer positions, including on a fast release that has no drag event.
// Stay latched in marquee mode once the threshold is crossed, even after a reversal.
bool crossedClickRadius(Point<float> origin, Point<float> pointer) {
    return origin.getDistanceSquaredFrom(pointer) > 25.f;
}
float panAtPosition(float fraction) {
    const float value = jlimit(-1.f,1.f,fraction * 2.f - 1.f);
    return std::abs(value) <= .035f ? 0.f : std::round(value * 100.f) / 100.f;
}
String panLabel(float value) {
    return value == 0 ? String("C") : (value < 0 ? "L " : "R ") + String(roundToInt(std::abs(value) * 100));
}
constexpr int controlLimit = limits21::events;
constexpr double tick = 1. / 960., epsilon = 1.e-8;
using Points = std::vector<MidiControl>;

int maxValue(int key) { return key == bendLane ? 16383 : 127; }
int baseline(int key) {
    if (key == bendLane) return 8192;
    if (key == 10) return 64;
    if (key == 7 || key == 11) return 127;
    return 0;
}
bool binaryPedal(int key) { return key >= 64 && key <= 69; }
// Repeated bank/RPN data, increments and channel mode commands may have
// distinct effects even when the MIDI payload is identical.
bool mayThin(int key) {
    return key != 0 && key != 32 && key != 6 && key != 38 &&
           !(key >= 96 && key <= 101) && !(key >= 120 && key <= 127);
}
int graphValue(int key, double position, bool fine) {
    const int value = roundToInt(jlimit(0., 1., position) * maxValue(key));
    if (binaryPedal(key) && !fine) return value >= 64 ? 127 : 0;
    if (!fine && (key == 10 || key == bendLane) && std::abs(position - .5) <= .016) return baseline(key);
    return value;
}

String laneName(int key, bool shortName = false) {
    if (key >= perKeyFirst && key <= perKeyLast) {
        auto note = pitchName(key - perKeyFirst);
        return shortName ? note : "Poly Aftertouch   " + note;
    }
    switch (key) {
    case velocityLane: return "Velocity";
    case notePanLane: return shortName ? "N. Pan" : "Note Pan";
    case bendLane: return shortName ? "Bend" : "Pitch Bend";
    case pressureLane: return shortName ? "Press." : "Channel Aftertouch";
    case 1: return shortName ? "Mod" : "CC1   Mod Wheel";
    case 7: return shortName ? "Volume" : "CC7   Volume";
    case 10: return shortName ? "Pan" : "CC10   Pan";
    case 11: return shortName ? "Expr." : "CC11   Expression";
    case 64: return shortName ? "Pedal" : "CC64   Sustain";
    default: {
        auto title = "CC" + String(key);
        if (!shortName)
            if (auto* name = MidiMessage::getControllerName(key)) title += "   " + String(name);
        return title;
    }
    }
}

String valueLabel(int key, int value) {
    if (key == bendLane) return (value > 8192 ? "+" : String()) + String(value - 8192);
    if (key == notePanLane) return panLabel(value / 100.f);
    if (key == 10) return value == 64 ? "C" : (value < 64 ? "L " : "R ") + String(std::abs(value - 64));
    if (binaryPedal(key)) return (value >= 64 ? "On " : "Off ") + String(value);
    return String(value);
}

double snapBeat(double beat, double step, double length) {
    // An event exactly at a part end is skipped by both the player and the MIDI writer.
    const double last = jmax(0., std::ceil(length / tick - epsilon) - 1.) * tick;
    return jlimit(0., last, std::round(beat / step) * step);
}

auto firstAt(const Points& points, double at) {
    return std::lower_bound(points.begin(), points.end(), at - epsilon,
                            [](const auto& p, double b) { return p.beat < b; });
}
auto after(const Points& points, double at) {
    return std::upper_bound(points.begin(), points.end(), at + epsilon,
                            [](double b, const auto& p) { return b < p.beat; });
}

void wipe(Points& points, double lo, double hi) {
    points.erase(firstAt(points, lo), after(points, hi));
}

void putPoint(Points& points, MidiControl p) {
    wipe(points, p.beat, p.beat);
    points.insert(firstAt(points, p.beat), p);
}

// Write actual MIDI events, so pitch bends and CC ramps work on the native path,
// in plug-ins and on MIDI export without expanding the file format.
void stroke(Points& points, MidiControl from, MidiControl to, double spacing, bool fine,
            Curve shape = Curve::straight) {
    const double span = std::abs(to.beat - from.beat);
    if (span < epsilon) {
        putPoint(points, to);
        return;
    }
    if (from.beat > to.beat) std::swap(from, to);
    const int key = from.controller;
    const int count = jlimit(1, 1024, (int)std::ceil(span / jmax(tick, spacing) - epsilon));
    Points ramp;
    ramp.reserve((size_t)count + 1);
    ramp.push_back(from);
    for (int i = 1; i < count; ++i) {
        const double fraction = (double)i / count;
        // The centre detent only applies under the pointer. Intermediate events
        // retain their full resolution, including a bend through the centre.
        const int raw = roundToInt(from.value + curveAt(shape, fraction) * (to.value - from.value));
        const int v = binaryPedal(key) && !fine ? (raw >= 64 ? 127 : 0) : raw;
        if (v == ramp.back().value) continue;
        const double at = std::round((from.beat + fraction * span) / tick) * tick;
        if (at > ramp.back().beat + epsilon && at < to.beat - epsilon) ramp.push_back({at, key, v});
    }
    ramp.push_back(to);
    wipe(points, from.beat, to.beat);
    points.insert(firstAt(points, from.beat), ramp.begin(), ramp.end());
}

struct EventRange {
    int first = 0, end = 0;
    int size() const { return end - first; }
    bool valid(const Points& data) const { return first >= 0 && first < end && end <= (int)data.size(); }
    bool contains(int i) const { return i >= first && i < end; }
};
EventRange rangeAt(const Points& data, double a, double b) {
    if (a > b) std::swap(a,b);
    return {(int)(firstAt(data,a)-data.begin()), (int)(after(data,b)-data.begin())};
}

// A range translates as a group. Stop against the next unselected point,
// preserving imported sub-tick timings and repeated events on the same beat.
void slideRange(Points& data, EventRange r, double length, double dt, int dv) {
    if (!r.valid(data)) return;
    const auto& a = data[(size_t)r.first];
    const auto& b = data[(size_t)r.end-1];
    const double left = r.first ? data[(size_t)r.first-1].beat + tick : 0.;
    const double right = (r.end == (int)data.size() ? length : data[(size_t)r.end].beat) - tick;
    dt = jlimit(jmin(0., left-a.beat), jmax(0., right-b.beat), dt);
    const auto [low, high] = std::minmax_element(data.begin()+r.first,data.begin()+r.end,
        [](const auto& x, const auto& y) { return x.value < y.value; });
    dv = jlimit(-low->value, maxValue(a.controller)-high->value, dv);
    for (int i=r.first; i<r.end; ++i) {
        data[(size_t)i].beat += dt;
        data[(size_t)i].value += dv;
    }
}

// Numeric edits use signed Bend values. An offset must fit the whole selection
// so peaks do not flatten when moving several events together.
std::pair<int, int> inputLimits(const Points& data, EventRange r, bool offset) {
    if (!r.valid(data)) return {0,0};
    const auto first = data.begin() + r.first;
    const int top = maxValue(first->controller);
    if (!offset) return first->controller == bendLane ? std::pair{-8192,8191} : std::pair{0,top};
    const auto [lo,hi] = std::minmax_element(first, data.begin() + r.end,
        [](const auto& a, const auto& b) { return a.value < b.value; });
    return {-lo->value, top-hi->value};
}

bool readLaneNumber(String text, int lo, int hi, int& value) {
    const bool negative = text.startsWithChar('-');
    if (negative || text.startsWithChar('+')) text = text.substring(1);
    if (text.isEmpty() || text.length() > 5 || !text.containsOnly("0123456789")) return false;
    value = text.getIntValue() * (negative ? -1 : 1);
    return lo <= value && value <= hi;
}

// Keep all original timestamps and both endpoints of a reshaped curve.
// The source remains immutable so smoothing never feeds back into itself.
void editLane(const Points& src, Points& dst, EventRange& r, LaneEdit op, int amount, bool linear) {
    if (!r.valid(src)) return;
    const auto& first = src[(size_t)r.first];
    const auto& last = src[(size_t)r.end-1];
    const int key = first.controller, top = maxValue(key);
    if (op == LaneEdit::thin) {
        if (!mayThin(key)) return;
        int write = r.first;
        for (int i = r.first; i < r.end; ++i) {
            const auto& p = src[(size_t)i];
            if (i > r.first && i+1 < r.end) {
                const auto& a = src[(size_t)i-1];
                const auto& b = src[(size_t)i+1];
                // Retain coincident messages and the end of each Linear plateau.
                if (a.beat < p.beat && p.beat < b.beat && a.value == p.value &&
                    (!linear || p.value == b.value)) continue;
            }
            dst[(size_t)write++] = p;
        }
        dst.erase(dst.begin()+write, dst.begin()+r.end);
        r.end = write;
        return;
    }
    for (int i = r.first; i < r.end; ++i) {
        const auto& p = src[(size_t)i];
        int value = p.value;
        if (op == LaneEdit::set) value = amount + (key == bendLane ? 8192 : 0);
        else if (op == LaneEdit::offset) value += amount;
        else if (op == LaneEdit::reset) value = baseline(key);
        else if (op == LaneEdit::invert) {
            const bool centred = key == 10 || key == bendLane;
            value = centred && value != top ? 2*baseline(key) - value : top - value;
        }
        else if (op == LaneEdit::reverse) value = src[(size_t)(r.end-1-(i-r.first))].value;
        else if (i > r.first && i+1 < r.end && !binaryPedal(key)) {
            const auto& a = src[(size_t)i-1];
            const auto& b = src[(size_t)i+1];
            if (p.beat <= a.beat || b.beat <= p.beat) continue;
            if (op == LaneEdit::smooth) {
                const double lineValue = a.value + (b.value-a.value) * (p.beat-a.beat)/(b.beat-a.beat);
                value = roundToInt((value + lineValue) * .5);
            } else {
                const auto shape = (Curve)((int)op-(int)LaneEdit::straight);
                const double t = (p.beat-first.beat)/(last.beat-first.beat);
                value = roundToInt(first.value + (last.value-first.value) * curveAt(shape,t));
            }
        }
        dst[(size_t)i].value = jlimit(0,top,value);
    }
}

Points isolate(const Clip& c, int key) {
    Points result;
    for (const auto& e : c.controls)
        if (e.controller == key) result.push_back(e);
    return result;
}

// Keep unrelated messages, including plug-in automation and their order at
// coincident times. Preserve each original event's slot when only its value changes.
Points mergeLane(const Clip& c, int key, const Points& points) {
    Points result;
    result.reserve(c.controls.size() + points.size());
    auto it = points.begin();
    for (const auto& other : c.controls) {
        while (it != points.end() && it->beat < other.beat) result.push_back(*it++);
        if (other.controller != key)
            result.push_back(other);
        else if (it != points.end() && it->beat == other.beat)
            result.push_back(*it++);
    }
    result.insert(result.end(), it, points.end());
    return result;
}

bool fitsBudget(const Project& p, const Track* owner, const Clip& c, size_t size) {
    if (size <= c.controls.size()) return true;
    size_t total = 0;
    for(const auto& lane:p.controlTracks)total+=lane.controls.size();
    for (const auto& t : p.tracks) {
        for (const auto& part : t.clips) {
            const bool linked = &t == owner && c.patternId.isNotEmpty() && c.patternId == part.patternId;
            total += &part == &c || linked ? size : part.controls.size();
            if (total > controlLimit) return false;
        }
    }
    return true;
}

struct LaneButton final : TextButton {
    void paintButton(Graphics& g, bool over, bool pressed) override {
        auto r = getLocalBounds().toFloat().reduced(.5f);
        g.setColour(getToggleState() ? studio_ui::selection : control);
        g.fillRoundedRectangle(r, 4.f);
        g.setColour(over || pressed ? accent : line);
        g.drawRoundedRectangle(r, 4.f, 1.f);
        caption(g, getButtonText(), getLocalBounds().withTrimmedLeft(4).withTrimmedRight(14),
                getToggleState() ? accent : ink, Justification::centred);
        g.setColour(accent);
        pixel::centred(g,pixel::down,getWidth()-9.f,getHeight()*.5f);
    }
};
} // namespace

struct PianoRoll::ControllerEditor {
    PianoRoll& roll;
    Studio& studio;
    LaneButton chooser;
    int key = velocityLane, previousLane = 64;
    int preferredHeight = 80, initialHeight = 80;
    enum class Action { draw, move, line, remove, reset, range, slide };
    Action action = Action::draw;
    Curve shape = Curve::straight;
    enum NoteColours { byTrack, byVelocity, byPitch } colours=byTrack;
    EventRange range, before;
    double rangeLeft=0, rangeRight=0;
    Points original, draft, cached;
    uint64_t seen = 0;
    int seenTrack = -1, seenClip = -1, seenLane = -2;
    MidiControl anchor, last, hover;
    int held = -1;
    double sourceBeat = 0, lastRaw = 0;
    bool hovering = false, fine = false, moved = false;
    double snap = .25;

    explicit ControllerEditor(PianoRoll& p) : roll(p), studio(p.studio) {
        chooser.setWantsKeyboardFocus(false);
        chooser.onClick = [this] { menu(); };
        chooser.setTitle(String::fromUTF8("MIDI 레인 선택"));
        chooser.setButtonText("Velocity");
        chooser.setTooltip(String::fromUTF8("MIDI 레인 선택   V로 Velocity와 전환"));
        roll.addAndMakeVisible(chooser);
    }

    void layout() {
        roll.laneHeight = jlimit(80, jmax(80, jmin(360, roll.getHeight() / 2 - 20)), preferredHeight);
        chooser.setBounds(3, roll.laneBottom() + 7, keyWidth - 7, 25);
        chooser.setVisible(studio.clip() != nullptr);
    }

    void select(int selected) {
        if (selected < notePanLane || selected == 130 || selected > perKeyLast) return;
        roll.syncLayers();
        if (selected == notePanLane && !roll.supportsPan()) {
            studio.showStatus(String::fromUTF8("Note Pan은 Salamander, VCSL, VSCO 2 CE, GM, Drum Sampler에서 사용할 수 있습니다."));
            return;
        }
        roll.abortGesture();
        range = {};
        key = selected;
        if (key != velocityLane) previousLane = key;
        chooser.setButtonText(laneName(key, true));
        chooser.setToggleState(key != velocityLane, dontSendNotification);
        chooser.setTooltip(laneName(key) + String::fromUTF8("\nMIDI 레인 선택   V로 Velocity와 전환"));
        hovering = false;
        roll.repaint();
    }

    void menu() {
        auto* c = studio.clip();
        if (!c || studio.busy()) return;
        const int ti = studio.selectedTrack, ci = studio.selectedClip;
        const auto revision = studio.revision();
        std::array<int, perKeyLast + 1> counts{};
        for (const auto& e : c->controls)
            if (isPositiveAndBelow(e.controller, (int)counts.size())) ++counts[(size_t)e.controller];
        auto add = [&](PopupMenu& m, int id) {
            const auto n = id == velocityLane ? (int)c->notes.size() : counts[(size_t)id];
            m.addItem(id + 2, laneName(id) + (n ? "    (" + String(n) + ")" : String()), true, key == id);
        };
        PopupMenu menu;
        add(menu, velocityLane);
        menu.addItem(selectPanAction, roll.supportsPan() ? String("Note Pan    N") :
                     String::fromUTF8("Note Pan   ·   샘플 악기, GM, Drum Sampler 전용"), roll.supportsPan(), key == notePanLane);
        menu.addSeparator();
        for (int id : {64, 1, 128, 11, 7, 10, 129}) add(menu, id);
        PopupMenu poly;
        std::set<int> selectedPitches;
        const auto& notes = roll.displayedNotes();
        for (int i : roll.selection)
            if (isPositiveAndBelow(i, (int)notes.size())) selectedPitches.insert(notes[(size_t)i].pitch);
        if (!selectedPitches.empty()) {
            poly.addSectionHeader(String::fromUTF8("선택한 음표"));
            for (int pitch : selectedPitches) add(poly, perKeyFirst + pitch);
            poly.addSeparator();
        }
        for (int low = 0; low < 128; low += 12) {
            PopupMenu group;
            const int high = jmin(127, low + 11);
            for (int pitch = low; pitch <= high; ++pitch) add(group, perKeyFirst + pitch);
            poly.addSubMenu(pitchName(low) + " - " + pitchName(high), group, true, nullptr,
                             key >= perKeyFirst + low && key <= perKeyFirst + high);
        }
        menu.addSubMenu("Poly Aftertouch", poly);
        PopupMenu all;
        for (int low = 0; low < 128; low += 16) {
            PopupMenu group;
            for (int i = low; i < low + 16; ++i) add(group, i);
            all.addSubMenu("CC" + String(low) + " - " + String(low + 15), group, true, nullptr, key >= low && key < low + 16);
        }
        menu.addSubMenu(String::fromUTF8("전체 CC"), all);
        PopupMenu used;
        for (int k = 0; k < (int)counts.size(); ++k)
            if (k != 130 && counts[(size_t)k]) add(used, k);
        if (used.getNumItems()) menu.addSubMenu(String::fromUTF8("사용 중인 레인"), used);
        if (key >= 0) {
            menu.addSeparator();
            PopupMenu curves;
            const char* titles[] = {"직선", "천천히 시작", "천천히 끝", "S자 곡선"};
            for (int i=0; i<4; ++i)
                curves.addItem(curveBase+i, String::fromUTF8(titles[i]), true, (int)shape==i);
            menu.addSubMenu(String::fromUTF8("Shift 드래그 모양"),curves);
            menu.addItem(selectLaneAction, String::fromUTF8("레인 전체 선택"), counts[(size_t)key] > 0);
            const bool selected = hasRange();
            const bool canShape = range.size() >= 3 && !binaryPedal(key);
            PopupMenu edits, reshape;
            edits.addItem(editBase+(int)LaneEdit::set, String::fromUTF8("값 입력…    Enter"));
            edits.addItem(editBase+(int)LaneEdit::offset, String::fromUTF8("값 더하기…    Shift+Enter"));
            edits.addItem(editBase+(int)LaneEdit::reset, String::fromUTF8("기본값으로"));
            edits.addSeparator();
            edits.addItem(editBase+(int)LaneEdit::invert, String::fromUTF8("상하 반전"));
            edits.addItem(editBase+(int)LaneEdit::reverse, String::fromUTF8("값 순서 뒤집기"), range.size() >= 2);
            for (int i=0; i<4; ++i)
                reshape.addItem(editBase+(int)LaneEdit::straight+i, String::fromUTF8(titles[i]));
            edits.addSubMenu(String::fromUTF8("양 끝점 사이 곡선 적용"), reshape, canShape);
            edits.addItem(editBase+(int)LaneEdit::smooth, String::fromUTF8("부드럽게"), canShape);
            edits.addItem(editBase+(int)LaneEdit::thin, String::fromUTF8("반복값 정리"), range.size() >= 3 && mayThin(key));
            menu.addSubMenu(String::fromUTF8("선택한 점 편집"), edits, selected);
            menu.addItem(removeRangeAction,String::fromUTF8("선택한 점 삭제"),selected);
            if (isMixController(key))
                menu.addItem(linearLaneAction, "Linear", true, c->linearLanes.count(key) > 0);
            menu.addItem(clearLaneAction, String::fromUTF8("현재 레인 지우기"), counts[(size_t)key] > 0);
        }
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&chooser),
                           [safe = Component::SafePointer<PianoRoll>(&roll), ti, ci, revision, which = key](int id) {
            if (!safe || !safe->isShowing()) return;
            safe->grabKeyboardFocus();
            if (id <= 0) return;
            if (id == selectPanAction) {
                safe->setControllerLane(notePanLane);
                return;
            }
            if (id < clearLaneAction) {
                safe->setControllerLane(id - 2);
                return;
            }
            auto& host = safe->studio;
            auto* part = host.clip();
            if (!part || host.busy() || host.revision() != revision || host.selectedTrack != ti ||
                host.selectedClip != ci || safe->lane->key != which || host.audio.midiRecording()) return;
            auto& editor = *safe->lane;
            if (isPositiveAndBelow(id-curveBase,4)) {
                editor.shape = (Curve)(id-curveBase);
                editor.redraw();
                return;
            }
            if (id == selectLaneAction) { editor.selectLane(); return; }
            if (id == removeRangeAction) { editor.transform(0,0,true); return; }
            if (id >= editBase && id <= editBase+(int)LaneEdit::sCurve) {
                editor.editSelection((LaneEdit)(id-editBase));
                return;
            }
            editor.range = {};
            host.checkpoint();
            if (id == clearLaneAction) {
                std::erase_if(part->controls, [which](const auto& e) { return e.controller == which; });
                part->linearLanes.erase(which);
            } else if (!part->linearLanes.erase(which)) {
                part->linearLanes.insert(which);
            }
            host.changed();
            safe->repaint();
        });
    }

    const Points& points() {
        if (roll.mode == controlEdit) return draft;
        if (seen != studio.revision() || seenTrack != studio.selectedTrack || seenClip != studio.selectedClip ||
            seenLane != key) {
            range = {};
            seen = studio.revision();
            seenTrack = studio.selectedTrack;
            seenClip = studio.selectedClip;
            seenLane = key;
            cached = studio.clip() ? isolate(*studio.clip(), key) : Points{};
        }
        return cached;
    }

    double rawBeat(float x) const {
        return jlimit(0., jmax(0., studio.clip()->length - tick), roll.beatAt(x));
    }
    int floorY() const { return roll.getHeight() - barHeight - 7; }
    int height() const { return roll.laneHeight - 16; }
    float yAt(int value) const { return floorY() - height() * (float)value / maxValue(key); }
    float xAt(double beat) const { return keyWidth + (float)((beat - roll.offset) * roll.beatWidth); }

    MidiControl point(Point<float> p, double division, bool precise) const {
        const double pos = snapBeat(roll.beatAt(p.x), division, studio.clip()->length);
        const int v = graphValue(key, (floorY() - p.y) / height(), precise);
        return {pos, key, v};
    }

    int hit(Point<float> p) {
        const auto& data = points();
        constexpr float radius = 6;
        float closest = radius * radius;
        int index = -1;
        for (auto it = firstAt(data, roll.beatAt(p.x - radius)); it != data.end() &&
             it->beat <= roll.beatAt(p.x + radius); ++it) {
            const auto d = Point<float>(xAt(it->beat), yAt(it->value)).getDistanceSquaredFrom(p);
            if (d <= closest) {
                closest = d;
                index = (int)(it - data.begin());
            }
        }
        return index;
    }

    void movePointer(Point<float> p, const ModifierKeys& mods) {
        const auto* c = studio.clip();
        const bool visible = c && p.x >= keyWidth && p.x <= xAt(c->length) && p.y >= roll.laneBottom() &&
                             p.y < roll.getHeight() - barHeight;
        const bool was = hovering;
        hovering = visible;
        held = -1;
        if (visible) {
            hover = point(p, roll.unit(mods), mods.isAltDown());
            if (key == notePanLane) hover.value = roundToInt(100 * panAtPosition((floorY()-p.y)/height()));
            else if (key == velocityLane) hover.value = jmax(1, hover.value);
            else {
                held = hit(p);
                if (held >= 0) hover = points()[(size_t)held];
            }
        }
        if (visible || was) redraw();
    }

    bool hasRange() { return key >= 0 && range.valid(points()); }
    void editSelection(LaneEdit op) {
        if (roll.mode != none || studio.busy() || studio.audio.midiRecording() || !hasRange()) return;
        if (op != LaneEdit::set && op != LaneEdit::offset) {
            applyEdit(op,0);
            return;
        }
        const bool offset = op == LaneEdit::offset;
        const auto& data = points();
        const auto [lo,hi] = inputLimits(data,range,offset);
        if (offset && lo == hi) {
            studio.showStatus(String::fromUTF8("선택한 점에 최솟값과 최댓값이 모두 있어 더 이동할 수 없습니다."));
            return;
        }
        const int value = offset ? 0 : data[(size_t)range.first].value - (key == bendLane ? 8192 : 0);
        const auto title = laneName(key) + String::fromUTF8(offset ? " · 값 더하기" : " · 값 입력");
        const auto label = String::fromUTF8("선택 ") + String(range.size()) + String::fromUTF8("개    ") +
                           String(lo) + " ~ " + String(hi);
        studio.inputValue(title,label,String(value),
            [safe = Component::SafePointer<PianoRoll>(&roll), op, lo, hi, selected = range, which = key,
             rev = studio.revision(), ti = studio.selectedTrack, ci = studio.selectedClip](String text) {
                if (!safe || !safe->isShowing() || safe->mode != none) return;
                auto& editor = *safe->lane;
                auto& host = safe->studio;
                if (host.busy() || host.audio.midiRecording() || host.revision() != rev ||
                    host.selectedTrack != ti || host.selectedClip != ci || editor.key != which ||
                    !editor.hasRange() || editor.range.first != selected.first || editor.range.end != selected.end)
                    return;
                int number = 0;
                if (readLaneNumber(text,lo,hi,number)) editor.applyEdit(op,number);
                else host.showStatus(String(lo) + " ~ " + String(hi) + String::fromUTF8(" 사이의 정수를 입력해 주세요."));
            });
    }
    void applyEdit(LaneEdit op, int value) {
        if (!studio.clip() || !hasRange()) return;
        original = points();
        draft = original;
        editLane(original,draft,range,op,value,studio.clip()->linearLanes.count(key) != 0);
        commit();
        hovering = false;
        original.clear();
        draft.clear();
        redraw();
    }
    void selectLane() {
        const auto n = (int)points().size();
        range = {0,n};
        hovering=false;
        if (n) roll.selection.clear();
        roll.repaint();
    }
    void transform(double dt, int dv, bool remove) {
        if (!hasRange() || studio.busy() || studio.audio.midiRecording()) return;
        original = points();
        draft = original;
        if (remove) {
            draft.erase(draft.begin()+range.first,draft.begin()+range.end);
            range = {};
        } else {
            slideRange(draft,range,studio.clip()->length,dt,dv);
        }
        commit();
        hovering = false;
        original.clear();
        draft.clear();
        redraw();
    }
    void keepRangeAfterCommit() {
        // Keep the index range linked to this exact revision only.
        cached = draft;
        seen = studio.revision();
    }
    void begin(const MouseEvent& e) {
        if (!studio.clip() || studio.audio.midiRecording() || roll.beatAt(e.position.x) >= studio.clip()->length)
            return;
        const auto start = e.position;
        held = hit(start);
        original = points();
        draft = original;
        before = range;
        fine = e.mods.isAltDown();
        snap = roll.unit(e.mods);
        action = e.mods.isCommandDown() && e.mods.isShiftDown() ? Action::range :
                 e.mods.isPopupMenu() || roll.tool == Erase ? Action::remove :
                 e.mods.isCommandDown() ? Action::reset :
                 e.mods.isShiftDown() ? Action::line :
                 range.contains(held) ? Action::slide :
                 held >= 0 ? Action::move : Action::draw;
        if (action != Action::slide) range = {};
        hovering = true;
        roll.mode = controlEdit;
        anchor = held >= 0 && (action == Action::move || action == Action::line || action == Action::slide)
                     ? original[(size_t)held] : point(start, snap, fine);
        if (action == Action::reset) {
            if (held >= 0) anchor.beat = original[(size_t)held].beat;
            anchor.value = baseline(key);
        }
        sourceBeat = lastRaw = rawBeat(start.x);
        moved = false;
        last = hover = anchor;
        if (action == Action::range) {
            rangeLeft = rangeRight = held >= 0 ? original[(size_t)held].beat : sourceBeat;
            range = rangeAt(original,rangeLeft,rangeRight);
            roll.selection.clear();
            roll.repaint();
        } else if (action == Action::remove) eraseAt(lastRaw);
        else if (action == Action::reset && held >= 0) draft[(size_t)held].value = anchor.value;
        else if (action == Action::draw || action == Action::reset) putPoint(draft, anchor);
        redraw();
    }

    void eraseAt(double raw) {
        const double radius = jmin(5. / roll.beatWidth, studio.snap * .45);
        const double lo = jmin(raw, lastRaw), hi = jmax(raw, lastRaw);
        if (!moved && held >= 0) {
            draft.erase(draft.begin() + held);
        } else {
            wipe(draft, lo - radius, hi + radius);
        }
        lastRaw = raw;
    }

    void drag(Point<float> p) {
        p.x = jlimit((float)keyWidth, jmax((float)keyWidth, (float)roll.getWidth() - 1), p.x);
        const double raw = rawBeat(p.x);
        const auto next = point(p, snap, fine);
        if (action == Action::remove && raw == lastRaw && !moved) return;
        if (action == Action::line && !moved && p.getDistanceFrom(roll.down) < 2) return;
        hover = next;
        if (action == Action::range) {
            rangeRight = raw;
            range = rangeAt(original,rangeLeft,rangeRight);
        } else if (action == Action::slide) {
            const double dt = std::round((raw-sourceBeat)/snap)*snap;
            const int dv = roundToInt((roll.down.y-p.y)*maxValue(key)/height());
            draft = original;
            slideRange(draft,range,studio.clip()->length,dt,dv);
            hover = draft[(size_t)held];
        } else if (action == Action::remove) {
            moved = true;
            eraseAt(raw);
        } else if (action == Action::move) {
            if (!moved && p.getDistanceFrom(roll.down) < 2) return;
            moved = true;
            draft = original;
            // Vertical drags preserve the timestamp of unsnapped imported data.
            if (std::abs(p.x - roll.down.x) <= 3.f) hover.beat = anchor.beat;
            else hover.beat = snapBeat(anchor.beat + raw - sourceBeat, snap, studio.clip()->length);
            if (hover.beat == anchor.beat) {
                // Other events on this tick can be meaningful (e.g. pedal off/on).
                draft[(size_t)held].value = hover.value;
            } else {
                draft.erase(draft.begin() + held);
                putPoint(draft, hover);
            }
        } else if (action == Action::line) {
            moved = true;
            draft = original;
            // At most one event per MIDI tick; cap density for long strokes.
            stroke(draft, anchor, next, jmin(snap, 1. / 48.), fine, shape);
        } else {
            if (action == Action::reset) hover.value = baseline(key);
            stroke(draft, last, hover, jmax(snap, 1. / roll.beatWidth), fine);
        }
        last = hover;
        redraw();
    }

    void commit() {
        auto* c = studio.clip();
        if (!c || draft == original || studio.busy() || studio.audio.midiRecording()) return;
        if (!fitsBudget(studio.project, studio.track(), *c, c->controls.size() - original.size() + draft.size())) {
            studio.showStatus(String::fromUTF8("MIDI 컨트롤 이벤트 100만 개 한도를 초과해 편집을 취소했습니다."));
            return;
        }
        auto merged = mergeLane(*c, key, draft);
        studio.checkpoint();
        c->controls = std::move(merged);
        studio.changed();
        keepRangeAfterCommit();
    }

    void redraw() { roll.repaint(0, roll.laneBottom(), roll.getWidth(), roll.laneHeight); }

    void paintHeader(Graphics& g) {
        const int top = roll.laneBottom();
        g.setColour(roll.mode == laneResize ? ink : line);
        g.drawHorizontalLine(top, 0, (float)roll.getWidth());
        g.setColour(keyWhite.withAlpha(.7f));
        g.fillRoundedRectangle(roll.getWidth() * .5f - 16, top - 1.f, 32, 3, 1.f);
        String sub = key == notePanLane ? "R / L" :
                     key == velocityLane ? "1 - 127" :
                     key == bendLane ? "14 bit" :
                     key == pressureLane ? "Channel" :
                     key >= perKeyFirst ? "Poly AT" : "CC" + String(key);
        caption(g, sub, {2, top + 34, keyWidth - 5, 18}, keyWhite, Justification::centred);
        String second;
        if (key >= 0 && range.valid(points()))
            second = String::fromUTF8("선택 ")+String(range.size());
        else if (hovering)
            second = valueLabel(key, hover.value);
        else if (key >= 0)
            second = String((int)points().size()) + String::fromUTF8("개");
        caption(g, second, {2, top + 53, keyWidth - 5, 19}, range.size() ? accent : hovering ? ink : muted, Justification::centred);
    }

    String readout() const {
        if (key == velocityLane || !studio.clip()) return {};
        const auto title = laneName(key);
        if (!hovering) return title;
        return String(hover.beat, 3) + "   " + valueLabel(key, hover.value) + String::fromUTF8("   ·   ") + title;
    }

    void paintData(Graphics& g, Colour colour) {
        auto* c = studio.clip();
        if (!c || key < 0) return;
        const auto& data = points();
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(keyWidth, roll.laneBottom() + 3, roll.getWidth() - keyWidth, roll.laneHeight - 3);
        if (g.isClipEmpty()) return;
        const auto area = g.getClipBounds();
        const float left = (float)area.getX() - 5, right = (float)area.getRight() + 5;
        const double atLeft = roll.beatAt(left), atRight = roll.beatAt(right);
        const bool centred = key == 10 || key == bendLane;
        const bool linear = c->linearLanes.count(key);
        const float base = yAt(centred ? baseline(key) : 0);
        const bool marking = roll.mode == controlEdit && action == Action::range;
        if (marking || range.valid(data)) {
            const float a = xAt(marking ? jmin(rangeLeft,rangeRight) : data[(size_t)range.first].beat);
            const float b = xAt(marking ? jmax(rangeLeft,rangeRight) : data[(size_t)range.end-1].beat);
            g.setColour(accent.withAlpha(.16f));
            g.fillRect(a-3, (float)roll.laneBottom()+4, b-a+6, (float)roll.laneHeight-7);
            g.setColour(accent);
            g.drawHorizontalLine(roll.laneBottom()+5,a-3,b+3);
        }
        if (centred || binaryPedal(key)) {
            g.setColour(ink.withAlpha(.24f));
            g.drawHorizontalLine(roundToInt(yAt(centred ? baseline(key) : 64)), left, right);
        }
        auto it = firstAt(data, atLeft);
        float x = left, y = yAt(baseline(key));
        if (it != data.begin()) {
            auto previous = std::prev(it);
            y = yAt(previous->value);
            if (linear && it != data.end() && it->beat > previous->beat)
                y += (yAt(it->value) - y) * (float)((atLeft - previous->beat) / (it->beat - previous->beat));
        }
        bool hasPoint = it != data.begin();
        auto segment = [&](float end, float target) {
            if (end > x) {
                const float endY = hasPoint && linear ? target : y;
                if (hasPoint) {
                    g.setColour(colour.withAlpha(.13f));
                    if (endY == y) {
                        g.fillRect(x, jmin(y, base), end - x, std::abs(base - y));
                    } else {
                        Path shade;
                        shade.startNewSubPath(x, base);
                        shade.lineTo(x, y);
                        shade.lineTo(end, endY);
                        shade.lineTo(end, base);
                        shade.closeSubPath();
                        g.fillPath(shade);
                    }
                }
                g.setColour(hasPoint ? colour : keyWhite.withAlpha(.55f));
                g.drawLine(x, y, end, endY, 1.5f);
                if (endY != target) g.drawLine(end, endY, end, target, 1.5f);
            }
            x = end; y = target; hasPoint = true;
        };
        auto first = it;
        for (; it != data.end() && it->beat <= atRight; ++it)
            segment(xAt(it->beat), yAt(it->value));
        float lastY = y;
        if (linear && it != data.end() && hasPoint && xAt(it->beat) > x)
            lastY += (yAt(it->value) - y) * (right - x) / (xAt(it->beat) - x);
        segment(right, lastY);
        // Thin dense imported MIDI for display only. Every point stays editable.
        float previousX = -100;
        for (auto point = first; point != it; ++point) {
            const float cx = xAt(point->beat), cy = yAt(point->value);
            if (cx - previousX < 3.f) continue;
            previousX = cx;
            const bool selected=range.contains((int)(point-data.begin()));
            const float radius=selected?3.5f:2.5f;
            g.setColour(selected ? ink : colour);
            g.fillEllipse(cx-radius,cy-radius,radius*2,radius*2);
        }
        if (hovering) {
            const float cx = xAt(hover.beat), cy = yAt(hover.value);
            g.setColour(ink.withAlpha(.32f));
            g.drawVerticalLine(roundToInt(cx), roll.laneBottom() + 4, (float)floorY());
            g.setColour(ink);
            g.drawEllipse(cx - 4, cy - 4, 8, 8, 1.3f);
        }
    }
};

bool verifyPianoLanes() {
    if (graphValue(64, .24, false) != 0 || graphValue(64, .63, false) != 127 ||
        graphValue(64, .25, true) != 32 || graphValue(128, .5, false) != 8192 ||
        graphValue(128, 1, false) != 16383 || graphValue(10, .5, false) != 64 ||
        snapBeat(2, .25, 2) >= 2 || snapBeat(.41, .25, 2) != .5)
        return false;
    Clip part;
    part.controls = {{0,7,100},{0,1,67},{.25,64,127},{.25,128,8192},{.25,11,68},
                     {.25,64,0},{.5,1024,960},{1,64,35}};
    const auto original = part.controls;
    auto points = isolate(part, 64);
    if (mergeLane(part, 64, points) != original) return false;
    wipe(points, .25, .25);
    if (points.size() != 1 || points.front().value != 35) return false;
    putPoint(points, {.3125,64,127});
    auto changed = mergeLane(part, 64, points);
    if (changed != Points{{0,7,100},{0,1,67},{.25,128,8192},{.25,11,68},{.3125,64,127},
                          {.5,1024,960},{1,64,35}}) return false;
    Points bends{{2,128,8192}};
    stroke(bends, {1,128,16383}, {0,128,0}, 1./48., true);
    if (bends.size() != 50 || bends[24].beat != .5 || bends[24].value != 8192 ||
        bends.front().value != 0 || bends[48].value != 16383 || bends.back().beat != 2) return false;
    stroke(bends, {.5,128,8192}, {.5,128,0}, tick, true);
    if (bends.size() != 50 || bends[24].value != 0) return false;
    Points centre;
    stroke(centre, {0,128,8092}, {1,128,8292}, .25, false);
    if (centre.size() != 5 || centre[1].value != 8142 || centre[3].value != 8242) return false;
    Clip channel;
    channel.controls = {{0,pressureLane,57},{0,perKeyFirst+60,34},{0,perKeyLast,111},{0,130,20}};
    const auto independent = mergeLane(channel,perKeyFirst+60,{{0,perKeyFirst+60,83}});
    if (independent != Points{{0,pressureLane,57},{0,perKeyFirst+60,83},{0,perKeyLast,111},{0,130,20}})
        return false;
    const auto pressure = controlMessage(independent[1]);
    if (!pressure.isAftertouch() || pressure.getNoteNumber() != 60 || pressure.getAfterTouchValue() != 83)
        return false;
    Project p; p.tracks.emplace_back();
    part.patternId = "shared";
    auto& t = p.tracks.front();
    t.clips = {part, part};
    if (fitsBudget(p, &t, t.clips.front(), controlLimit/2+1) || !fitsBudget(p, &t, t.clips.front(), controlLimit/2)) return false;

    int number = 0;
    if (!readLaneNumber("-8192",-8192,8191,number) || number != -8192 ||
        !readLaneNumber("+3",-3,3,number) || number != 3 ||
        readLaneNumber("8192",-8192,8191,number) || readLaneNumber("2.5",0,127,number) ||
        readLaneNumber("-+",0,127,number) || readLaneNumber("99999999999",0,127,number)) return false;
    const Points lane{{0,11,0},{.1,11,20},{.35,11,70},{1.1,11,100},{1.2,11,127}};
    EventRange selection{1,4};
    auto edited = [&](const Points& source, LaneEdit op, int amount=0, bool linear=false) {
        Points output = source;
        editLane(source,output,selection,op,amount,linear);
        return output;
    };
    if (inputLimits(lane,selection,true) != std::pair{-20,27} ||
        edited(lane,LaneEdit::offset,27) != Points{{0,11,0},{.1,11,47},{.35,11,97},{1.1,11,127},{1.2,11,127}} ||
        edited(lane,LaneEdit::reverse) != Points{{0,11,0},{.1,11,100},{.35,11,70},{1.1,11,20},{1.2,11,127}} ||
        edited(lane,LaneEdit::straight)[2].value != 40 || edited(lane,LaneEdit::slow)[2].value != 25 ||
        edited(lane,LaneEdit::fast)[2].value != 55 || edited(lane,LaneEdit::smooth)[2].value != 55 ||
        edited(lane,LaneEdit::reset)[2].value != 127 || edited(lane,LaneEdit::invert)[2].value != 57)
        return false;
    selection = {0,3};
    if (inputLimits(centre,selection,false) != std::pair{-8192,8191} ||
        edited(centre,LaneEdit::set,-8192)[0].value != 0 ||
        edited(centre,LaneEdit::set,8191)[1].value != 16383 ||
        edited(centre,LaneEdit::invert)[2].value != 8192) return false;
    const Points pedal{{0,64,0},{.2,64,127},{1,64,0}};
    if (edited(pedal,LaneEdit::smooth) != pedal || edited(pedal,LaneEdit::sCurve) != pedal) return false;
    const Points increment{{0,96,0},{.2,96,0},{1,96,0}};
    if (edited(increment,LaneEdit::thin) != increment ||
        edited(pedal,LaneEdit::invert) != Points{{0,64,127},{.2,64,0},{1,64,127}}) return false;
    const Points extremes{{0,128,0},{.2,128,8192},{1,128,16383}};
    if (edited(extremes,LaneEdit::invert) != Points{{0,128,16383},{.2,128,8192},{1,128,0}} ||
        inputLimits(extremes,selection,true) != std::pair{0,0}) return false;
    const Points plateau{{0,7,17},{.2,7,17},{.3,7,17},{.4,7,80},{.4,7,80},{.6,7,12},{1,7,65}};
    selection = {0,6};
    if (edited(plateau,LaneEdit::thin,0,true) != Points{{0,7,17},{.3,7,17},{.4,7,80},{.4,7,80},{.6,7,12},{1,7,65}} ||
        selection.end != 5) return false;
    selection = {0,6};
    if (edited(plateau,LaneEdit::thin) != Points{{0,7,17},{.4,7,80},{.4,7,80},{.6,7,12},{1,7,65}} ||
        selection.end != 4) return false;
    return true;
}

bool verifyPiano09() {
    using edit::Inclusion;
    using edit::Marquee;
    using edit::Selection;
    if (crossedClickRadius({60,75},{63,79}) || !crossedClickRadius({60,75},{56,71}) ||
        !crossedClickRadius({60,75},{60,81}) ||
        marqueeMode(ModifierKeys(ModifierKeys::shiftModifier)) != Marquee::add ||
        marqueeMode(ModifierKeys(ModifierKeys::shiftModifier | ModifierKeys::altModifier)) != Marquee::subtract)
        return false;
    const std::vector<Note> notes{{0,1,60},{.5,1,60},{1,.5,61},{1.5,1,61},{1.5,.5,62}};
    const Selection base{0,2,4};
    auto box=[&](Marquee op, Inclusion mode=Inclusion::touch) {
        return edit::selectBox(notes,base,op,mode,2.,1.,61,60);
    };
    if (box(Marquee::replace)!=Selection{1,2,3} || box(Marquee::add)!=Selection{0,1,2,3,4} ||
        box(Marquee::subtract)!=Selection{0,4} || box(Marquee::toggle)!=Selection{0,1,3,4} ||
        box(Marquee::replace,Inclusion::start)!=Selection{2,3} ||
        box(Marquee::replace,Inclusion::enclosed)!=Selection{2}) return false;
    if (edit::selectBox(notes,{},Marquee::replace,Inclusion::touch,0,3,61,61)!=Selection{2,3}) return false;
    Points data{{0,1,0},{.5,1,10},{.75,1,20},{.75,1,30},{1,1,40}};
    const auto span=rangeAt(data,.75,.5);
    if (span.size()!=3 || span.first!=1 || !span.contains(3) || span.contains(4)) return false;
    slideRange(data,span,2.,1.,110);
    if (std::abs(data[3].beat-1.+tick)>epsilon || data[1].value!=107 || data[3].value!=127 ||
        data[2].beat!=data[3].beat || data[4].value!=40 || data[4].beat!=1.) return false;
    slideRange(data,span,2.,-2.,-119);
    if (std::abs(data[1].beat-tick)>epsilon || data[1].value!=0 || data[3].value!=20) return false;
    Points bends{{0,bendLane,0},{1,bendLane,16383}};
    slideRange(bends,rangeAt(bends,0.,1.),2.,3.,5);
    if (bends.back().beat>=2. || bends.back().value!=16383 || bends.front().value!=0) return false;
    Points curve;
    for (auto shape:{Curve::slow,Curve::fast,Curve::smooth}) {
        stroke(curve,{1,1,120},{0,1,0},.25,false,shape);
        if (curve.size()!=5 || curve.front().value!=0 || curve.back().value!=120 ||
            curve[2].value!=(shape==Curve::slow?30:shape==Curve::fast?90:60)) return false;
    }
    return curve[1].value<30 && curve[3].value>90;
}

void PianoRoll::setControllerLane(int id) { lane->select(id); }
String PianoRoll::laneReadout() const {
    if (mode==none && (ghosts || multi) && isPositiveAndBelow(ghostHover.track,(int)studio.project.tracks.size()))
        return "Ghost   "+String(ghostHover.track+1).paddedLeft('0',2)+"  "+
               displayText(studio.project.tracks[(size_t)ghostHover.track].name);
    if (mode==pitchRange || mode==lasso) return String((int)selection.size())+String::fromUTF8("개 선택");
    if (mode==move && lockedAxis!=0)
        return String::fromUTF8(lockedAxis==1 ? "가로 이동" : "세로 이동");
    return lane->readout();
}

PianoRoll::PianoRoll(Studio& owner) : studio(owner), lane(std::make_unique<ControllerEditor>(*this)) {
    mouseSettings.load(studio.studioData("piano-mouse-v1.json"));
    setWantsKeyboardFocus(true);
    setOpaque(true);
    timeline.setAutoHide(false);
    timeline.setSingleStepSize(1);
    timeline.addListener(this);
    addAndMakeVisible(timeline);
}

PianoRoll::~PianoRoll() {
    timeline.removeListener(this);
}

double PianoRoll::beatAt(float x) const {
    return (x - keyWidth) / beatWidth + offset;
}
double PianoRoll::visibleBeats() const {
    return jmax(1, getWidth() - keyWidth) / beatWidth;
}
int PianoRoll::pitchRows() const {
    return jlimit(1, 128, (laneBottom() - rulerHeight) / rowHeight);
}
int PianoRoll::pitchAt(float y) const {
    return jlimit(0, 127, topPitch - (int)std::floor((y - rulerHeight) / rowHeight));
}

int PianoRoll::scaleInput(int pitch)const{
    if(!scaleSnap||!scaleType||isKit(studio.track()))return pitch;
    return edit::snapPitch(pitch,scaleRoot,scaleType,switchKeys);
}
int PianoRoll::scaleDrag(int delta)const{
    const auto& source=originals.empty()?layers.flat.notes:originals;
    if(!scaleSnap||!scaleType||!delta||!isPositiveAndBelow(anchorNote,(int)source.size()))return delta;
    const auto& t=studio.project.tracks[noteTrack(anchorNote)];
    if(isKit(&t))return delta;
    const int key=source[anchorNote].pitch;
    auto keys=switchKeys;
    if(noteTrack(anchorNote)!=studio.selectedTrack){
        keys.reset();
        if(isSampleLibrary(t.instrument))for(const auto& [k,n]:sampleSwitchMap(t.instrument,t.samplePatch))
            if(isPositiveAndBelow(k,128))keys.set(k);
    }
    if(keys[key])return delta;
    // Keep the intervals between selected notes. The grabbed note is the anchor.
    int low=0,high=127;
    for(auto i:selection)if(isPositiveAndBelow(i,(int)source.size())){
        low=jmax(low,key-source[i].pitch);
        high=jmin(high,key+127-source[i].pitch);
    }
    const int requested=jlimit(low,high,key+delta);
    const int direction=delta>0?1:-1;
    for(int d=0;d<12;++d)for(int candidate:{requested+d*direction,requested-d*direction}){
        if(candidate>=low&&candidate<=high&&!keys[candidate]&&edit::inScale(candidate,scaleRoot,scaleType))
            return candidate-key;
    }
    return 0;
}
double PianoRoll::unit(const ModifierKeys& modifiers) const {
    return snapEnabled && !modifiers.isAltDown() ? studio.snap : 1. / 960;
}

Rectangle<float> PianoRoll::noteRect(const Note& n) const {
    return {(float)(keyWidth + (n.start - offset) * beatWidth),
            (float)(rulerHeight + (topPitch - n.pitch) * rowHeight + 1),
            (float)jmax(3., n.length * beatWidth - 1), (float)rowHeight - 2};
}

void PianoRoll::resized() {
    timeline.setBounds(keyWidth, getHeight() - barHeight, jmax(0, getWidth() - keyWidth), barHeight);
    lane->layout();
    clampView();
}

void PianoRoll::clampView() {
    topPitch = jlimit(pitchRows() - 1, 127, topPitch);
    const double width = visibleBeats();
    const double limit = jmax(width, studio.clip() ? studio.clip()->length : 0.);
    offset = jlimit(0., limit - width, offset);
    timeline.setRangeLimits(0., limit, dontSendNotification);
    timeline.setCurrentRange(offset, width, dontSendNotification);
    repaint();
}

void PianoRoll::scrollBarMoved(ScrollBar*, double start) {
    if(offset!=start && studio.audio.isPlaying() && !studio.exporting)follow=false;
    offset = start;
    repaint();
}

void PianoRoll::syncRange() {
    syncLayers();
    const auto* clip = studio.clip();
    lane->chooser.setVisible(clip != nullptr);
    const double limit = jmax(visibleBeats(), clip ? clip->length : 0.);
    if (std::abs(timeline.getMaximumRangeLimit() - limit) > 1.e-8) clampView();
}

const std::vector<Note>& PianoRoll::displayedNotes() const {
    static const std::vector<Note> empty;
    const auto* clip = studio.clip();
    return !clip ? empty : editing ? draft.notes : layers.flat.notes;
}

void PianoRoll::syncLayers() {
    const auto* focus = studio.clip();
    const bool same = focus && !layers.rows.empty() && layers.rows[0].track == studio.selectedTrack &&
                      layers.rows[0].part == studio.selectedClip && layers.rows[0].id == studio.track()->id;
    if (layerRevision == studio.revision() && (same || (!focus && layers.rows.empty()))) return;
    if (mode != none) abortGesture();
    if (activeView && focus && layerRevision!=~uint64_t(0)) {
        const auto key=partKey();
        if (viewKey!=key) {
            if (same && layers.flat.start!=focus->start && layers.flat.notes==focus->notes) {
                // Playlist can move the active part in place without
                // changing the selected index or calling resetView.
                partViews.erase(viewKey);
                viewKey=key;
            } else {
                resetView();
                return;
            }
        }
    }
    ghostHover={};
    noteFilterPreview.clear();
    timingNotes.clear();
    switchKeys.reset();
    if(const auto* t=studio.track();t&&isSampleLibrary(t->instrument)){
        for(const auto& [k,name]:sampleSwitchMap(t->instrument,t->samplePatch))
            if(isPositiveAndBelow(k,128))switchKeys.set(k);
    }
    auto oldRows = std::move(layers.rows);
    auto oldOwners = std::move(layers.owners);
    layers.load(studio.project, studio.selectedTrack, studio.selectedClip, multi);
    noteIndex27.build(layers.flat.notes);
    layerRevision = studio.revision();
    if (!oldRows.empty() && (!same || layers.rows != oldRows || layers.owners != oldOwners)) selection.clear();
    if (lane->key == notePanLane && !supportsPan()) lane->select(velocityLane);
}

int PianoRoll::noteRow(int index) const {
    const auto& owner = editing ? draftOwners : layers.owners;
    return isPositiveAndBelow(index, (int)owner.size()) ? owner[(size_t)index] : -1;
}
int PianoRoll::noteTrack(int index) const {
    const int row = noteRow(index);
    return isPositiveAndBelow(row,(int)layers.rows.size()) ? layers.rows[(size_t)row].track : studio.selectedTrack;
}
bool PianoRoll::supportsPan(int index) const {
    if (index >= 0) return layers.panAt(noteRow(index));
    return std::any_of(layers.rows.begin(), layers.rows.end(), [](const auto& row) { return row.pan; });
}
void PianoRoll::setMulti(bool enabled) {
    if (mode != none || enabled == multi) return;
    multi = enabled;
    selection.clear();
    layerRevision = ~uint64_t(0);
    syncLayers();
    repaint();
}
void PianoRoll::switchPart(int track, int part) {
    if (!patterns::valid(studio.project,{track,part}) || part < 0 || studio.busy() || studio.audio.midiRecording()) return;
    const auto oldStart = studio.clip() ? studio.clip()->start : 0.;
    const double oldOffset=offset;
    const int lastPitch=topPitch;
    studio.arrangement.clearSelection();
    studio.select(track,part);
    if (studio.clip() && !restoredView) {
        offset=oldOffset+oldStart-studio.clip()->start;
        topPitch=lastPitch;
        clampView();
    }
    grabKeyboardFocus();
}

void PianoRoll::cyclePart(int direction) {
    const auto* focus=studio.clip();
    if (!focus) return;
    std::vector<patterns::Part> choices;
    int active=-1;
    for (int ti=0;ti<(int)studio.project.tracks.size();++ti) {
        const auto& track=studio.project.tracks[(size_t)ti];
        if (track.reference || track.instrument=="audio") continue;
        for (int ci=0;ci<(int)track.clips.size();++ci) {
            const auto& part=track.clips[(size_t)ci];
            if (&part==focus) active=(int)choices.size();
            else if (part.start>=focus->start+focus->length || part.start+part.length<=focus->start ||
                     track.frozenFile.isNotEmpty()) continue;
            choices.emplace_back(ti,ci);
        }
    }
    const int n=(int)choices.size();
    if (active<0 || n<2) return;
    const auto [track,part]=choices[(size_t)((active+direction+n)%n)];
    switchPart(track,part);
}

PianoRoll::GhostHit PianoRoll::ghostAt(Point<float> p) const {
    if (!(ghosts || multi) || p.x<keyWidth || p.y<rulerHeight || p.y>=laneBottom()) return {};
    const auto* focus=studio.clip();
    if (!focus || beatAt(p.x)>=focus->length) return {};
    const int pitch=pitchAt(p.y);
    const double now=focus->start+beatAt(p.x);
    for (int ti=(int)studio.project.tracks.size()-1;ti>=0;--ti) {
        const auto& t=studio.project.tracks[(size_t)ti];
        if (ti==studio.selectedTrack || t.reference || t.instrument=="audio" || t.frozenFile.isNotEmpty()) continue;
        for (int ci=(int)t.clips.size()-1;ci>=0;--ci) {
            const auto& part=t.clips[(size_t)ci];
            if (part.start>now || part.start+part.length<=now) continue;
            if (!ghosts && std::none_of(layers.rows.begin(),layers.rows.end(),[&](const auto& row){
                return row.track==ti && row.part==ci;
            })) continue;
            for (int i=(int)part.notes.size()-1;i>=0;--i) {
                const auto& n=part.notes[(size_t)i];
                if (n.pitch==pitch && n.start+part.start<=now && n.start+part.start+n.length>now)
                    return {ti,ci,i};
            }
        }
    }
    return {};
}

bool PianoRoll::canStep(bool redo) const {
    return !studio.busy() && !studio.audio.isRecording() && !studio.audio.midiRecording() &&
           !(redo ? studio.future : studio.history).empty();
}
void PianoRoll::historyStep(bool redo) {
    if (mode!=none) { abortGesture(); return; }
    if (!canStep(redo)) return;
    // Undo can close this editor when it removes the part.
    // Dispatch outside the key/button callback and keep the visible range.
    MessageManager::callAsync([safe=Component::SafePointer<PianoRoll>(this),redo] {
        if (!safe || !safe->canStep(redo) || safe->mode!=none || !safe->isShowing()) return;
        auto& host=safe->studio;
        const auto id=host.track()?host.track()->id:String();
        const auto at=safe->offset;
        const int pitch=safe->topPitch, part=host.selectedClip;
        if (redo) host.redo(); else host.undo();
        if (!safe || !safe->isShowing() || !host.clip() || id!=host.track()->id || part!=host.selectedClip) return;
        safe->offset=at;
        safe->topPitch=pitch;
        safe->clampView();
        safe->grabKeyboardFocus();
    });
}
void PianoRoll::pickTrack(Component& anchor) {
    if (studio.busy() || mode != none || !studio.clip()) return;
    PopupMenu menu;
    std::vector<patterns::Part> candidates;
    const auto rev=studio.revision();
    const auto* primary=studio.clip();
    for (int ti=0; ti<(int)studio.project.tracks.size(); ++ti) {
        const auto& other=studio.project.tracks[ti];
        if (other.instrument=="audio" || other.reference) continue;
        PopupMenu sub;
        std::vector<std::pair<int,String>> options;
        const auto title=String(ti+1).paddedLeft('0',2)+"  "+displayText(other.name);
        bool current=false;
        for(int ci=0;ci<(int)other.clips.size();++ci){
            const auto& c=other.clips[ci];
            if(c.start>=primary->start+primary->length || c.start+c.length<=primary->start)continue;
            const bool aligned=std::abs(c.start-primary->start)<epsilon && std::abs(c.length-primary->length)<epsilon;
            candidates.emplace_back(ti,ci);
            current |= &c==primary;
            auto label=displayText(c.name)+"  ·  "+String(studio.project.barNumber(c.start))+String::fromUTF8("마디");
            if(aligned && other.frozenFile.isEmpty())label+="   [Multi]";
            options.emplace_back((int)candidates.size(),label);
            sub.addItem((int)candidates.size(),label,true,&c==primary);
        }
        if(options.size()==1)menu.addItem(options.front().first,title+"    "+options.front().second,true,current);
        else if(!options.empty())menu.addSubMenu(title,sub,true,nullptr,current);
    }
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),
        [safe=Component::SafePointer<PianoRoll>(this),rev,options=std::move(candidates)](int choice){
            if (!safe || safe->studio.revision()!=rev || !isPositiveAndBelow(choice-1,(int)options.size())) return;
            const auto [track,part]=options[(size_t)choice-1];
            safe->switchPart(track,part);
        });
}

void PianoRoll::zoomAt(double factor, float x) {
    const auto anchor = beatAt(x);
    const auto* part = studio.clip();
    const double minimum =
        part ? jmin(8., jmax(1., getWidth() - keyWidth - 1.) / jmax(part->length, .01)) : 8.;
    beatWidth = jlimit(minimum, 480., beatWidth * factor);
    offset = anchor - (x - keyWidth) / beatWidth;
    clampView();
}

void PianoRoll::zoom(double factor) {
    zoomAt(factor, (getWidth() + keyWidth) * .5f);
}

void PianoRoll::fitPart() {
    if (auto* c = studio.clip()) {
        offset = 0;
        beatWidth = jmin(480., jmax(1., getWidth() - keyWidth - 1.) / jmax(c->length, .01));
        clampView();
    }
}

void PianoRoll::setGrid(double grid) {
    studio.snap = grid;
    drawLength = 0;
    repaint();
}

int PianoRoll::hitNote(Point<float> p) const {
    if (p.x < keyWidth || p.y < rulerHeight || p.y >= laneBottom()) return -1;
    const auto& notes = layers.flat.notes;
    // Draw the focused track last, and give it priority when pitches overlap.
    int fallback=-1;
    // A very short note still occupies three pixels in the grid.
    const auto pitch=pitchAt(p.y);
    const auto query=noteIndex27.query((int)notes.size(),beatAt(p.x-4),beatAt(p.x+1),pitch,pitch);
    for(int i=query.last-1;i>=query.first;--i) {
        if((i==query.last-1||(i+1)%edit::PianoIndex27::width==0)&&!query.possible(i)){
            i-=i%edit::PianoIndex27::width;
            continue;
        }
        if (!noteRect(notes[(size_t)i]).contains(p)) continue;
        if (layers.owners[(size_t)i]==0) return i;
        if (fallback<0) fallback=i;
    }
    return fallback;
}

PianoRoll::Mode PianoRoll::edgeAt(const Note& note, float x) const {
    const auto bounds = noteRect(note);
    const auto edge = jmin(5.f, bounds.getWidth() * .23f);
    if (bounds.getRight() - x <= edge) return resize;
    if (x - bounds.getX() <= edge) return resizeLeft;
    return move;
}

PianoRoll::PartKey PianoRoll::partKey() const {
    const auto* part=studio.clip();
    if (!part) return {};
    int occurrence=0;
    for (const auto& c:studio.track()->clips) {
        if (&c==part) break;
        if (c.start==part->start) ++occurrence;
    }
    return {studio.track()->id,part->start,occurrence};
}
void PianoRoll::rememberPartView() {
    // The host changes the active index before calling resetView. Always
    // write through the previous key, never the newly selected index.
    if (!activeView) return;
    if (mode!=none) abortGesture();
    partViews[viewKey]={offset,beatWidth,topPitch,lastEdit};
    activeView=false;
}
void PianoRoll::forgetPartViews() {
    partViews.clear();
    activeView=restoredView=false;
    lastEdit={};
}
void PianoRoll::jumpToEdit() {
    if (mode!=none || !studio.clip()) return;
    if (lastEdit.beat<0) {
        studio.showStatus(String::fromUTF8("이 파트에 아직 편집한 음표가 없습니다."));
        return;
    }
    offset=lastEdit.beat-visibleBeats()*.33;
    topPitch=lastEdit.pitch+pitchRows()/2;
    clampView();
}
void PianoRoll::resetView() {
    rememberPartView();
    restoredView=false;
    activeView=studio.clip() && getParentComponent()!=nullptr && getWidth()>keyWidth;
    viewKey=partKey();
    lastEdit={};
    clearSelection();
    layerRevision=~uint64_t(0);
    syncLayers();
    lane->hovering = false;
    lane->range = {};
    lane->layout();
    noteScroll.reset();horizontalSign27=0;
    previewPitch = hoverPitch = -1;
    offset = 0;
    topPitch = (isKit(studio.track()) ? 44 : 64) + pitchRows() / 2;
    if (const auto* c = studio.clip()) {
        if (const auto it=partViews.find(viewKey); it!=partViews.end()) {
            const auto& view=it->second;
            offset=view.offset;
            topPitch=view.top;
            beatWidth=view.zoom;
            lastEdit=view.mark;
            lastEdit.beat=jmin(lastEdit.beat,c->length);
            restoredView=true;
            clampView();
            return;
        }
        if (!c->notes.empty()) {
            double sum = 0;
            for (const auto& note : c->notes)
                sum += note.pitch;
            topPitch = roundToInt(sum / c->notes.size()) + pitchRows() / 2;
        } else if (auto* t = studio.track(); t && isSampleLibrary(t->instrument) && !isKit(t)) {
            topPitch = samplePreviewNote(t->instrument, t->samplePatch, t->sampleSwitch) + pitchRows() / 2;
        }
        const double local = studio.audio.position() - c->start;
        if (local >= visibleBeats() && local < c->length) offset = local - visibleBeats() * .25;
    }
    clampView();
}

PianoRoll::Mode PianoRoll::GroupHandles::at(Point<float> p) const {
    if (left.contains(p)) return stretchLeft;
    if (right.contains(p)) return stretchRight;
    if (centre.contains(p)) return move;
    return none;
}
PianoRoll::GroupHandles PianoRoll::groupHandles(const edit::NoteExtent& span) const {
    GroupHandles result;
    if (!span.valid() || laneBottom()<=rulerHeight+30 || getWidth()<=keyWidth+50) return result;
    const float x=(float)(keyWidth+(span.start-offset)*beatWidth);
    const float w=(float)((span.end-span.start)*beatWidth);
    const float top=(float)(rulerHeight+(topPitch-span.high)*rowHeight);
    const float bottom=(float)(rulerHeight+(topPitch-span.low+1)*rowHeight);
    result.bounds={x,top,w,bottom-top};
    if (x>getWidth() || x+w<keyWidth || top>=laneBottom() || bottom<=rulerHeight) return result;
    // Keep the three controls outside the note bodies and their trim zones,
    // even for one-row selections or a highly zoomed-out part.
    const float y=top>=rulerHeight+14 ? top-8 :
                   bottom<=laneBottom()-17 ? bottom+8 : rulerHeight+7.f;
    const float endX=(float)jmin((double)getWidth(),keyWidth+(layers.flat.length-offset)*beatWidth);
    if (endX-keyWidth<54) return result;
    float l=x,r=x+w;
    if (w<40) {
        const float middle=jlimit(keyWidth+27.f,endX-27.f,x+w*.5f);
        l=middle-20.f; r=middle+20.f;
    }
    if (l>=keyWidth) result.left={jmax(l-6,keyWidth+1.f),y-6,12,12};
    if (r<=getWidth()) result.right={jmin(r-6,endX-13.f),y-6,12,12};
    const float a=jmax(l,(float)keyWidth),b=jmin(r,(float)getWidth());
    if (b-a>=40) result.centre={(a+b)*.5f-10,y-6,20,12};
    return result;
}
PianoRoll::Mode PianoRoll::handleAt(Point<float> p,ModifierKeys modifiers) const {
    if (!mouseSettings.handles || selection.size()<2 || !noteFilterPreview.empty() ||
        modifiers.isShiftDown() || gridAction(modifiers)!=MouseAction::tool ||
        (tool!=Smart && tool!=Select && tool!=Draw) ||
        p.x<keyWidth || p.y<rulerHeight || p.y>=laneBottom()-3) return none;
    return groupHandles(edit::noteExtent(layers.flat.notes,selection)).at(p);
}
void PianoRoll::paintSelectionTools(Graphics& g) const {
    using namespace studio_ui;
    const auto& notes=displayedNotes();
    const bool scaling=mode==stretchLeft || mode==stretchRight;
    const bool group=mouseSettings.handles && selection.size()>1 &&
        (tool==Smart || tool==Select || tool==Draw) &&
        (mode==none || mode==move || scaling || mode==resize || mode==resizeLeft);
    const bool dragging=editing && (mode==move || mode==draw || mode==resize || mode==resizeLeft || scaling);
    if (!group && !(mouseSettings.guides && dragging)) return;
    const auto span=edit::noteExtent(notes,selection);
    if (!span.valid()) return;
    const auto handles=groupHandles(span);
    const auto bounds=handles.bounds;
    Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(keyWidth,rulerHeight,getWidth()-keyWidth,laneBottom()-rulerHeight);
    if (dragging && mouseSettings.guides) {
        const bool singleAnchor=!scaling && !movingHandle && isPositiveAndBelow(anchorNote,(int)notes.size());
        const auto& anchor=notes[(size_t)(singleAnchor ? anchorNote : span.first)];
        const double left=singleAnchor ? anchor.start : span.start;
        const double right=singleAnchor ? anchor.start+anchor.length : span.end;
        const auto firstTick=std::llround(left/tick),lastTick=std::llround(right/tick);
        const auto hit=[&](double t) {
            const auto units=std::llround(t/tick);
            return units==firstTick || units==lastTick;
        };
        for (auto t:{left,right}) {
            const float x=(float)(keyWidth+(t-offset)*beatWidth);
            g.setColour(accent.withAlpha(.9f));
            g.drawLine(x,rulerHeight,x,(float)laneBottom(),1.3f);
        }
        const auto anchorBox=noteRect(anchor);
        g.setColour(accent.withAlpha(.16f));
        g.fillRect((float)keyWidth,anchorBox.getY(),(float)getWidth(),anchorBox.getHeight());
        g.setColour(ink);
        const auto lo=beatAt(keyWidth-4),hi=beatAt(getWidth()+4);
        for (int i=0;i<(int)notes.size();++i) {
            const auto& n=notes[(size_t)i];
            const auto end=n.start+n.length;
            if (n.start>hi || end<lo || (!hit(n.start) && !hit(end)) || selection.contains(i)) continue;
            const auto rect=noteRect(n);
            if (rect.getBottom()<rulerHeight || rect.getY()>laneBottom()) continue;
            for (auto t:{n.start,end}) if (hit(t)) {
                const auto x=(float)(keyWidth+(t-offset)*beatWidth);
                g.fillRect(x-1.5f,rect.getY(),3.f,rect.getHeight());
            }
        }
    }
    if (!group) return;
    g.setColour(accent.withAlpha(.06f)); g.fillRect(bounds);
    g.setColour(accent.withAlpha(.84f)); g.drawRect(bounds,1.f);
    for (auto rect:{handles.left,handles.right,handles.centre}) {
        if (rect.isEmpty()) continue;
        g.setColour(keyBlack);
        g.fillRoundedRectangle(rect,3.f);
        g.setColour(accent);
        g.drawRoundedRectangle(rect.reduced(.6f),2.f,1.2f);
        const auto p=rect.getCentre();
        if (rect==handles.centre) {
            for (int dx:{-4,0,4}) g.fillRect(p.x+dx-1,p.y-2,2.f,4.f);
        } else {
            g.fillRect(p.x-1,p.y-3,2.f,6.f);
        }
    }
}

void PianoRoll::paint(Graphics& g) {
    using namespace studio_ui;
    g.fillAll(bg);
    syncLayers();
    auto* clip = studio.clip();
    auto* track = studio.track();
    if (!clip || !track) {
        caption(g, String::fromUTF8("편집할 MIDI 파트를 선택하세요"), getLocalBounds(), muted,
                Justification::centred);
        return;
    }
    const auto colour = displayTrackColour(track->colour);
    const auto& notes = displayedNotes();
    const int bottom = laneBottom(), floor = getHeight() - barHeight - 7;
    const auto dirty = g.getClipBounds();
    const bool kit = isKit(track);

    auto xAt = [&](double beat) { return keyWidth + roundToInt((beat - offset) * beatWidth); };
    const int endX = xAt(clip->length);
    const int lastX = jmin(endX, getWidth());
    std::bitset<128> selectedKeys;
    const bool filtering=!noteFilterPreview.empty()&&noteFilterPreview.size()==notes.size();
    if (dirty.getX()<keyWidth && filtering) {
        for(size_t i=0;i<notes.size();++i)
            if(noteFilterPreview[i]&&isPositiveAndBelow(notes[i].pitch,128))selectedKeys.set((size_t)notes[i].pitch);
    } else if (dirty.getX()<keyWidth) {
        for (auto i : selection)
            if (isPositiveAndBelow(i,(int)notes.size()) && isPositiveAndBelow(notes[(size_t)i].pitch,128))
                selectedKeys.set((size_t)notes[(size_t)i].pitch);
    }
    for (int y = rulerHeight, pitch = topPitch; y < bottom && pitch >= 0; y += rowHeight, --pitch) {
        const bool black = MidiMessage::isMidiNoteBlack(pitch);
        const bool inScale = !kit && scaleType && edit::inScale(pitch, scaleRoot, scaleType);
        const bool root = !kit && scaleType && pitch % 12 == scaleRoot;
        const bool special = switchKeys.test((size_t)pitch);
        const auto row = Rectangle<int>(0, y, getWidth(), jmin(rowHeight, bottom - y));
        if(!dirty.intersects(row))continue;
        auto bgColour = black ? bg.interpolatedWith(keyBlack,.23f) : panel.interpolatedWith(bg,.32f);
        if (inScale&&!special) bgColour = bgColour.interpolatedWith(accent, root ? .21f : .088f);
        if (special) bgColour = bgColour.interpolatedWith(studio_ui::selection, .42f);
        if (pitch == hoverPitch) bgColour = bgColour.interpolatedWith(ink, .07f);
        g.setColour(bgColour);
        g.fillRect(row.withTrimmedLeft(keyWidth));
        auto key = row.withWidth(keyWidth - 1).withTrimmedBottom(1);
        auto keyColour = black ? keyBlack : keyWhite;
        if (pitch == hoverPitch) keyColour = keyColour.interpolatedWith(accent, .38f);
        g.setColour(keyColour);
        g.fillRect(key);
        if (inScale&&!special&&!root){
            g.setColour(accent.withAlpha(.8f));g.fillRect(key.withWidth(2));
        }
        if (special || root) {
            g.setColour(accent);
            g.fillRect(key.withWidth(4));
        }
        if (selectedKeys.test((size_t)pitch)) {
            g.setColour(keyBlack);
            g.fillEllipse(7.f,y+4.f,8.f,8.f);
            g.setColour(accent);
            g.fillEllipse(8.f,y+5.f,6.f,6.f);
        }
        if (dirty.getX()<keyWidth && row.getHeight()>=14 && (kit || special || pitch % 12 == 0 || pitch == hoverPitch || root))
            caption(g, kit ? kitName(*track,pitch) : (special ? "KS " : String()) + pitchName(pitch),
                    key.reduced(5, 0), black ? ink : keyBlack, Justification::centredRight);
        if (pitch % 12 == 0) {
            g.setColour(line);
            g.drawHorizontalLine(y + rowHeight - 1, keyWidth, (float)getWidth());
        }
    }
    g.setColour(panel);
    g.fillRect(0, 0, getWidth(), rulerHeight);
    g.fillRect(0, bottom, getWidth(), getHeight() - bottom);
    const auto boxLabel = inclusion==edit::Inclusion::touch ? "닿기" :
                          inclusion==edit::Inclusion::start ? "시작점" : "포함";
    g.setColour(control);
    g.fillRoundedRectangle(3,3,keyWidth-7,rulerHeight-6,3);
    caption(g, String::fromUTF8(boxLabel), {5,0,keyWidth-20,rulerHeight},ink,Justification::centred);
    g.setColour(accent);
    pixel::centred(g,pixel::down,64.f,14.f);
    lane->paintHeader(g);
    for (int value : {127, 64, 1}) {
        const int y = floor - roundToInt((laneHeight - 16) * value / 127.);
        g.setColour(line.withAlpha(.45f));
        g.drawHorizontalLine(y, keyWidth, (float)lastX);
    }
    g.setColour(line);
    g.drawVerticalLine(keyWidth - 1, 0, (float)getHeight());
    g.drawHorizontalLine(bottom, 0, (float)getWidth());
    if (endX < getWidth()) {
        g.setColour(keyBlack.withAlpha(.50f));
        g.fillRect(jmax(keyWidth, endX), 0, jmax(0, getWidth() - jmax(keyWidth, endX)),
                   getHeight() - barHeight);
        g.setColour(line);
        g.drawVerticalLine(endX, 0, (float)floor);
    }
    const double localBeat = studio.displayedBeat() - clip->start;
    const bool playheadShown = localBeat >= 0 && localBeat <= clip->length && xAt(localBeat) >= keyWidth;
    if (playheadShown) { // As in the Playlist, the marker may reach over the keyboard's edge.
        g.setColour(warning);
        pixel::marker(g,xAt(localBeat),0,4);
    }
    Graphics::ScopedSaveState gridClip(g);
    g.reduceClipRegion(keyWidth, 0, jmax(0, lastX - keyWidth), getHeight() - barHeight);
    if (g.isClipEmpty()) return;
    const double start = jmax(0., beatAt((float)dirty.getX() - 6));
    const double end = jmin(clip->length, beatAt((float)dirty.getRight() + 6));
    if (studio.snap * beatWidth >= 6) {
        g.setColour(line.withAlpha(.28f));
        for (int i = (int)std::floor(start / studio.snap); i * studio.snap <= end; ++i)
            g.drawVerticalLine(xAt(i * studio.snap), rulerHeight, (float)floor);
    }
    // Use the song's meter map even when this part starts between two measures.
    const int firstBar = studio.project.barNumber(clip->start + jmax(0., start - 56 / beatWidth)) - 1;
    const int lastBar = studio.project.barNumber(clip->start + end) - 1;
    const double widthOfBar = studio.project.barLength(clip->start + start) * beatWidth;
    const int interval = jmax(1, (int)std::ceil(45. / widthOfBar));
    for (int bar = firstBar - firstBar % interval; bar <= lastBar; bar += interval) {
        const auto absolute = studio.project.beatForBar(bar);
        const int x = xAt(absolute - clip->start);
        g.setColour(line);
        g.drawVerticalLine(x, 0, (float)floor);
        caption(g, String(bar + 1), {x + 5, 0, 46, rulerHeight}, muted);
        const auto meter = studio.project.meterAt(absolute);
        const double unitBeat = 4. / meter.denominator;
        if (beatWidth * unitBeat < 9 || interval != 1) continue;
        g.setColour(line.withAlpha(.55f));
        const auto barEnd = studio.project.beatForBar(bar + 1);
        for (int b = 1; b < meter.numerator && absolute + b * unitBeat < barEnd - 1.e-6; ++b)
            g.drawVerticalLine(xAt(absolute - clip->start + b * unitBeat), rulerHeight - 5, (float)floor);
    }
    if (ghosts) {
        Graphics::ScopedSaveState ghostClip(g);
        g.reduceClipRegion(keyWidth, rulerHeight, getWidth() - keyWidth, bottom - rulerHeight);
        for (const auto& other : studio.project.tracks) {
            if (&other == track || other.reference || other.clips.empty()) continue;
            const auto tint=displayTrackColour(other.colour);
            for (const auto& part : other.clips) {
                if (multi && std::any_of(layers.rows.begin(),layers.rows.end(),[&](const auto& row) {
                        return row.id == other.id && &other.clips[(size_t)row.part] == &part;
                    })) continue;
                const double delta = part.start - clip->start;
                if (delta >= end || delta + part.length <= start) continue;
                g.setColour(tint.withAlpha(.30f));
                for (const auto& n : part.notes) {
                    if (n.start+delta>=end || n.start+delta+n.length<start)continue;
                    auto rect=noteRect(n);
                    rect.setX((float)(keyWidth+(n.start+delta-offset)*beatWidth));
                    if(rect.intersects(dirty.toFloat()))g.fillRoundedRectangle(rect.reduced(0,2),2.f);
                }
            }
        }
    }
    if (lane->key == notePanLane) {
        g.setColour(ink.withAlpha(.4f));
        g.drawHorizontalLine(floor - (laneHeight-16)/2, keyWidth, (float)lastX);
    }
    std::array<Colour,limits21::tracks> rowColours;
    for (size_t i=0;i<jmin(layers.rows.size(),rowColours.size());++i)
        rowColours[i]=displayTrackColour(studio.project.tracks[layers.rows[i].track].colour);
    // Velocity and pan are drawn below the grid for every pitch. A live
    // draft can move a previously offscreen note into the dirty rectangle.
    const auto query=editing ? edit::PianoIndex27::Query{nullptr,start,end,0,(int)notes.size(),{}}
                             : noteIndex27.query((int)notes.size(),start,end);
    for (int pass = multi ? 1 : 0; pass >= 0; --pass)
    for (int i=query.first;i<query.last;++i) {
        if(i%edit::PianoIndex27::width==0&&!query.possible(i)){i+=edit::PianoIndex27::width-1;continue;}
        const int row = noteRow(i);
        if (row < 0 || ((row != 0) != (pass != 0))) continue;
        const auto& note = notes[(size_t)i];
        if (note.start > end || note.start + note.length < start) continue;
        const bool selected = filtering ? noteFilterPreview[(size_t)i] : selection.contains(i);
        const auto trackColour = (size_t)row<rowColours.size() ? rowColours[(size_t)row] : accent;
        auto colour=trackColour;
        if (lane->colours==ControllerEditor::byVelocity) {
            colour=note.velocity<.5f ? trackColours[2].interpolatedWith(accent,note.velocity*2.f) :
                                       accent.interpolatedWith(trackColours[5],note.velocity*2.f-1.f);
        } else if (lane->colours==ControllerEditor::byPitch) {
            const int chromatic=note.pitch%12;
            const auto first=trackColours[chromatic/2], second=trackColours[chromatic/2+1];
            colour=chromatic%2 ? first.interpolatedWith(second,.5f) : first;
        }
        const auto& source = studio.project.tracks[layers.rows[row].track];
        const auto rect = noteRect(note);
        if (rect.getBottom() > rulerHeight && rect.getY() < bottom) {
            Graphics::ScopedSaveState noteClip(g);
            g.reduceClipRegion(keyWidth, rulerHeight, getWidth() - keyWidth, bottom - rulerHeight);
            g.setColour(selected ? colour.interpolatedWith(ink, .44f)
                                 : bg.interpolatedWith(colour, .62f + note.velocity * .38f));
            if (row != 0 && !selected) g.setColour(bg.interpolatedWith(colour,.55f));
            if(note.muted)g.setColour(panel.interpolatedWith(colour,selected?.55f:.14f));
            g.fillRoundedRectangle(rect, 2.f);
            if(note.muted){
                g.setColour(keyWhite);
                g.drawRoundedRectangle(rect.reduced(.5f),1.6f,1);
                g.drawLine(rect.getX()+1,rect.getCentreY(),rect.getRight()-1,rect.getCentreY(),1);
            }
            if(note.repeat>1&&rect.getWidth()>=note.repeat*3){
                g.setColour(bg.withAlpha(.8f));
                for(int k=1;k<note.repeat;++k)g.fillRect(rect.getX()+rect.getWidth()*k/note.repeat-.5f,rect.getY()+1,1.5f,rect.getHeight()-2);
            }
            if(note.probability<100){
                g.setColour(warning);
                g.fillRect(rect.withWidth(rect.getWidth()*note.probability*.01f).withTop(rect.getBottom()-2));
            }
            if ((row != 0 || lane->colours!=ControllerEditor::byTrack) && rect.getWidth() >= 8) {
                g.setColour(trackColour);
                g.fillRect(rect.withWidth(3.f).reduced(0,.9f));
            }
            if (!selected && !selection.empty() && !filtering) {
                g.setColour(bg.withAlpha(.21f));
                g.fillRoundedRectangle(rect,2.f);
            }
            if (selected) {
                g.setColour(ink);
                g.drawRoundedRectangle(rect.reduced(.65f), 1.7f, 1.35f);
            }
            if (rect.getWidth() > 10) {
                g.setColour(keyBlack.withAlpha(selected ? .75f : .35f));
                const auto grip=selected?2.f:1.f;
                for (float left : {rect.getX()+2.f, rect.getRight()-2.f-grip})
                    g.fillRect(left,rect.getY()+3.f,grip,rect.getHeight()-6.f);
            }
            if (rect.getWidth() > 36) {
                const auto label=lane->colours==ControllerEditor::byVelocity ? String(roundToInt(note.velocity*127)) :
                                 isKit(&source) ? kitName(source,note.pitch) : pitchName(note.pitch);
                caption(g,(note.muted?String("M "):String())+label+(note.mpe&&rect.getWidth()>106?String("  MPE"):String())+(note.probability<100&&rect.getWidth()>78?String(" ")+String(note.probability)+"%":String()),
                        rect.toNearestInt().reduced(5, 0),note.muted||(!selected&&row!=0)?ink:keyBlack);
            }
        }
        if (lane->key >= 0) continue;
        const bool isPan = lane->key == notePanLane;
        if (isPan && !supportsPan(i)) continue;
        const float axis = isPan ? floor - (laneHeight - 16) * .5f : (float)floor;
        const float y = axis - (isPan ? note.pan * .5f : note.velocity) * (laneHeight - 16);
        g.setColour(selected ? ink : colour.withAlpha(.72f));
        g.fillRect(rect.getX(), jmin(y,axis), 3.f, std::abs(y-axis));
        g.fillEllipse(rect.getX() - 1.5f, y - 2.5f, 6, 5);
    }
    if(mode==none&&!timingNotes.empty()) {
        Graphics::ScopedSaveState preview(g);
        g.reduceClipRegion(keyWidth,rulerHeight,getWidth()-keyWidth,getHeight()-rulerHeight-barHeight);
        for(const auto& n:timingNotes){
            if(n.start>end||n.start+n.length<start)continue;
            const auto rect=noteRect(n);
            if(rect.getBottom()>rulerHeight&&rect.getY()<bottom){
                auto visible=rect.getIntersection(Rectangle<float>(keyWidth,rulerHeight,getWidth(),bottom-rulerHeight));
                g.setColour(warning.withAlpha(.38f));g.fillRoundedRectangle(visible,2);
                g.setColour(warning);g.drawRoundedRectangle(visible.reduced(.5f),2,1.2f);
            }
            if(lane->key==velocityLane){
                const float y=floor-n.velocity*(laneHeight-16);
                // Separate original and preview stems when they share an onset.
                const float x=rect.getX()+jmin(6.f,rect.getWidth()*.4f);
                g.setColour(warning);g.drawLine(x,y,x,(float)floor,1.5f);
                g.fillEllipse(x-2.5f,y-2.5f,5,5);
            }
        }
    }
    if (!filtering) paintSelectionTools(g);
    if (lastEdit.beat>=0 && lastEdit.beat<=clip->length) {
        g.setColour(accent);
        g.fillRect(xAt(lastEdit.beat)-3,rulerHeight-4,7,3);
    }
    lane->paintData(g, colour);
    if (mode==none && ghosts && isPositiveAndBelow(ghostHover.track,(int)studio.project.tracks.size())) {
        const auto& t=studio.project.tracks[(size_t)ghostHover.track];
        if (isPositiveAndBelow(ghostHover.part,(int)t.clips.size())) {
            const auto& part=t.clips[(size_t)ghostHover.part];
            if (isPositiveAndBelow(ghostHover.note,(int)part.notes.size())) {
                auto n=part.notes[(size_t)ghostHover.note];
                n.start+=part.start-clip->start;
                Graphics::ScopedSaveState state(g);
                g.reduceClipRegion(keyWidth,rulerHeight,getWidth()-keyWidth,bottom-rulerHeight);
                g.setColour(displayTrackColour(t.colour));
                g.drawRoundedRectangle(noteRect(n).reduced(0,1),2,1.25f);
            }
        }
    }
    if (playheadShown) {
        const int x = xAt(localBeat);
        g.setColour(warning);
        g.drawVerticalLine(x, 0, (float)(getHeight() - barHeight));
        pixel::marker(g,x,0,4);
    }
    if ((mode == lasso && boxDragged) || mode == pitchRange) {
        const auto highlight=marquee==edit::Marquee::subtract ? warning : accent;
        Graphics::ScopedSaveState state(g);
        g.reduceClipRegion(keyWidth,rulerHeight,getWidth()-keyWidth,laneBottom()-rulerHeight);
        g.setColour(highlight.withAlpha(.12f));
        g.fillRect(lassoRect);
        g.setColour(highlight);
        g.drawRect(lassoRect, 1);
        const auto action=marquee==edit::Marquee::subtract?"빼기":marquee==edit::Marquee::add?"추가":
                          marquee==edit::Marquee::toggle?"반전":"선택";
        const auto text=String::fromUTF8(action)+"  "+String((int)selection.size())+String::fromUTF8("개");
        const int labelX=jlimit(keyWidth+3,jmax(keyWidth+3,lastX-111),roundToInt(previous.x)+12);
        const int labelY=jlimit(rulerHeight+3,jmax(rulerHeight+3,bottom-27),roundToInt(previous.y)-30);
        const Rectangle<int> badge(labelX,labelY,108,23);
        g.setColour(keyBlack.withAlpha(.94f));
        g.fillRoundedRectangle(badge.toFloat(),4);
        caption(g,text,badge,highlight,Justification::centred);
    }
    if(editing&&(mode==move||mode==resize||mode==resizeLeft||mode==stretchLeft||mode==stretchRight)&&
       isPositiveAndBelow(anchorNote,(int)draft.notes.size())&&lastX-keyWidth>=202&&bottom-rulerHeight>=64){
        const auto& n=draft.notes[(size_t)anchorNote];
        String label=pitchName(n.pitch)+"   "+String(std::llround(n.start*960.))+
             String::fromUTF8("  ·  길이 ")+String(std::llround(n.length*960.))+" tick";
        if (mode==stretchLeft || mode==stretchRight)
            label=String((int)selection.size())+String::fromUTF8("개  ·  시간 배율  ")+String(100.*stretchFactor,1)+"%";
        const int width=jmin(lastX-keyWidth-7,jmax(194,
            14+roundToInt(GlyphArrangement::getStringWidth(Font(FontOptions(14.f)),label))));
        const int px=jlimit(keyWidth+3,lastX-width-4,roundToInt(previous.x)+13);
        const int py=jlimit(rulerHeight+3,bottom-27,roundToInt(previous.y)+
                                    (previous.y>rulerHeight+35?-32:17));
        const Rectangle<int> badge(px,py,width,23);
        g.setColour(keyBlack.withAlpha(.94f));g.fillRoundedRectangle(badge.toFloat(),3);
        caption(g,label,badge,accent,Justification::centred);
    }
    if (mode == velocity && linearVelocity && !limitVelocity) {
        g.setColour(accent);
        g.drawLine(Line<float>(down, previous), 1.5f);
    }
}

void PianoRoll::previewKey(int pitch, float velocityValue, int trackIndex) {
    if (previewPitch == pitch) return;
    previewPitch = pitch;
    hoverPitch = pitch;
    studio.audio.preview(trackIndex < 0 ? studio.selectedTrack : trackIndex, pitch, velocityValue);
    repaint();
}

void PianoRoll::seekAt(float x, const ModifierKeys& modifiers) {
    if (const auto* clip = studio.clip()) {
        const auto step = unit(modifiers);
        const double pos = jlimit(0., clip->length, std::round(beatAt(x) / step) * step);
        studio.audio.seek(clip->start + pos);
        repaint();
    }
}

void PianoRoll::seekStart() {
    if (const auto* clip = studio.clip()) {
        studio.audio.seek(clip->start);
        offset = 0;
        clampView();
    }
}

void PianoRoll::playPart() {
    if (const auto* clip = studio.clip(); clip && !studio.audio.isPlaying()) {
        const double cursor = studio.audio.position();
        if (cursor < clip->start || cursor >= clip->start + clip->length) seekStart();
    }
    studio.togglePlayback();
}

void PianoRoll::focusLost(FocusChangeType) {
    noteScroll.reset();horizontalSign27=0;
    if (mode != none) abortGesture();
}
void PianoRoll::abortGesture() {
    if (mode == none) return;
    if (mode == controlEdit) lane->range = lane->before;
    if (mode == laneResize) {
        lane->preferredHeight = lane->initialHeight;
        lane->layout();
    }
    selection = baseSelection;
    if (mode != scrub && mode != keys) {
        offset = downOffset;
        topPitch = downPitch;
    }
    cancelGesture();
    clampView();
}
void PianoRoll::cancelGesture() {
    if (lastScroll > 0) beginDragAutoRepeat(0);
    lastScroll=0;
    boxDragged = false;
    releasing = false;
    lockedAxis = 0;
    movingHandle=sweepMenu=false;
    stretchFactor=1.;
    dragBounds={};
    draftOwners.clear();
    painted.clear();
    anchorNote=-1;
    paintLimited=false;
    if (mode == controlEdit) {
        lane->draft.clear();
        lane->original.clear();
        lane->hovering = false;
    }
    mode = none;
    editing = false;
    copyGesture = false;
    previewPitch = -1;
    originals.clear();
    draft.notes.clear();
    baseSelection.clear();
    gestureTrack.clear();
}

void PianoRoll::clearSelection() {
    cancelGesture();
    lane->range={};
    selection.clear();
    repaint();
}

void PianoRoll::commitEdit(Clip&& edited, std::set<int> nextSelection, std::vector<int> owners) {
    if (!studio.clip() || studio.busy() || layerRevision != studio.revision()) {
        abortGesture();
        return;
    }
    if (owners.empty() && !edited.notes.empty()) owners = layers.owners;
    std::vector<edit::PianoLayers::Change> changes;
    if (!layers.prepare(studio.project, edited.notes, owners, nextSelection, changes)) {
        abortGesture();
        studio.showStatus(String::fromUTF8("파트 위치와 음표 수를 확인하세요. 음표와 MPE 표현점은 각각 100만 개까지입니다."));
        return;
    }
    if (!changes.empty()) {
        // Select an actual changed note, including the old position on
        // deletion. Capture its value before cancelGesture releases the draft.
        const auto& first=changes.front();
        const auto& old=studio.project.tracks[first.track].clips[first.part].notes;
        size_t index=0;
        while (index<old.size() && index<first.notes.size() && old[index]==first.notes[index]) ++index;
        const auto& changedNote=first.notes.size()<old.size() ? old[index] : first.notes[index];
        lastEdit={changedNote.start,changedNote.pitch};
        if ((mode==move || mode==resize || mode==resizeLeft || mode==stretchLeft || mode==stretchRight) &&
            isPositiveAndBelow(anchorNote,(int)edited.notes.size())) {
            const auto& n=edited.notes[(size_t)anchorNote];
            lastEdit={n.start,n.pitch};
        }
        cancelGesture();
        studio.checkpoint();
        // Shrinking groups first ensures temporary growth from linked copies
        // cannot cause a valid transaction to exceed the project budget.
        const auto shrinks = [&](const auto& change) {
            return change.notes.size() <= studio.project.tracks[change.track].clips[change.part].notes.size();
        };
        std::stable_partition(changes.begin(),changes.end(),shrinks);
        for (auto& change : changes) {
            studio.project.tracks[change.track].clips[change.part].notes = std::move(change.notes);
            patterns::synchronise(studio.project, change.track, change.part);
        }
        studio.changed();
        syncLayers();
    }
    selection = std::move(nextSelection);
    repaint();
}

enum class PianoPick {
    invert=10, pitch, pitchClass, duration, velocity, highest, lowest,
    previous, next, extendLeft, extendRight, fitSelection, fitPart
};

namespace {
// The flat view is in owner order, not time order. Never reorder the source
// notes: linked parts and the Multi editor both use owner-local indices.
int adjacentNote(const std::vector<Note>& notes, const edit::Selection& selection, bool forward) {
    auto before = [&](int a, int b) {
        const auto& x=notes[a];
        const auto& y=notes[b];
        if (x.start!=y.start) return x.start<y.start;
        if (x.pitch!=y.pitch) return x.pitch<y.pitch;
        return a<b;
    };
    int edge=-1, target=-1;
    for (int i : selection)
        if (edge<0 || (forward ? before(edge,i) : before(i,edge))) edge=i;
    for (int i=0; i<(int)notes.size(); ++i) {
        if (edge>=0 && !(forward ? before(edge,i) : before(i,edge))) continue;
        if (target<0 || (forward ? before(i,target) : before(target,i))) target=i;
    }
    return target;
}

edit::Selection matchingNotes(const edit::PianoLayers& layers, const edit::Selection& source, PianoPick pick) {
    const auto& notes=layers.flat.notes;
    edit::Selection result;
    if (pick==PianoPick::invert) {
        for (int i=0; i<(int)notes.size(); ++i)
            if (!source.contains(i)) result.insert(result.end(),i);
    } else if (pick==PianoPick::highest || pick==PianoPick::lowest) {
        // Compare simultaneous events at the editor's MIDI tick resolution,
        // separately per instrument. Preserve unison ties and original timing.
        auto group=[&](int i){ return std::pair{layers.owners[i],std::llround(notes[i].start/tick)}; };
        std::map<std::pair<int,long long>,int> extreme;
        auto each=[&](auto visit){
            if (source.empty()) for (int i=0; i<(int)notes.size(); ++i) visit(i);
            else for (int i : source) visit(i);
        };
        each([&](int i){
            const int pitch=notes[i].pitch;
            auto entry=extreme.try_emplace(group(i),pitch).first;
            auto& value=entry->second;
            value=pick==PianoPick::highest ? jmax(pitch,value) : jmin(pitch,value);
        });
        each([&](int i){
            if (notes[i].pitch==extreme.at(group(i))) result.insert(result.end(),i);
        });
    } else if (!source.empty()) {
        auto value=[&](const Note& n)->long long {
            if (pick==PianoPick::pitchClass) return n.pitch%12;
            if (pick==PianoPick::duration) return std::llround(n.length/tick);
            if (pick==PianoPick::velocity) return roundToInt(n.velocity*127);
            return n.pitch;
        };
        std::set<long long> values;
        for (int i : source) values.insert(value(notes[i]));
        for (int i=0; i<(int)notes.size(); ++i)
            if (values.contains(value(notes[i]))) result.insert(result.end(),i);
    }
    return result;
}
} // namespace

bool verifyPianoSelection() {
    edit::PianoLayers layers;
    // Synthetic index fixture: out-of-order rows, duplicate keys, tick rounding.
    layers.flat.notes={{1,1,60,.6f},{0,.5,48,.5f},{tick*.1,.5,60,.3f},{0,1,60,.6f},{0,.5,35,.501f}};
    layers.owners={0,0,0,0,1};
    const auto& notes=layers.flat.notes;
    using S=edit::Selection;
    using P=PianoPick;
    return matchingNotes(layers,{1,2},P::invert)==S{0,3,4}
        && matchingNotes(layers,{0},P::pitch)==S{0,2,3}
        && matchingNotes(layers,{0},P::pitchClass)==S{0,1,2,3}
        && matchingNotes(layers,{0,4},P::pitchClass)==S{0,1,2,3,4}
        && matchingNotes(layers,{1},P::duration)==S{1,2,4}
        && matchingNotes(layers,{1},P::velocity)==S{1,4}
        && matchingNotes(layers,{},P::highest)==S{0,2,3,4}
        && matchingNotes(layers,{},P::lowest)==S{0,1,4}
        && matchingNotes(layers,{1,3},P::highest)==S{3}
        && matchingNotes(layers,{},P::pitch).empty()
        && adjacentNote(notes,{},true)==4 && adjacentNote(notes,{},false)==0
        && adjacentNote(notes,{1,3},true)==2 && adjacentNote(notes,{1,3},false)==4
        && adjacentNote(notes,{0},true)==-1 && adjacentNote({}, {},false)==-1;
}

void PianoRoll::selectNotes(PianoPick pick) {
    if (mode!=none || studio.busy() || !studio.clip()) return;
    syncLayers();
    const auto& notes=layers.flat.notes;
    std::erase_if(selection,[&](int i){ return !isPositiveAndBelow(i,(int)notes.size()); });
    if (pick==PianoPick::fitPart) { fitPart(); return; }
    if (notes.empty()) return;
    if (pick==PianoPick::fitSelection) {
        if (selection.empty()) return;
        double first=layers.flat.length,last=0;
        int low=127, high=0;
        for (int i : selection) {
            const auto& n=notes[i];
            first=jmin(first,n.start); last=jmax(last,n.start+n.length);
            low=jmin(low,n.pitch); high=jmax(high,n.pitch);
        }
        const double span=jmin(layers.flat.length,(last-first)*1.1);
        beatWidth=jmin(480.,jmax(1.,getWidth()-keyWidth-1.)/jmax(.01,span));
        offset=(first+last-visibleBeats())*.5;
        topPitch=high-low>=pitchRows() ? high : (high+low+pitchRows()-1)/2;
        clampView();
        return;
    }
    if (pick>=PianoPick::previous && pick<=PianoPick::extendRight) {
        const int i=adjacentNote(notes,selection,pick==PianoPick::next || pick==PianoPick::extendRight);
        if (i<0) return;
        if (pick==PianoPick::next || pick==PianoPick::previous) selection.clear();
        selection.insert(i);
        const auto& note=notes[i];
        const double width=visibleBeats();
        if (note.start<offset || note.start>=offset+width || note.start+note.length>offset+width)
            offset=note.start-jmax(0.,width-note.length)*.5;
        if (note.pitch>topPitch || note.pitch<=topPitch-pitchRows()) topPitch=note.pitch+pitchRows()/2;
        clampView();
    } else {
        if (selection.empty() && pick>=PianoPick::pitch && pick<=PianoPick::velocity) return;
        selection=matchingNotes(layers,selection,pick);
    }
    lane->range={};
    clearTimingPreview();
    timingDirty=true;
    repaint();
}

void PianoRoll::applyNoteFilter(edit::Selection next, bool fit) {
    if (!canEditTiming() || layerRevision!=studio.revision()) return;
    lane->range={};
    selection=std::move(next);
    timingDirty=true;
    clearTimingPreview();
    if (fit && !selection.empty()) selectNotes(PianoPick::fitSelection);
    repaint();
}

void PianoRoll::muteSelection(){
    syncLayers();
    if(!canEditTiming()||selection.empty())return;
    auto copy=layers.flat;
    bool mute=false;
    for(int i:selection){
        if(!isPositiveAndBelow(i,(int)copy.notes.size()))return;
        mute|=!copy.notes[(size_t)i].muted;
    }
    for(int i:selection)copy.notes[(size_t)i].muted=mute;
    clearTimingPreview();timingDirty=true;
    commitEdit(std::move(copy),selection);
}
void PianoRoll::selectionMenu() {
    PopupMenu menu;
    const bool any=!layers.flat.notes.empty(), picked=!selection.empty();
    menu.addSectionHeader(String::fromUTF8("음표 선택"));
    menu.addItem(40,String::fromUTF8("음표 찾기    Cmd/Ctrl+F"),any && (bool)openNoteFilter);
    menu.addItem((int)PianoPick::invert,String::fromUTF8("선택 반전    I"),any);
    menu.addItem(41,"MIDI Transform    Shift+T",picked);
    menu.addItem(42,String::fromUTF8("모티프 보관함    Shift+B"));
    menu.addItem(43,String::fromUTF8("음표 Mute    M"),picked);
    PopupMenu match;
    match.addItem((int)PianoPick::pitch,String::fromUTF8("같은 음높이    H"));
    match.addItem((int)PianoPick::pitchClass,String::fromUTF8("같은 음이름 (옥타브 무관)    Shift+H"));
    match.addItem((int)PianoPick::duration,String::fromUTF8("같은 길이"));
    match.addItem((int)PianoPick::velocity,String::fromUTF8("같은 Velocity"));
    menu.addSubMenu(String::fromUTF8("같은 조건의 음표 추가"),match,picked);
    PopupMenu voices;
    voices.addSectionHeader(String::fromUTF8(picked ? "선택 범위에서 트랙별로" : "전체 파트에서 트랙별로"));
    voices.addItem((int)PianoPick::highest,String::fromUTF8("최고음"));
    voices.addItem((int)PianoPick::lowest,String::fromUTF8("최저음"));
    menu.addSubMenu(String::fromUTF8("시작점별 최고음 · 최저음"),voices,any);
    PopupMenu navigate;
    navigate.addItem((int)PianoPick::previous,String::fromUTF8("이전 음표    Alt+←"));
    navigate.addItem((int)PianoPick::next,String::fromUTF8("다음 음표    Alt+→"));
    navigate.addItem((int)PianoPick::extendLeft,String::fromUTF8("이전 음표도 선택    Alt+Shift+←"));
    navigate.addItem((int)PianoPick::extendRight,String::fromUTF8("다음 음표도 선택    Alt+Shift+→"));
    menu.addSubMenu(String::fromUTF8("이전 · 다음 음표"),navigate,any);
    menu.addItem((int)PianoPick::fitSelection,String::fromUTF8("선택에 맞춤    Z"),picked);
    menu.addItem((int)PianoPick::fitPart,String::fromUTF8("파트에 맞춤    Shift+Z"));
    menu.addSeparator();
    menu.addSectionHeader(String::fromUTF8("드래그로 음표 선택"));
    const char* titles[]={"닿기   ·   일부만 걸쳐도 선택", "시작점   ·   시작이 안에 있는 음표", "포함   ·   처음부터 끝까지 들어온 음표"};
    for (int i=0;i<3;++i) menu.addItem(i+1,String::fromUTF8(titles[i]),true,(int)inclusion==i);
    menu.addSeparator();
    menu.addSectionHeader(String::fromUTF8("음표 색상"));
    const char* colours[]={"트랙", "Velocity", "음높이"};
    for (int i=0;i<3;++i) menu.addItem(i+4,String::fromUTF8(colours[i]),true,(int)lane->colours==i);
    menu.showMenuAsync(PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(Rectangle<int>(0,0,keyWidth,rulerHeight))),
        [safe=Component::SafePointer<PianoRoll>(this),revision=layerRevision,track=studio.selectedTrack,
         part=studio.selectedClip,wasMulti=multi](int id){
            if (!safe || !safe->isShowing()) return;
            if(id>=41&&id<=43){
                if (safe->studio.revision()!=revision||safe->studio.selectedTrack!=track||
                    safe->studio.selectedClip!=part||safe->multi!=wasMulti)return;
                if(id==43)safe->muteSelection();
                else if(safe->openNoteTools)safe->openNoteTools(id==42);
                return;
            }
            if(id==40 && safe->openNoteFilter) {
                if (safe->studio.revision()==revision && safe->studio.selectedTrack==track &&
                    safe->studio.selectedClip==part && safe->multi==wasMulti) safe->openNoteFilter();
                return;
            }
            if (id>=(int)PianoPick::invert && id<=(int)PianoPick::fitPart) {
                if (safe->studio.revision()!=revision || safe->studio.selectedTrack!=track ||
                    safe->studio.selectedClip!=part || safe->multi!=wasMulti) return;
                safe->selectNotes((PianoPick)id);
            } else if (id>=4 && id<=6) safe->lane->colours=(ControllerEditor::NoteColours)(id-4);
            else if (id>=1 && id<=3) safe->inclusion=(edit::Inclusion)(id-1);
            safe->grabKeyboardFocus();
            safe->repaint();
        });
}

void PianoRoll::MouseSettings::load(const File& file) {
    if (file.getSize()<=0 || file.getSize()>4096) return;
    const auto json=JSON::parse(file);
    const auto* buttons=json["buttons"].getArray();
    if (!buttons || buttons->size()!=3 || !json["guides"].isBool() || !json["handles"].isBool()) return;
    auto parsed=actions;
    for (int i=0;i<3;++i) {
        const auto& code=buttons->getReference(i);
        if (!code.isInt() || !isPositiveAndBelow((int)code,(int)MouseAction::count)) return;
        parsed[(size_t)i]=(MouseAction)(int)code;
    }
    actions=parsed;
    guides=(bool)json["guides"];
    handles=(bool)json["handles"];
}
bool PianoRoll::MouseSettings::save(const File& file) const {
    var json(new DynamicObject);
    Array<var> buttons;
    for (const auto action:actions) buttons.add((int)action);
    json.getDynamicObject()->setProperty("buttons",buttons);
    json.getDynamicObject()->setProperty("guides",guides);
    json.getDynamicObject()->setProperty("handles",handles);
    return file.replaceWithText(JSON::toString(json));
}
PianoRoll::MouseAction PianoRoll::gridAction(ModifierKeys mods) const {
    if (mods.isPopupMenu() && mods.isShiftDown()) return MouseAction::menu;
    return mouseSettings.actions[mods.isMiddleButtonDown()?2:mods.isPopupMenu()?1:0];
}
void PianoRoll::populateMouseMenu(PopupMenu& menu) const {
    const char* names[]{"왼쪽 버튼","오른쪽 버튼","가운데 버튼"};
    const char* actions[]{"현재 도구","음표 지우기 · 빈 곳 메뉴","편집 메뉴","화면 이동",
                          "영역 선택","지우기","나누기","브러시"};
    menu.addSectionHeader(String::fromUTF8("음표 영역"));
    for (int b=0;b<3;++b) {
        PopupMenu choices;
        for (int i=0;i<(int)MouseAction::count;++i)
            choices.addItem(100+b*10+i,String::fromUTF8(actions[i]),true,
                            mouseSettings.actions[(size_t)b]==(MouseAction)i);
        menu.addSubMenu(String::fromUTF8(names[b])+String::fromUTF8("   ·   ")+
                        String::fromUTF8(actions[(int)mouseSettings.actions[(size_t)b]]),choices);
    }
    menu.addSeparator();
    menu.addItem(140,String::fromUTF8("드래그 정렬선"),true,mouseSettings.guides);
    menu.addItem(141,String::fromUTF8("그룹 이동 · 배율 핸들"),true,mouseSettings.handles);
    menu.addItem(142,String::fromUTF8("마우스와 표시 설정 초기화"));
}
void PianoRoll::mouseMenuResult(int id) {
    if (id==140) mouseSettings.guides=!mouseSettings.guides;
    else if (id==141) mouseSettings.handles=!mouseSettings.handles;
    else if (id==142) mouseSettings={};
    else if (id>=100 && id<130 && id%10<(int)MouseAction::count)
        mouseSettings.actions[(size_t)(id-100)/10]=(MouseAction)(id%10);
    else return;
    if (!mouseSettings.save(studio.studioData("piano-mouse-v1.json")))
        studio.showStatus(String::fromUTF8("마우스 설정을 저장할 수 없어 이번 실행에만 적용됩니다."));
    repaint();
}
void PianoRoll::mouseOptions(Component& anchor) {
    PopupMenu menu;
    populateMouseMenu(menu);
    menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&anchor),
        [safe=Component::SafePointer<PianoRoll>(this)](int id) {
            if (!safe || !safe->isShowing()) return;
            safe->mouseMenuResult(id);
            safe->grabKeyboardFocus();
        });
}

void PianoRoll::gridMenu(Point<float> point) {
    const auto where=beatAt(point.x);
    const auto at=std::floor((where+epsilon)/downStep)*downStep;
    const bool picked=!selection.empty();
    PopupMenu menu;
    menu.addItem(1,String::fromUTF8("여기에 붙여넣기"),!clipboard.empty() && where<layers.flat.length);
    if (picked) {
        menu.addSeparator();
        menu.addItem(2,String::fromUTF8("복사    Cmd/Ctrl+C"));
        menu.addItem(3,String::fromUTF8("잘라내기    Cmd/Ctrl+X"));
        menu.addItem(4,String::fromUTF8("복제    Cmd/Ctrl+D"));
        menu.addItem(5,String::fromUTF8("삭제    Delete"));
        menu.addSeparator();
        menu.addItem(6,"Quantize    Q");
        menu.addItem(7,String::fromUTF8("Mute 전환    M"));
        menu.addItem(8,String::fromUTF8("선택에 맞춤    Z"));
        menu.addItem(9,String::fromUTF8("선택 해제    Esc"));
        PopupMenu tools;
        tools.addItem(17,String::fromUTF8("여기서 나누기"),at>0. && at<layers.flat.length);
        tools.addItem(18,String::fromUTF8("같은 음높이 이어 붙이기"),selection.size()>1);
        tools.addItem(19,String::fromUTF8("겹친 음표 정리"),selection.size()>1);
        tools.addItem(20,"Legato",selection.size()>1);
        tools.addItem(21,String::fromUTF8("같은 음높이 추가    H"));
        tools.addItem(22,String::fromUTF8("같은 길이 추가"));
        tools.addItem(23,String::fromUTF8("선택 반전    I"));
        menu.addSubMenu(String::fromUTF8("음표 편집 · 선택"),tools);
    } else {
        menu.addItem(10,String::fromUTF8("모두 선택    Cmd/Ctrl+A"),!layers.flat.notes.empty());
        menu.addItem(11,String::fromUTF8("파트에 맞춤    Shift+Z"));
    }
    menu.addSeparator();
    menu.addItem(12,String::fromUTF8("음표 찾기    Cmd/Ctrl+F"),(bool)openNoteFilter);
    menu.addItem(13,picked?String("MIDI Transform    Shift+T"):String::fromUTF8("모티프 보관함    Shift+B"),(bool)openNoteTools);
    menu.addItem(14,String::fromUTF8("이벤트 · MPE    Shift+E"),(bool)openEvents22);
    menu.addItem(15,String::fromUTF8("Groove 편집"),(bool)openEvents22);
    if(const auto* t=studio.track();t&&(t->groove.swing>0||groove::repeats(*t)))
        menu.addItem(24,String::fromUTF8("연타와 Swing을 음표로 펼치기"),t->frozenFile.isEmpty());
    menu.addSeparator();
    menu.addItem(16,String::fromUTF8("마지막 편집 위치    Shift+Home"),lastEdit.beat>=0);
    PopupMenu mouse;
    populateMouseMenu(mouse);
    menu.addSubMenu(String::fromUTF8("마우스와 표시 설정"),mouse);
    menu.showMenuAsync(PopupMenu::Options().withTargetScreenArea(
        localAreaToGlobal(Rectangle<int>(roundToInt(point.x),roundToInt(point.y),1,1))),
        [safe=Component::SafePointer<PianoRoll>(this),revision=layerRevision,track=studio.selectedTrack,
         part=studio.selectedClip,wasMulti=multi,at,picked,before=selection](int id) {
            if (!safe || !safe->isShowing() || !safe->canEditTiming() ||
                safe->studio.revision()!=revision || safe->studio.selectedTrack!=track ||
                safe->studio.selectedClip!=part || safe->multi!=wasMulti || safe->selection!=before) return;
            safe->grabKeyboardFocus();
            safe->applyGridMenu(id,at,picked);
        });
}

void PianoRoll::applyGridMenu(int id,double at,bool picked) {
    switch(id) {
    case 1: pasteGroup(at,clipboard,clipboardTracks); break;
    case 24: if(const auto done=studio.flattenGroove11(studio.selectedTrack);done.isNotEmpty())studio.showStatus(done); break;
    case 2: copyNotes(); break;
    case 3: copyNotes(true); break;
    case 4: duplicateSelected(); break;
    case 5: removeSelected(); break;
    case 6: quantize(); break;
    case 7: muteSelection(); break;
    case 8: selectNotes(PianoPick::fitSelection); break;
    case 9: clearSelection(); break;
    case 10: selectAll(); break;
    case 11: fitPart(); break;
    case 12: if (openNoteFilter) openNoteFilter(); break;
    case 13: if (openNoteTools) openNoteTools(!picked); break;
    case 14: case 15: if (openEvents22) openEvents22(id==15); break;
    case 16: jumpToEdit(); break;
    case 17: splitSelected(at); break;
    case 18: glueSelected(); break;
    case 19: trimSelected(); break;
    case 20: legato(); break;
    case 21: selectNotes(PianoPick::pitch); break;
    case 22: selectNotes(PianoPick::duration); break;
    case 23: selectNotes(PianoPick::invert); break;
    default: mouseMenuResult(id); break;
    }
}

void PianoRoll::updateBox(Point<float> pos) {
    const auto& c=layers.flat;
    const bool pitches=mode==pitchRange;
    const int a=pitchAt(down.y), b=pitchAt(pos.y);
    const double x1=beatAt(down.x), x2=beatAt(pos.x);
    // Interpret narrow vertical sweeps as one displayed pixel. A full-beat
    // boundary must not capture the previous note when the left edge touches it.
    double lo=jmin(x1,x2), hi=jmax(x1,x2);
    if (pitches) { lo=0;hi=c.length; }
    else if (hi-lo<1./beatWidth) hi=lo+1./beatWidth;
    selection=edit::selectBox(c.notes,baseSelection,marquee,pitches ? edit::Inclusion::touch : inclusion,
                              lo,hi,a,b,&noteIndex27);
    if (pitches) {
        lassoRect=Rectangle<float>((float)keyWidth,(float)(rulerHeight+(topPitch-jmax(a,b))*rowHeight),
                                   (float)(getWidth()-keyWidth),(float)((std::abs(a-b)+1)*rowHeight));
    } else lassoRect=Rectangle<float>(down,pos).expanded(.5f);
    previous=pos;
    hoverPitch=b;
    repaint();
}

void PianoRoll::scrollEdges(Point<float> pos) {
    // Start scrolling before the pointer leaves a maximised window. A stationary
    // pointer keeps producing drag events, even on displays with no outer margin.
    constexpr float edge=14.f;
    const auto axis=[](float value,float low,float high) {
        return value < low ? -jlimit(.25f,3.f,(low-value)/15.f) :
               value > high ? jlimit(.25f,3.f,(value-high)/15.f) : 0.f;
    };
    auto dx = mode==pitchRange || lockedAxis==2 ? 0.f :
              axis(pos.x,keyWidth+edge,getWidth()-edge);
    const bool vertical=mode==pitchRange || mode==lasso || (mode==move && lockedAxis!=1);
    auto dy = vertical ? -axis(pos.y,rulerHeight+edge,laneBottom()-edge) : 0.f;
    // A vertical sweep along the first beat must not scroll time horizontally.
    // Allow a sweep to enter a different edge, or deliberately drag beyond the grid.
    if (pos.x >= keyWidth && pos.x < getWidth() && std::abs(pos.x-dragStart.x)<5.f) dx=0;
    if (pos.y >= rulerHeight && pos.y < laneBottom() && std::abs(pos.y-dragStart.y)<5.f) dy=0;
    if ((!dx && !dy) || releasing) {
        if (lastScroll>0) beginDragAutoRepeat(0);
        lastScroll=0;
        return;
    }
    const auto now=Time::getMillisecondCounterHiRes();
    if (lastScroll<=0) {
        lastScroll=now;
        beginDragAutoRepeat(32);
        return;
    }
    if (now-lastScroll<30.) return;
    lastScroll=now;
    const auto initialOffset=offset;
    const auto initialTop=topPitch;
    offset+=dx*14./beatWidth;
    topPitch+=dy==0 ? 0 : (dy>0 ? 1 : -1)*jmax(1,roundToInt(std::abs(dy)));
    clampView();
    if (offset==initialOffset && topPitch==initialTop) {
        beginDragAutoRepeat(0);
        lastScroll=0;
        return;
    }
    const float shiftX=(float)((downOffset-offset)*beatWidth);
    const float shiftY=(float)((topPitch-downPitch)*rowHeight);
    const auto anchor=dragStart.translated(shiftX,shiftY);
    previous+=anchor-down;
    down=anchor;
}

void PianoRoll::startDraft() {
    draft.notes = layers.flat.notes;
    draft.length = layers.flat.length;
    draftOwners = layers.owners;
    editing = true;
}

bool PianoRoll::beginNote() {
    // Keep the press position even if release jitters across a beat or pitch boundary.
    const double at = beatAt(dragStart.x);
    const double start = jmax(0., std::floor((at + epsilon) / downStep) * downStep);
    if (at >= layers.flat.length || start > layers.flat.length - .01) return false;
    startDraft();
    const auto length = jmin(drawLength > 0 ? drawLength : studio.snap, draft.length - start);
    draft.notes.push_back({start, length, scaleInput(pitchAt(dragStart.y)), .75f});
    draftOwners.push_back(0);
    selection = {(int)draft.notes.size() - 1};
    previewKey(draft.notes.back().pitch, draft.notes.back().velocity);
    return true;
}

void PianoRoll::mouseDown(const MouseEvent& e) {
    if (!studio.clip() || studio.busy()) return;
    grabKeyboardFocus();
    clearTimingPreview();
    timingDirty=true;
    abortGesture();
    syncLayers();
    const auto* clip=&layers.flat;
    std::erase_if(selection, [&](int i) { return !isPositiveAndBelow(i, (int)clip->notes.size()); });
    noteScroll.reset();horizontalSign27=0;
    gestureGeneration = studio.editGeneration;
    gestureTrack = studio.track()->id;
    gesturePart = studio.selectedClip;
    dragStart = rawPointer = down = previous = e.position;
    downStep=unit(e.mods);
    ghostHover={};
    downOffset = offset;
    downPitch = topPitch;
    baseSelection = selection;
    const bool inGrid=e.x>=keyWidth && e.y>=rulerHeight && e.y<laneBottom()-3;
    const auto action=inGrid ? gridAction(e.mods) : MouseAction::tool;
    gestureTool=tool;
    if (action==MouseAction::pan || (!inGrid && e.mods.isMiddleButtonDown())) {
        mode = pan;
        setMouseCursor(MouseCursor::DraggingHandCursor);
        return;
    }
    if (std::abs(e.y - laneBottom()) <= 3) {
        mode = laneResize;
        lane->initialHeight = laneHeight;
        setMouseCursor(MouseCursor::UpDownResizeCursor);
        return;
    }
    if (e.y < laneBottom()) lane->range={};
    if (e.x < keyWidth) {
        if (e.y < rulerHeight) { selectionMenu(); return; }
        if (e.y >= rulerHeight && e.y < laneBottom()) {
            if (e.mods.isCommandDown()) {
                mode=pitchRange;
                marquee=e.mods.isAltDown()?edit::Marquee::subtract:
                        e.mods.isShiftDown()?edit::Marquee::add:edit::Marquee::replace;
                updateBox(down);
                return;
            }
            mode = keys;
            previewKey(pitchAt(e.position.y), .8f);
        }
        return;
    }
    if (e.y < rulerHeight) {
        mode = scrub;
        seekAt(e.position.x, e.mods);
        return;
    }
    if (e.y >= getHeight() - barHeight) return;
    const int hit = hitNote(e.position);
    if (inGrid) {
        if (action==MouseAction::menu || (action==MouseAction::eraseMenu && hit<0 && tool!=Erase)) {
            mode=pendingMenu;
            sweepMenu=action==MouseAction::eraseMenu;
            if (hit>=0 && !selection.contains(hit)) selection={hit};
            repaint();
            return;
        }
        if (action==MouseAction::box) gestureTool=Select;
        if (action==MouseAction::slice) gestureTool=Slice;
        if (action==MouseAction::brush) gestureTool=Brush;
        if (action==MouseAction::erase || action==MouseAction::eraseMenu) gestureTool=Erase;
        const auto handle=handleAt(e.position,e.mods);
        if (handle!=none) {
            mode=handle;
            dragBounds=edit::noteExtent(clip->notes,selection);
            anchorNote=handle==stretchRight ? dragBounds.last : dragBounds.first;
            movingHandle=handle==move;
            copyGesture=movingHandle && e.mods.isCommandDown();
            return;
        }
    }
    if (e.y < laneBottom() && (ghosts || multi) && !e.mods.isShiftDown() && !e.mods.isPopupMenu() &&
        e.mods.isCommandDown() && e.mods.isAltDown()) {
        const auto target=ghostAt(e.position);
        if (target.track>=0) {
            const auto& part=studio.project.tracks[(size_t)target.track].clips[(size_t)target.part];
            const auto clicked=part.notes[(size_t)target.note];
            switchPart(target.track,target.part);
            if (studio.selectedTrack==target.track && studio.selectedClip==target.part) {
                selection={target.note};
                previewKey(clicked.pitch,clicked.velocity,target.track);
                previewPitch=-1;
                repaint();
            }
            return;
        }
    }
    if (e.y >= laneBottom()) {
        if (lane->key >= 0) {
            lane->begin(e);
            return;
        }
        mode = velocity;
        resetPan = lane->key == notePanLane && e.mods.isPopupMenu();
        linearVelocity = e.mods.isShiftDown();
        limitVelocity = e.mods.isCommandDown() && !selection.empty();
    } else if (gestureTool == Erase && !e.mods.isShiftDown()) {
        mode = erase;
        anchorNote = hit;
    } else if (gestureTool == Slice && !e.mods.isShiftDown()) {
        if (hit >= 0 && !selection.contains(hit)) selection = {hit};
        const auto division = unit(e.mods);
        splitSelected(std::round(beatAt(e.position.x) / division) * division);
        return;
    } else if (gestureTool == Brush && !e.mods.isShiftDown() && !e.mods.isCommandDown()) {
        mode=brush;
    } else if (hit >= 0) {
        if (e.getNumberOfClicks() == 2 && !e.mods.isAnyModifierKeyDown() && multi && noteRow(hit) > 0) {
            const auto row = layers.rows[(size_t)noteRow(hit)];
            switchPart(row.track,row.part);
            return;
        }
        // A selection-only left sweep can start on top of a note, even in
        // densely packed parts. Keep Cmd-drag for copying and Shift for adding.
        if (gestureTool==Select&&!e.mods.isShiftDown()&&!e.mods.isCommandDown()){
            mode=lasso;marquee=marqueeMode(e.mods);anchorNote=hit;
            lassoRect={down,down};
            if(e.mods.isAltDown())selection.erase(hit);
            else selection={hit};
            repaint();
            return;
        }
        if (e.mods.isShiftDown()) {
            // Shift-click toggles one note, but Shift-drag can start over a
            // note in a dense passage. Use the pre-click set once it moves.
            mode = lasso;
            marquee = marqueeMode(e.mods);
            anchorNote = hit;
            lassoRect = {down,down};
            edit::marqueeHit(selection,hit,e.mods.isAltDown()?edit::Marquee::subtract:edit::Marquee::toggle);
            repaint();
            return;
        }
        if (!selection.contains(hit)) selection = {hit};
        anchorNote=hit;
        copyGesture = e.mods.isCommandDown();
        mode = copyGesture ? move : edgeAt(clip->notes[(size_t)hit], e.position.x);
        previewKey(clip->notes[(size_t)hit].pitch, clip->notes[(size_t)hit].velocity,noteTrack(hit));
        // A selection click needs no copy of the part. Start an edit only once
        // the pointer actually moves, using the unchanged layer as the source.
        return;
    } else if (gestureTool == Select || e.mods.isShiftDown() || e.mods.isCommandDown()) {
        mode = lasso;
        marquee=marqueeMode(e.mods);
        if(marquee == edit::Marquee::replace) selection.clear();
        lassoRect = {down, down};
        repaint();
        return;
    } else if (gestureTool == Smart) {
        // Allocate no draft, schedule no preview, and take no undo step for a box selection.
        mode = pendingNote;
        return;
    } else {
        mode = draw;
    }

    // Keep the project immutable during a drag. A gesture becomes exactly one undo item.
    if (mode == draw) {
        if (!beginNote()) cancelGesture();
        return;
    }
    startDraft();
    if (mode == brush) {
        for(size_t i=0; i<draft.notes.size(); ++i) {
            if (draftOwners[i] != 0) continue;
            const auto& n = draft.notes[i];
            const int cell = (int)std::floor((n.start+epsilon)/studio.snap);
            painted.emplace(cell,n.pitch);
        }
        selection.clear();
        paintGrid(e.position);
    } else if (mode == erase) {
        eraseTo(e.position);
    } else if (mode == velocity) {
        paintVelocity(e.position);
    }
    repaint();
}

void PianoRoll::eraseTo(Point<float> p) {
    const Line<float> sweep(previous, p);
    size_t next=0;
    for(size_t i=0;i<draft.notes.size();++i){
        const auto r=noteRect(draft.notes[i]);
        if (multi && p == previous) {
            if ((int)i==anchorNote) continue;
        } else if (r.contains(p) || r.intersects(sweep)) continue;
        if(next!=i){
            draft.notes[next]=draft.notes[i];
            draftOwners[next]=draftOwners[i];
        }
        ++next;
    }
    anchorNote=-1;
    if(next==draft.notes.size())return;
    draft.notes.resize(next);
    draftOwners.resize(next);
    selection.clear();
}

void PianoRoll::paintGrid(Point<float> p) {
    // Sample the hand-drawn path once per touched column even during a fast drag.
    const auto step=studio.snap;
    const auto first=(int)std::floor(beatAt(previous.x)/step);
    const auto last=(int)std::floor(beatAt(p.x)/step);
    const auto count=std::abs(last-first);
    const auto direction=last<first ? -1 : 1;
    for(int k=0; k<=count; ++k) {
        const int column=first+k*direction;
        const auto at=column*step;
        if (at < 0 || at > draft.length - .01) continue;
        if(draft.notes.size()>=limits21::events) {
            paintLimited=true;
            break;
        }
        const auto pitch = scaleInput(pitchAt(count ? previous.y+(p.y-previous.y)*((float)k/count) : p.y));
        if (!painted.emplace(column,pitch).second) continue;
        selection.insert((int)draft.notes.size());
        draft.notes.push_back({at,jmin(step,draft.length-at),pitch,.75f});
        draftOwners.push_back(0);
        if (k==count) previewKey(pitch,.75f);
    }
}

void PianoRoll::paintVelocity(Point<float> p) {
    const auto from = linearVelocity ? down : previous;
    if (linearVelocity) draft.notes = layers.flat.notes;
    const auto width = p.x - from.x;
    const float left = jmin(from.x, p.x), right = jmax(from.x, p.x);
    const bool isPan=lane->key==notePanLane;
    auto set = [&](Note& n,float y) {
        const auto fraction=(getHeight() - barHeight - 7.f - y) / (laneHeight - 16.f);
        if (isPan) n.pan=resetPan ? 0.f : panAtPosition(fraction);
        else n.velocity=jlimit(1.f/127,1.f,fraction);
    };
    // A vertical stroke changes the nearest onset. Cmd/Ctrl targets a selection only.
    float nearest = 6.f;
    if (!limitVelocity && std::abs(width) < 2)
        for (int i=0;i<(int)draft.notes.size();++i)
            if (!isPan || supportsPan(i)) nearest = jmin(nearest, std::abs(noteRect(draft.notes[i]).getX() - p.x));
    for (int i = 0; i < (int)draft.notes.size(); ++i) {
        if (isPan && !supportsPan(i)) continue;
        auto& n = draft.notes[(size_t)i];
        const auto x = noteRect(n).getX();
        if (limitVelocity) {
            if (selection.contains(i)) set(n,p.y);
        } else if (std::abs(width) < 2) {
            if (std::abs(x - p.x) <= nearest + .01f) set(n,p.y);
        } else if (x >= left - 1 && x <= right + 1) {
            const auto fraction = jlimit(0.f, 1.f, (x - from.x) / width);
            set(n,from.y + fraction * (p.y - from.y));
        }
    }
}

void PianoRoll::mouseDrag(const MouseEvent& e) {
    if (mode == none) return;
    if (!studio.clip() || studio.busy()) {abortGesture();return;}
    const auto* c=&layers.flat;
    if (gestureGeneration != studio.editGeneration || studio.track()->id != gestureTrack ||
        studio.selectedClip != gesturePart) {
        clearSelection();
        return;
    }
    auto pos = e.position;
    rawPointer=pos;
    if (mode == laneResize) {
        lane->preferredHeight = jlimit(80, 360, lane->initialHeight + roundToInt(down.y - pos.y));
        lane->layout();
        clampView();
        return;
    }
    if (mode == controlEdit) {
        if (e.getDistanceFromDragStart()>=3 || lastScroll>0) scrollEdges(pos);
        lane->drag(pos);
        return;
    }
    if (mode == scrub) {
        seekAt(pos.x, e.mods);
        return;
    }
    if (mode == keys) {
        previewKey(pitchAt(pos.y), .8f);
        return;
    }
    if (mode == pan) {
        offset = downOffset + (down.x - pos.x) / beatWidth;
        topPitch = downPitch + roundToInt((pos.y - down.y) / rowHeight);
        clampView();
        if(offset!=downOffset && studio.audio.isPlaying() && !studio.exporting)follow=false;
        return;
    }
    if (mode==pendingNote || mode==pendingMenu) {
        if (!crossedClickRadius(dragStart,pos)) return;
        if (mode==pendingMenu) {
            if (!sweepMenu) return;
            mode=erase;
            startDraft();
        } else {
            mode=lasso;
            marquee=e.mods.isShiftDown() ? marqueeMode(e.mods) : edit::Marquee::replace;
            boxDragged=true;
            setMouseCursor(MouseCursor::CrosshairCursor);
        }
    }
    if (mode==lasso && !boxDragged) {
        if (e.getDistanceFromDragStart()<3) return;
        boxDragged=true;
    }
    if (mode==move) {
        if (!e.mods.isShiftDown()) lockedAxis=0;
        else if (!lockedAxis && e.getDistanceFromDragStart()>=3)
            lockedAxis=std::abs(pos.x-dragStart.x)>=std::abs(pos.y-dragStart.y) ? 1 : 2;
    }
    if (e.getDistanceFromDragStart()>=3 || lastScroll>0) scrollEdges(pos);
    if (mode == erase || mode == lasso || mode == velocity || mode == brush || mode==move ||
        mode==resize || mode==resizeLeft || mode==stretchLeft || mode==stretchRight || mode==pitchRange || mode==draw) {
        pos.x = jlimit((float)keyWidth, (float)getWidth(), pos.x);
        if (mode == velocity)
            pos.y = jlimit((float)laneBottom(), (float)getHeight() - barHeight - 1, pos.y);
        else
            pos.y = jlimit((float)rulerHeight, (float)laneBottom() - 1, pos.y);
    }
    if (mode == lasso || mode==pitchRange) {
        updateBox(pos);
        return;
    } else if (mode == brush) {
        paintGrid(pos);
    } else if (mode == erase) {
        eraseTo(pos);
    } else if (mode == velocity) {
        paintVelocity(pos);
        lane->movePointer(pos, e.mods);
    } else if (mode == draw) {
        if (std::abs(pos.x - down.x) > 3) {
            auto& note = draft.notes.back();
            const double step = unit(e.mods);
            const auto end = std::round(beatAt(pos.x) / step) * step;
            note.length = jmin(c->length - note.start, jmax(jmax(.01, step), end - note.start));
        }
    } else if (e.getDistanceFromDragStart() >= 3 || editing) {
        const auto step = unit(e.mods);
        const double delta = lockedAxis==2 ? 0. : std::round((pos.x - down.x) / beatWidth / step) * step;
        int semitones = lockedAxis==1 ? 0 : roundToInt((down.y - pos.y) / rowHeight);
        if(mode==move)semitones=scaleDrag(semitones);
        if (!editing && delta==0 && (mode!=move || semitones==0)) return;
        if (!editing) startDraft();
        if (copyGesture && (delta != 0 || semitones != 0)) {
            originals=c->notes;
            std::set<int> copies;
            for (int i : selection) {
                copies.insert((int)originals.size());
                if (anchorNote==i)anchorNote=(int)originals.size();
                originals.push_back(c->notes[(size_t)i]);
                draftOwners.push_back(layers.owners[(size_t)i]);
            }
            selection = std::move(copies);
            copyGesture = false;
            draft.notes = originals;
        }
        if (mode == move) {
            edit::move(draft, originals.empty()?c->notes:originals, selection, delta, semitones);
            if (isPositiveAndBelow(anchorNote,(int)draft.notes.size())) {
                const auto& first = draft.notes[(size_t)anchorNote];
                previewKey(first.pitch, first.velocity,noteTrack(anchorNote));
            }
        } else if (mode==stretchLeft || mode==stretchRight) {
            stretchFactor=edit::stretchNotes(draft,c->notes,selection,dragBounds,delta,mode==stretchLeft);
        } else {
            edit::resize(draft, c->notes, selection, delta, mode == resizeLeft);
        }
    }
    previous = pos;
    repaint();
}

void PianoRoll::mouseUp(const MouseEvent& e) {
    if (mode == none) return;
    if (studio.busy()) {abortGesture();return;}
    if (!studio.clip() || gestureGeneration!=studio.editGeneration ||
        gestureTrack!=studio.track()->id || gesturePart!=studio.selectedClip) {
        clearSelection();
        return;
    }
    // Fast releases, especially beyond the grid, can arrive without a final drag.
    if (e.position!=rawPointer && (e.getDistanceFromDragStart()>=3 || boxDragged || rawPointer!=dragStart)) {
        releasing=true;
        mouseDrag(e);
        if (mode==none) return;
    }
    if (mode==pendingMenu) {
        cancelGesture();
        gridMenu(dragStart);
        return;
    }
    if (mode==pendingNote && !beginNote()) selection.clear();
    if (gestureTool==Smart && !movingHandle && !editing && !copyGesture && e.getDistanceFromDragStart()<3 &&
        (mode==move || mode==resize || mode==resizeLeft)) selection={anchorNote};
    const auto* clip = studio.clip() ? &layers.flat : nullptr;
    if (mode == controlEdit && clip && gestureGeneration == studio.editGeneration &&
        gestureTrack == studio.track()->id && gesturePart == studio.selectedClip)
        lane->commit();
    if (editing && clip && gestureGeneration == studio.editGeneration && gestureTrack == studio.track()->id &&
        gesturePart == studio.selectedClip) {
        if (mode == move && originals.size() > clip->notes.size() && !selection.empty()) {
            const auto& n = draft.notes[(size_t)*selection.begin()];
            if (n == originals[(size_t)*selection.begin()]) {
                selection = baseSelection;
                cancelGesture();
                repaint();
                return;
            }
        }
        if ((mode == draw && std::abs(e.position.x - down.x) > 3) || mode == resize || mode == resizeLeft)
            if (!selection.empty() && draft.notes != clip->notes)
                drawLength = draft.notes[(size_t)*selection.begin()].length;
        if (paintLimited) {
            abortGesture();
            studio.showStatus(String::fromUTF8("프로젝트의 음표 한도를 초과해 브러시 입력을 취소했습니다."));
        } else commitEdit(std::move(draft), selection,std::move(draftOwners));
    } else if (editing) {
        selection.clear();
    }
    cancelGesture();
    mouseMove(e);
    repaint();
    if (gestureFinished) gestureFinished();
}

void PianoRoll::mouseMove(const MouseEvent& e) {
    syncLayers();
    lane->movePointer(e.position, e.mods);
    const int pitch = e.y >= rulerHeight && e.y < laneBottom() ? pitchAt(e.position.y) : -1;
    if (pitch != hoverPitch) {
        auto refresh=[this](int note){
            if(note>=0)repaint(0,rulerHeight+(topPitch-note)*rowHeight,getWidth(),rowHeight);
        };
        refresh(hoverPitch);hoverPitch=pitch;refresh(hoverPitch);
    }
    const int hit = hitNote(e.position);
    const bool switcher=e.mods.isCommandDown() && e.mods.isAltDown() && !e.mods.isShiftDown();
    const auto ghost=(switcher || (ghosts && hit<0)) ? ghostAt(e.position) : GhostHit{};
    if (ghost!=ghostHover) { ghostHover=ghost; repaint(); }
    if (const auto handle=handleAt(e.position,e.mods); handle!=none) {
        setMouseCursor(handle==move?MouseCursor::DraggingHandCursor:MouseCursor::LeftRightResizeCursor);
        return;
    }
    if (std::abs(e.y - laneBottom()) <= 3)
        setMouseCursor(MouseCursor::UpDownResizeCursor);
    else if (e.x < keyWidth || e.y < rulerHeight)
        setMouseCursor(MouseCursor::PointingHandCursor);
    else if (e.y >= laneBottom() && lane->key >= 0)
        setMouseCursor(lane->held >= 0 ? MouseCursor::DraggingHandCursor : MouseCursor::CrosshairCursor);
    else if (e.y >= laneBottom())
        setMouseCursor(MouseCursor::UpDownResizeCursor);
    else if (gridAction(e.mods)==MouseAction::pan)
        setMouseCursor(MouseCursor::DraggingHandCursor);
    else if (gridAction(e.mods)==MouseAction::menu)
        setMouseCursor(MouseCursor::PointingHandCursor);
    else if (gridAction(e.mods)!=MouseAction::tool)
        setMouseCursor(MouseCursor::CrosshairCursor);
    else if (switcher && ghost.track>=0)
        setMouseCursor(MouseCursor::PointingHandCursor);
    else if (e.mods.isShiftDown() || (tool==Select&&!e.mods.isCommandDown()) || tool == Slice || tool == Erase || tool == Brush)
        setMouseCursor(MouseCursor::CrosshairCursor);
    else if (hit >= 0) {
        const auto& note = layers.flat.notes[(size_t)hit];
        if (e.mods.isCommandDown())
            setMouseCursor(MouseCursor::CopyingCursor);
        else
            setMouseCursor(edgeAt(note, e.position.x) == move ? MouseCursor::DraggingHandCursor
                                                              : MouseCursor::LeftRightResizeCursor);
    } else
        setMouseCursor(tool == Draw || tool == Smart ? MouseCursor::CrosshairCursor : MouseCursor::NormalCursor);
}

void PianoRoll::mouseExit(const MouseEvent&) {
    if (mode != controlEdit) lane->hovering = false;
    ghostHover={};
    hoverPitch = -1;
    repaint();
}

void PianoRoll::mouseWheelMove(const MouseEvent& e, const MouseWheelDetails& wheel) {
    if (mode != none || (wheel.deltaX == 0 && wheel.deltaY == 0)) return;
    if(!std::isfinite(wheel.deltaX)||!std::isfinite(wheel.deltaY))return;
    if (e.mods.isCommandDown()) {
        if(wheel.isInertial)return;
        noteScroll.reset();horizontalSign27=0;
        if (wheel.deltaY != 0) zoomAt(std::exp(jlimit(-2.f,2.f,wheel.deltaY) * 1.1), jmax((float)keyWidth, e.position.x));
        return;
    }
    const bool horizontal=std::abs(wheel.deltaX)>std::abs(wheel.deltaY);
    const double now=e.eventTime.toMilliseconds();
    if (e.mods.isShiftDown() || horizontal) {
        const auto distance=horizontal?wheel.deltaX:wheel.deltaY;
        const int sign=distance>0?1:-1;
        if(wheel.isInertial&&(sign!=horizontalSign27||now<horizontalTime27||now-horizontalTime27>250))return;
        noteScroll.reset();horizontalSign27=sign;horizontalTime27=now;
        const double next=jlimit(0.,jmax(0.,studio.clip()?studio.clip()->length-visibleBeats():0.),
                                 offset-jlimit(-8.f,8.f,distance)*480/beatWidth);
        if(offset==next)return;
        if(studio.audio.isPlaying() && !studio.exporting)follow=false;
        offset=next;
    } else {
        if(!wheel.isInertial)horizontalSign27=0;
        const int first=noteScroll.move(127-topPitch,128-pitchRows(),wheel.deltaY,wheel.isSmooth,wheel.isInertial,now);
        if(topPitch==127-first)return;
        topPitch=127-first;
    }
    clampView();
}

void PianoRoll::repaintPlayhead(double oldBeat, double newBeat) {
    auto* clip = studio.clip();
    if (!isShowing() || !clip) return;
    const auto relative = newBeat - clip->start;
    if (follow && mode == none && !timeline.isMouseButtonDown() && !studio.exporting &&
        studio.audio.isPlaying() && relative >= 0 && relative < clip->length) {
        const auto visible=visibleBeats();
        const auto next=followOffset(relative,visible,clip->length);
        if(next!=offset){
            offset=next;
            timeline.setCurrentRange(offset,visible,dontSendNotification);
            repaint(keyWidth,0,getWidth()-keyWidth,getHeight()-barHeight);
            return;
        }
    }
    for (double beat : {oldBeat, newBeat}) {
        const auto x = keyWidth + roundToInt((beat - clip->start - offset) * beatWidth);
        repaint(x - 6, 0, 13, getHeight());
    }
}

void PianoRoll::selectAll() {
    syncLayers();
    selection.clear();
    for (int i = 0; i < (int)layers.flat.notes.size(); ++i) selection.insert(i);
    repaint();
}

// Operations that depend on neighbouring notes run independently on each
// instrument. They are still applied in a single undoable transaction.
void PianoRoll::transformRows(const std::function<void(Clip&,edit::Selection&)>& apply) {
    syncLayers();
    if (!studio.clip() || selection.empty() || mode != none) return;
    std::vector<edit::Selection> keys(layers.rows.size());
    for (auto i : selection) {
        if (!isPositiveAndBelow(i,(int)layers.owners.size())) continue;
        const int row=layers.owners[i];
        const auto base=std::lower_bound(layers.owners.begin(),layers.owners.end(),row)-layers.owners.begin();
        keys[(size_t)row].insert(i-(int)base);
    }
    Clip edited;
    std::vector<int> owners;
    edit::Selection picked;
    for(int row=0;row<(int)layers.rows.size();++row) {
        const auto& source=layers.rows[row];
        const auto& part=studio.project.tracks[source.track].clips[source.part];
        Clip local;
        local.notes=part.notes;local.length=part.length;local.start=part.start;
        if (!keys[row].empty()) apply(local,keys[row]);
        for(int index : keys[row]) picked.insert((int)edited.notes.size()+index);
        edited.notes.insert(edited.notes.end(),local.notes.begin(),local.notes.end());
        owners.insert(owners.end(),local.notes.size(),row);
    }
    commitEdit(std::move(edited),std::move(picked),std::move(owners));
}

void PianoRoll::removeSelected() {
    transformRows([](Clip& part,edit::Selection& notes) {
        int index=0;
        std::erase_if(part.notes,[&](const Note&){return notes.contains(index++);});
        notes.clear();
    });
}

void PianoRoll::duplicateSelected() {
    syncLayers();
    const auto& c=layers.flat;
    if (!studio.clip() || selection.empty()) return;
    double start = c.length, end = 0;
    std::vector<String> ids;
    for (const auto i : selection) {
        if (!isPositiveAndBelow(i, (int)c.notes.size())) continue;
        const auto& n = c.notes[(size_t)i];
        start = jmin(start, n.start);
        end = jmax(end, n.start + n.length);
        ids.push_back(layers.rows[layers.owners[i]].id);
    }
    const double width = std::ceil((end-start)/studio.snap-epsilon)*studio.snap;
    if (end + width > c.length + epsilon) {
        studio.showStatus(tr("Part is too short. Increase its length in the inspector first."));
        return;
    }
    pasteGroup(start+width,edit::copy(c,selection),ids);
}

void PianoRoll::quantize() {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        Clip edited = layers.flat;
        edit::quantize(edited, selection, studio.snap, strength, swing);
        commitEdit(std::move(edited), selection);
    }
}

void PianoRoll::transpose(int amount) {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        Clip edited = layers.flat;
        edit::move(edited, layers.flat.notes, selection, 0, amount);
        commitEdit(std::move(edited), selection);
    }
}

void PianoRoll::nudge(double delta) {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        Clip edited = layers.flat;
        edit::move(edited, layers.flat.notes, selection, delta, 0);
        commitEdit(std::move(edited), selection);
    }
}

void PianoRoll::copyNotes(bool cut) {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        clipboard = edit::copy(layers.flat, selection);
        clipboardTracks.clear();
        for(int i:selection)
            if (isPositiveAndBelow(i,(int)layers.owners.size())) clipboardTracks.push_back(layers.rows[layers.owners[i]].id);
        // Copying one instrument remains portable to a new track.
        if (!clipboardTracks.empty() && std::all_of(clipboardTracks.begin(),clipboardTracks.end(),
            [&](const auto& id){return id==clipboardTracks.front();})) clipboardTracks.clear();
        if (cut) removeSelected();
    }
}

void PianoRoll::pasteGroup(double position, const std::vector<Note>& source,const std::vector<String>& ids) {
    if (!ids.empty() && source.size()!=ids.size()) return;
    auto owners=layers.owners;
    Clip edited=layers.flat;
    edit::Selection inserted;
    for(size_t i=0;i<source.size();++i) {
        auto n=source[i];
        n.start+=position;
        const auto remaining=edited.length-n.start;
        if(n.start<0||remaining<.999e-7||n.length<=0)continue;
        if(n.length>remaining){
            if(!n.expression.empty()){
                auto tail=n;
                mpe22::divide(n,tail,remaining);
            }
            n.length=remaining;
        }
        int row=0;
        if(!ids.empty()) {
            const auto match=std::find_if(layers.rows.begin(),layers.rows.end(),[&](const auto& r){return r.id==ids[i];});
            if(match==layers.rows.end()){
                studio.showStatus(String::fromUTF8("원래 트랙이 모두 나오는 구간에서 Multi를 켜고 붙여넣으세요."));
                return;
            }
            row=(int)(match-layers.rows.begin());
        }
        owners.push_back(row);inserted.insert((int)edited.notes.size());edited.notes.push_back(n);
    }
    if (!inserted.empty()) commitEdit(std::move(edited),std::move(inserted),std::move(owners));
}

void PianoRoll::pasteNotes() {
    syncLayers();
    if (auto* c = studio.clip(); c && !clipboard.empty()) {
        double position = studio.audio.position() - c->start;
        if (position < 0 || position >= c->length) position = offset;
        if (snapEnabled) position = std::floor((position + epsilon) / studio.snap) * studio.snap;
        pasteGroup(position,clipboard,clipboardTracks);
    }
}

bool PianoRoll::canEditTiming()const{
    return studio.clip()&&mode==none&&!studio.busy()&&!studio.audio.midiRecording()&&!studio.audio.isRecording();
}
void PianoRoll::clearTimingPreview(){
    if(!timingNotes.empty()){timingNotes.clear();repaint();}
}
bool PianoRoll::captureGroove(){
    syncLayers();
    if(!canEditTiming()||selection.empty())return false;
    auto values=edit::extractGroove(layers.flat,selection,studio.snap);
    if(values.used.none())return false;
    groove=values;
    return true;
}
int PianoRoll::previewTiming(const edit::Timing& settings,bool apply,bool show){
    syncLayers();
    clearTimingPreview();
    if(!canEditTiming()||selection.empty())return 0;
    Clip result=layers.flat;
    size_t offset=0;
    int changed=0;
    // Preserve indices for linked clips and multi-edit. A note in another
    // instrument never affects Legato or creates a false Strum cluster.
    auto it=selection.begin();
    for(const auto& row:layers.rows){
        const auto& part=studio.project.tracks[row.track].clips[row.part];
        const auto limit=offset+part.notes.size();
        edit::Selection picked;
        while(it!=selection.end()&&*it<(int)limit){
            if(*it>=(int)offset)picked.insert(*it-(int)offset);
            ++it;
        }
        if(!picked.empty()){
            Clip local;local.length=part.length;local.start=part.start;local.notes=part.notes;
            auto settingsHere=settings;settingsHere.seed+=row.track;
            edit::shapeTiming(local,picked,settingsHere,groove,studio.project);
            for(int i:picked)if(local.notes[i]!=part.notes[i]){
                const auto& note=local.notes[i];
                result.notes[offset+i]=note;
                if(!apply&&show)timingNotes.push_back(note);
                ++changed;
            }
        }
        offset=limit;
    }
    if(apply&&changed)commitEdit(std::move(result),selection);
    else if(show)repaint();
    return changed;
}

void PianoRoll::legato() {
    transformRows([](Clip& part, edit::Selection& selected){edit::legato(part,selected);});
}

void PianoRoll::humanize() {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        Clip edited = layers.flat;
        edit::humanize(edited, selection, .025, .06f, Random::getSystemRandom().nextInt());
        commitEdit(std::move(edited), selection);
    }
}

void PianoRoll::scaleNotes() {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        Clip edited = layers.flat;
        std::vector<std::bitset<128>> skip(layers.rows.size());
        for(size_t row=0;row<layers.rows.size();++row){
            const auto& t=studio.project.tracks[layers.rows[row].track];
            if(isKit(&t))skip[row].set();
            else if(isSampleLibrary(t.instrument))for(const auto& [k,name]:sampleSwitchMap(t.instrument,t.samplePatch))
                if(isPositiveAndBelow(k,128))skip[row].set(k);
        }
        for(int i:selection)if(isPositiveAndBelow(i,(int)edited.notes.size())){
            auto& n=edited.notes[(size_t)i];
            n.pitch=edit::snapPitch(n.pitch,scaleRoot,scaleType,skip[layers.owners[i]]);
        }
        commitEdit(std::move(edited), selection);
    }
}

void PianoRoll::scaleSelected(double factor, bool useVelocity) {
    syncLayers();
    if (!studio.clip() || selection.empty() || mode!=none) return;
    auto edited=layers.flat;
    edit::scaleSelection(edited,selection,factor,useVelocity);
    commitEdit(std::move(edited),selection);
}
void PianoRoll::chord(int type) {
    syncLayers();
    if (auto* c = studio.clip() ? &layers.flat : nullptr) {
        Clip edited = *c;
        const double at = jlimit(0., jmax(0., c->length - studio.snap), studio.audio.position() - c->start);
        int root = 60 + scaleRoot;
        if (!selection.empty() && *selection.begin() < (int)c->notes.size())
            root = c->notes[(size_t)*selection.begin()].pitch;
        const int steps[4][4] = {{0, 4, 7, -1}, {0, 3, 7, -1}, {0, 4, 7, 11}, {0, 3, 7, 10}};
        std::set<int> inserted;
        for (int step : steps[jlimit(0, 3, type)])
            if (step >= 0) {
                inserted.insert((int)edited.notes.size());
                edited.notes.push_back({at, jmin(1., c->length - at), jmin(127, root + step), .75f});
            }
        auto owners=layers.owners;
        owners.resize(edited.notes.size(),0);
        commitEdit(std::move(edited), std::move(inserted),std::move(owners));
    }
}

void PianoRoll::setNoteValue(int field, double value) {
    syncLayers();
    auto* c = studio.clip() ? &layers.flat : nullptr;
    if (!c || selection.empty() || !std::isfinite(value) ||
        !isPositiveAndBelow(*selection.begin(), (int)c->notes.size()))
        return;
    const auto& ref = c->notes[(size_t)*selection.begin()];
    Clip edited = *c;
    switch (field) {
    case 0:
        edit::move(edited, c->notes, selection, value - ref.start, 0);
        break;
    case 1:
        edit::resize(edited, c->notes, selection, value - ref.length);
        break;
    case 2:
        edit::move(edited, c->notes, selection, 0, roundToInt(jlimit(0., 127., value)) - ref.pitch);
        break;
    case 3:
        for (int i : selection)
            if (isPositiveAndBelow(i, (int)edited.notes.size()))
                edited.notes[(size_t)i].velocity = (float)jlimit(1., 127., value) / 127;
        break;
    case 4:
        for (int i : selection)
            if (isPositiveAndBelow(i, (int)edited.notes.size()) && supportsPan(i))
                edited.notes[(size_t)i].pan = (float)jlimit(-100., 100., value) / 100;
        break;
    default:
        return;
    }
    commitEdit(std::move(edited), selection);
}

void PianoRoll::splitSelected(double relativeBeat) {
    transformRows([&](Clip& part,edit::Selection& selected){edit::splitNotes(part,selected,relativeBeat);});
}

void PianoRoll::glueSelected() {
    transformRows([](Clip& part,edit::Selection& selected){edit::glueNotes(part,selected);});
}

void PianoRoll::trimSelected() {
    transformRows([](Clip& part,edit::Selection& selected){edit::trimOverlaps(part,selected);});
}

void PianoRoll::adjustVelocity(int amount) {
    syncLayers();
    if (studio.clip() && !selection.empty()) {
        Clip edited = layers.flat;
        for (int i : selection) {
            if (!isPositiveAndBelow(i, (int)edited.notes.size())) continue;
            auto& n = edited.notes[(size_t)i];
            n.velocity = jlimit(1, 127, roundToInt(n.velocity * 127) + amount) / 127.f;
        }
        commitEdit(std::move(edited), selection);
    }
}

bool PianoRoll::keyPressed(const KeyPress& key) {
    if (dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent())) return false;
    const ScopeGuard update{[safe=Component::SafePointer<PianoRoll>(this)] {
        if (safe && safe->mode==none && safe->gestureFinished) safe->gestureFinished();
    }};
    auto mods = key.getModifiers();
    int code = key.getKeyCode();
    if(!mods.isAnyModifierKeyDown()&&code=='M'){
        // An empty note selection is not a request to mute the full track.
        if(!selection.empty())muteSelection();
        else studio.showStatus(String::fromUTF8("Mute할 음표를 먼저 선택하세요."));
        return true;
    }
    if(mods.getRawFlags()==ModifierKeys::shiftModifier&&code=='E'&&openEvents22){
        if(canEditTiming())openEvents22(false);
        return true;
    }
    if(mods.getRawFlags()==ModifierKeys::shiftModifier&&(code=='T'||code=='B')&&openNoteTools){
        if(canEditTiming())openNoteTools(code=='B');
        return true;
    }
    if (mods.getRawFlags()==ModifierKeys::commandModifier && code=='F' && openNoteFilter) {
        if (canEditTiming()) openNoteFilter();
        return true;
    }
    if (mods.isCommandDown() && !mods.isAltDown() && (code=='Z' || code=='Y')) {
        historyStep(code=='Y'||mods.isShiftDown());
        return true;
    }
    if (code == KeyPress::escapeKey) {
        if (mode != none) {
            abortGesture();
        } else if (timingPanel&&timingPanel(true)) {
            return true;
        } else if (lane->hasRange()) {
            lane->range={};
            lane->redraw();
        } else if (!selection.empty())
            clearSelection();
        else if (auto* window = findParentComponentOfClass<DocumentWindow>())
            window->closeButtonPressed();
        return true;
    }
    if (mode != none || studio.busy()) return true;
    syncLayers();
    if (code==KeyPress::returnKey && !mods.isAltDown() && !mods.isCtrlDown() && !mods.isCommandDown() && lane->hasRange()) {
        lane->editSelection(mods.isShiftDown() ? LaneEdit::offset : LaneEdit::set);
        return true;
    }
    const bool rangeKey=code==KeyPress::deleteKey || code==KeyPress::backspaceKey ||
                        code==KeyPress::upKey || code==KeyPress::downKey ||
                        code==KeyPress::leftKey || code==KeyPress::rightKey;
    if (rangeKey && lane->hasRange() && !mods.isAltDown() && !mods.isCommandDown()) {
        const int delta=mods.isShiftDown()?8:1;
        if (code==KeyPress::deleteKey || code==KeyPress::backspaceKey) lane->transform(0,0,true);
        else if (code==KeyPress::upKey || code==KeyPress::downKey)
            lane->transform(0,(code==KeyPress::upKey?1:-1)*delta,false);
        else if (code==KeyPress::leftKey || code==KeyPress::rightKey)
            lane->transform((code==KeyPress::leftKey?-1:1)*(mods.isShiftDown()?tick:studio.snap),0,false);
        return true;
    }
    if (mods.isCommandDown() && mods.isShiftDown() && !mods.isAltDown() && code=='A' && lane->key>=0) {
        lane->selectLane();
        return true;
    }
    if (mods.isCommandDown() && !mods.isAltDown()) {
        switch (code) {
        case 'A':
            lane->range={};
            selectAll();
            return true;
        case 'D':
            duplicateSelected();
            return true;
        case 'C':
            copyNotes();
            return true;
        case 'X':
            copyNotes(true);
            return true;
        case 'V':
            pasteNotes();
            return true;
        }
    }
    if (mods.isAltDown() && !mods.isCommandDown() && !mods.isCtrlDown() &&
        (code==KeyPress::leftKey || code==KeyPress::rightKey)) {
        const bool next=code==KeyPress::rightKey;
        if (mods.isShiftDown()) selectNotes(next ? PianoPick::extendRight : PianoPick::extendLeft);
        else selectNotes(next ? PianoPick::next : PianoPick::previous);
        return true;
    }
    if (mods.isCommandDown() || mods.isAltDown() || mods.isCtrlDown()) return studio.keyPressed(key);
    if (code==KeyPress::pageUpKey || code==KeyPress::pageDownKey) {
        cyclePart(code==KeyPress::pageUpKey?-1:1);
        return true;
    }
    if (code == KeyPress::spaceKey) {
        playPart();
        return true;
    }
    if (code == KeyPress::homeKey) {
        if (mods.isShiftDown()) jumpToEdit();
        else seekStart();
        return true;
    }
    if (code == KeyPress::backspaceKey || code == KeyPress::deleteKey) {
        removeSelected();
        return true;
    }
    if (code == KeyPress::upKey || code == KeyPress::downKey) {
        transpose((code == KeyPress::upKey ? 1 : -1) * (mods.isShiftDown() ? 12 : 1));
        return true;
    }
    if (code == KeyPress::leftKey || code == KeyPress::rightKey) {
        nudge((code == KeyPress::leftKey ? -1 : 1) * (mods.isShiftDown() ? 1. / 96 : studio.snap));
        return true;
    }
    switch (code) {
    case 'I':
        selectNotes(PianoPick::invert);
        return true;
    case 'H':
        selectNotes(mods.isShiftDown() ? PianoPick::pitchClass : PianoPick::pitch);
        return true;
    case 'Z':
        selectNotes(mods.isShiftDown() ? PianoPick::fitPart : PianoPick::fitSelection);
        return true;
    case 'N':
        setControllerLane(lane->key==notePanLane ? velocityLane : notePanLane);
        break;
    case 'T':
        setMulti(!multi);
        break;
    case 'V':
        if (mods.isShiftDown() && velocityPanel) { velocityPanel(); return true; }
        setControllerLane(lane->key == velocityLane ? lane->previousLane : velocityLane);
        break;
    case 'Q':
        if(mods.isShiftDown()&&timingPanel)timingPanel(false);
        else quantize();
        break;
    case 'G':
        if (mods.isShiftDown())
            glueSelected();
        else
            ghosts = !ghosts;
        break;
    case 'B':
        snapEnabled = !snapEnabled;
        break;
    case 'F':
        follow = !follow;
        break;
    case 'J':
        trimSelected();
        break;
    case '0':
        tool = Smart;
        break;
    case '1':
        tool = Select;
        break;
    case '2':
        tool = Draw;
        break;
    case '3':
        tool = Erase;
        break;
    case '4':
        tool = Slice;
        break;
    case '5':
        tool = Brush;
        break;
    default:
        return studio.keyPressed(key);
    }
    repaint();
    return true;
}
} // namespace hw
