#include "PixelIcons.h"
#include "InstrumentLabel.h"
#include "LoopTake11.h"
#include "Studio.h"
#include "PlaylistEdits.h"
#include "SongSections.h"
#include "Editors.h"
#include "SampleLibrary.h"
namespace hw {
using namespace juce;
namespace {
using studio_ui::bg; using studio_ui::panel; using studio_ui::line;
using studio_ui::ink; using studio_ui::muted; using studio_ui::accent;
void text(Graphics& g,const String& s,Rectangle<int> r,float size,Colour colour=ink,Justification j=Justification::centredLeft,bool bold=false) {
    g.setColour(colour); g.setFont(FontOptions(jmax(13.f,size),bold?Font::bold:Font::plain)); g.drawText(displayText(s),r,j,true);
}
// Keep the grid quieter than the editable regions. These tones only affect
// the Playlist, so existing project colours and plug-in themes are unchanged.
const Colour canvas{0xff262532},header{0xff302e3c},divider{0xff4a465a},
             secondary{0xffbbb7cf},rowFocus{0xff434157},toggle{0xff413e51};
void headerItem(Graphics& g,Rectangle<int> area,const String& caption,Colour c,bool on){
    g.setColour(on?rowFocus:header.interpolatedWith(toggle,.36f));
    g.fillRoundedRectangle(area.toFloat(),3.f);
    text(g,caption,area.withTrimmedLeft(4).withTrimmedRight(18),13,c,Justification::centred);
    g.setColour(c);pixel::centred(g,pixel::down,area.getRight()-12.f,(float)area.getCentreY());
}
Colour clipBody(Graphics& g,Rectangle<float> r,Colour tone,bool active,bool quiet,bool over){
    const auto tint=quiet?tone.interpolatedWith(canvas,.55f):tone;
    const auto fill=canvas.interpolatedWith(tint,active?.36f:over?.29f:.19f);
    g.setColour(fill);g.fillRoundedRectangle(r,2);
    g.setColour(tint);g.fillRect(r.withHeight(3));
    if(over&&!active){
        g.setColour(tint.withAlpha(.72f));g.drawRoundedRectangle(r.reduced(.5f),2.f,1.f);
    }
    if(active){
        g.setColour(tone);g.drawRoundedRectangle(r.reduced(.5f),2.f,1.f);
        if(r.getWidth()>=20){
            g.fillRect(r.getX()+2,r.getCentreY()-6,2.f,12.f);g.fillRect(r.getRight()-4,r.getCentreY()-6,2.f,12.f);
        }
    }
    return active?ink:(quiet?secondary.withAlpha(.8f):tone.interpolatedWith(ink,.47f));
}
}
namespace {
String ko(const char* s){ return String::fromUTF8(s); }
String explain(PlaylistBatch::Problem reason){
    using P=PlaylistBatch::Problem;
    switch(reason){
        case P::none:return {};
        case P::outside:return ko("트랙 또는 재생 시간 범위를 벗어났습니다.");
        case P::type:return ko("오디오는 Audio 트랙에, MIDI는 악기 트랙에 놓을 수 있습니다.");
        case P::capacity:return ko("파트 또는 MIDI 이벤트 개수 한도에 도달했습니다.");
        case P::source:return ko("오디오 원본 범위를 벗어나 길이를 바꿀 수 없습니다.");
        case P::collision:return ko("파트가 겹칩니다. Shift를 누른 채 끌거나 Shift와 함께 붙여넣으세요.");
        case P::protectedNotes:return ko("음표와 MIDI 이벤트를 유지할 수 있는 위치까지만 줄일 수 있습니다.");
    }
    return {};
}
bool isMuted(const Project& p,patterns::Part key){
    auto [ti,i]=key;
    const auto& t=p.tracks[ti];
    return i>=0?t.clips[i].muted:t.audioClips[-2-i].muted;
}
bool recording(Studio& s) { return s.audio.isRecording()||s.audio.midiRecording(); }
bool editable(Studio& s) {
    if(s.busy())return false;
    if(!recording(s))return true;
    s.showStatus(ko("녹음을 마친 뒤 파트와 트랙을 편집하세요."));return false;
}
void autoExtendLoop(Project& p,double originalEnd,double newEnd) {
    if(p.loopStart==0&&p.loopEnd>=originalEnd-1.e-7)
        p.loopEnd=jmin(65536.,jmax(p.loopEnd,newEnd));
}
}
#include "PlaylistActions.h"
enum class PartPick { sameTrack=50,linked,inside,invert,fit,song,touch,start,enclosed,search };
namespace {
using Pick=PartPick;
using PartSet=patterns::Parts;

edit::Marquee selectionOperation(ModifierKeys m){
    if(!m.isShiftDown())return edit::Marquee::replace;
    if(m.isAltDown())return edit::Marquee::subtract;
    return m.isCommandDown()?edit::Marquee::toggle:edit::Marquee::add;
}
bool partMatches(double from,double to,Range<double> span,edit::Inclusion how){
    if(span.isEmpty()||!sections::before(from,span.getEnd()))return false;
    if(how==edit::Inclusion::touch)return sections::before(span.getStart(),to);
    if(sections::before(from,span.getStart()))return false;
    return how==edit::Inclusion::start||!sections::before(span.getEnd(),to);
}
void pickOne(PartSet& picked,patterns::Part key,edit::Marquee action){
    if(action==edit::Marquee::subtract||(action==edit::Marquee::toggle&&picked.contains(key)))
        picked.erase(key);
    else picked.insert(key);
}
// A negative secondary index denotes an audio clip. MIDI link IDs are scoped
// to a track, even after a track has been copied or exported.
PartSet matchingParts(const Project& p,const std::vector<int>& rows,const PartSet& base,
                      const std::set<String>& headers,int current,Pick pick,
                      Range<double> span,edit::Inclusion how){
    std::set<int> tracks;
    std::set<std::pair<int,String>> links;
    for(auto k:base)if(patterns::valid(p,k)){
        tracks.insert(k.first);
        if(pick==Pick::linked&&k.second>=0){
            const auto& id=p.tracks[k.first].clips[k.second].patternId;
            if(id.isNotEmpty())links.emplace(k.first,id);
        }
    }
    if(tracks.empty())tracks.insert(current);
    PartSet result;
    for(int ti:rows){
        if(!isPositiveAndBelow(ti,(int)p.tracks.size()))continue;
        const auto& t=p.tracks[ti];
        if(pick==Pick::sameTrack&&!(headers.empty()?tracks.contains(ti):headers.contains(t.id)))continue;
        auto maybeAdd=[&](int i){
            const patterns::Part key{ti,i};
            if(pick==Pick::invert&&base.contains(key))return;
            if(pick==Pick::linked&&(i<0||!links.contains({ti,t.clips[i].patternId})))return;
            if(pick==Pick::inside){
                const double a=patterns::start(p,key);
                if(!partMatches(a,a+patterns::length(p,key),span,how))return;
            }
            result.emplace(key);
        };
        for(int i=0;i<(int)t.clips.size();++i)maybeAdd(i);
        for(int i=0;i<(int)t.audioClips.size();++i)maybeAdd(-2-i);
    }
    return result;
}

struct PlaylistFit {double offset,width;};
PlaylistFit fitBeats(Range<double> span,double pixels){
    pixels=jmax(1.,pixels);
    const auto extent=jmin(65536.,jmax(.01,span.getLength()*1.08));
    const auto width=jmin(240.,pixels/extent);
    const auto visible=pixels/width;
    return {jlimit(0.,jmax(0.,65536.-visible),(span.getStart()+span.getEnd()-visible)*.5),width};
}

int draggedHeight(int startHeight,int fromTop,float deltaY){
    // All rows share one height. Dragging the third divider by 12 pixels
    // therefore increases each of the three rows above it by four pixels.
    return jlimit(36,100,startHeight+roundToInt(deltaY/jmax(1,fromTop)));
}
int scrollDirection(float at,float start,float lo,float hi){
    // When a gesture starts next to an edge, require travel towards it.
    // A horizontal trim on the top row must never pull the list upwards.
    if(at<lo+9&&at<start-3)return -1;
    if(at>hi-9&&at>start+3)return 1;
    return 0;
}
const PlaylistBatch::Item& previewAnchor(const PlaylistBatch& batch,patterns::Part key){
    auto it=std::find_if(batch.items.begin(),batch.items.end(),[key](const auto& item){return item.source==key;});
    return it==batch.items.end()?batch.items.front():*it;
}
}

Arrangement::Part Arrangement::currentPart()const{
    if(studio.clip())return {studio.selectedTrack,studio.selectedClip};
    if(studio.audioClip())return {studio.selectedTrack,-2-studio.selectedAudio};
    return {-1,-1};
}
void Arrangement::settleParts(Part preferred,bool keepRows){
    const int initial=firstTrack;
    if(parts.empty()){
        studio.selectedClip=studio.selectedAudio=-1;
        studio.piano.clearSelection();studio.refreshInspector();
    }else{
        focusPart(parts.contains(preferred)?preferred:*parts.begin());
    }
    if(keepRows&&initial!=firstTrack){firstTrack=initial;trackScroll.reset();resized();}
    repaint();
}
void Arrangement::fitPlaylist(bool wholeSong){
    const auto& project=studio.project;
    auto range=timeSelection;
    if(wholeSong){
        double end=project.endBeat();
        for(auto& m:project.markers)end=jmax(end,m.beat);
        range={0,end};
    }else if(range.isEmpty()){
        refreshSelection();
        if(parts.empty()){studio.showStatus(ko("파트나 눈금 구간을 먼저 선택하세요."));return;}
        double lo=65536,hi=0;
        int first=(int)rows.size(),last=-1;
        for(auto k:parts){
            const auto at=patterns::start(project,k);
            lo=jmin(lo,at);hi=jmax(hi,at+patterns::length(project,k));
            const int row=rowIndex(k.first);
            if(row<(int)rows.size()){first=jmin(first,row);last=jmax(last,row);}
        }
        range={lo,hi};
        if(last>=first)firstTrack=first-jmax(0,(visibleRows()-(last-first+1))/2);
    }
    const auto fit=fitBeats(range,getWidth()-labelWidth-15.);
    beatWidth=fit.width;offset=fit.offset;
    trackScroll.reset();resized();repaint();
}
PopupMenu Arrangement::selectionItems()const{
    PopupMenu menu,types;
    const bool ready=!recording(studio);
    const auto hasLink=[&](Part k){
        return k.second>=0&&patterns::valid(studio.project,k)&&
               studio.project.tracks[k.first].clips[k.second].patternId.isNotEmpty();
    };
    const bool linked=parts.empty()?hasLink(currentPart()):std::any_of(parts.begin(),parts.end(),hasLink);
    types.addItem((int)Pick::touch,ko("닿기   ·   일부만 걸쳐도 선택"),true,inclusion==edit::Inclusion::touch);
    types.addItem((int)Pick::start,ko("시작점   ·   시작이 안에 있는 파트"),true,inclusion==edit::Inclusion::start);
    types.addItem((int)Pick::enclosed,ko("포함   ·   끝까지 들어온 파트"),true,inclusion==edit::Inclusion::enclosed);
    menu.addSubMenu(ko("드래그 기준"),types);
    menu.addItem((int)Pick::sameTrack,ko("같은 트랙의 파트    H"),ready&&studio.track());
    menu.addItem((int)Pick::linked,ko("연결된 파트    Shift+H"),ready&&linked);
    menu.addItem((int)Pick::inside,ko("구간 안의 파트 선택    Cmd/Ctrl+Shift+A"),ready&&!timeSelection.isEmpty());
    menu.addItem((int)Pick::invert,ko("선택 반전    I"),ready);
    menu.addSeparator();
    menu.addItem((int)Pick::fit,ko("선택에 맞춤    Z"),!timeSelection.isEmpty()||!parts.empty()||currentPart().first>=0);
    menu.addItem((int)Pick::song,ko("곡 전체에 맞춤    Shift+Z"));
    menu.addSeparator();
    menu.addItem((int)Pick::search,ko("프로젝트 검색    Cmd/Ctrl+F"));
    return menu;
}
void Arrangement::partMenu(){
    selectionItems().showMenuAsync(PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(Rectangle<int>(78,4,66,22))),
        [safe=Component::SafePointer<Arrangement>(this),rev=studio.revision()](int id){
            if(!safe||!id||safe->studio.revision()!=rev)return;
            safe->selectParts((Pick)id);
        });
}
void Arrangement::selectParts(PartPick pick){
    if(studio.busy()||gesture!=Drag::none)return;
    if(pick==Pick::search){studio.openProjectSearch();return;}
    if(pick==Pick::fit||pick==Pick::song){fitPlaylist(pick==Pick::song);return;}
    if(pick==Pick::touch||pick==Pick::start||pick==Pick::enclosed){
        inclusion=pick==Pick::touch?edit::Inclusion::touch:pick==Pick::start?edit::Inclusion::start:edit::Inclusion::enclosed;
        studio.showStatus(ko(pick==Pick::touch?"드래그 기준 · 닿기":pick==Pick::start?"드래그 기준 · 시작점":"드래그 기준 · 포함"));
        repaint();return;
    }
    if(recording(studio)||(pick==Pick::inside&&timeSelection.isEmpty()))return;
    const auto previous=currentPart();
    refreshSelection();
    auto result=matchingParts(studio.project,rows,parts,selectedHeaders,studio.selectedTrack,pick,timeSelection,inclusion);
    if(result.empty()&&pick==Pick::linked){studio.showStatus(ko("연결된 MIDI 파트를 먼저 선택하세요."));return;}
    selectedHeaders.clear();headerAnchor.clear();timeSelection={};
    parts=std::move(result);
    settleParts(previous);
    studio.showStatus(parts.empty()?ko("선택한 파트 없음"):ko("파트 ")+String((int)parts.size())+ko("개 선택"));
}
void Arrangement::dragSelection(){
    const Point<float> anchor{down.x+(float)((downBeat-offset)*beatWidth),down.y+(downRow-firstTrack)*rowHeight};
    selectionRect=Rectangle<float>(anchor,pointer).expanded(.5f);
    if(marquee==edit::Marquee::replace)marqueeParts.clear();
    else marqueeParts=baseParts;
    // Test real part boundaries, independent of minimum display width and
    // clipped edges. Scroll the anchor in song space across offscreen rows.
    const auto first=downBeat+(down.x-labelWidth)/beatWidth,last=beatAt(pointer.x);
    const double lo=jmin(first,last);
    const Range<double> span{lo,jmax(lo+1.e-6,jmax(first,last))};
    const auto& p=studio.project;
    for(int row=0;row<(int)rows.size();++row){
        const float y=rulerHeight+(row-firstTrack)*rowHeight+4;
        if(selectionRect.getY()>=y+rowHeight-8||selectionRect.getBottom()<=y)continue;
        const int ti=rows[row];
        const auto& t=p.tracks[ti];
        auto add=[&](int i){
            Part key{ti,i};
            const double a=patterns::start(p,key);
            if(partMatches(a,a+patterns::length(p,key),span,inclusion))pickOne(marqueeParts,key,marquee);
        };
        for(int i=0;i<(int)t.clips.size();++i)add(i);
        for(int i=0;i<(int)t.audioClips.size();++i)add(-2-i);
    }
}
// Arrangement ---------------------------------------------------------------
Arrangement::Arrangement(Studio& s):studio(s) {
    setWantsKeyboardFocus(true);
    addAndMakeVisible(addTrackButton);
    addTrackButton.onClick=[this]{studio.addTrack();};
    addAndMakeVisible(trackBar);
    addAndMakeVisible(timeline);timeline.setAutoHide(false);
    timeline.setTitle("Playlist");timeline.addListener(this);
    trackBar.setTitle(String::fromUTF8("트랙 스크롤"));
    trackBar.setSingleStepSize(1);trackBar.addListener(this);
}
void Arrangement::resized() {
    rows=sections::visibleTracks(studio.project);
    const int bounded=jlimit(0,jmax(0,(int)rows.size()-visibleRows()),firstTrack);
    if(bounded!=firstTrack){firstTrack=bounded;trackScroll.reset();}
    trackBar.setBounds(getWidth()-14,rulerHeight,14,rowsBottom()-rulerHeight);
    trackBar.setRangeLimits(0,jmax(visibleRows(),(int)rows.size()),dontSendNotification);
    trackBar.setCurrentRange(firstTrack,visibleRows(),dontSendNotification);
    timeline.setBounds(labelWidth,getHeight()-14,jmax(0,getWidth()-labelWidth-15),14);
    const double visible=jlimit(1.,65536.,(getWidth()-labelWidth-15)/beatWidth);
    songEnd=studio.project.endBeat();
    const double limit=jmin(65536.,jmax(songEnd+32.,visible*2,offset+visible));
    offset=jlimit(0.,jmax(0.,limit-visible),offset);
    timeline.setRangeLimits(0,limit,dontSendNotification);
    timeline.setCurrentRange(offset,visible,dontSendNotification);
    const int count=jmin(visibleRows(),(int)rows.size()-firstTrack);
    addTrackButton.setBounds(10,rulerHeight+count*rowHeight+5,labelWidth-20,26);
    addTrackButton.setVisible(addTrackButton.getBottom()<=getHeight());
    addTrackButton.setEnabled(studio.project.tracks.size()<limits21::tracks);
}
void Arrangement::scrollBarMoved(ScrollBar* which,double start){
    if(!std::isfinite(start)||gesture!=Drag::none)return;
    horizontalSign=0;trackScroll.reset();
    if(which==&timeline){if(offset!=start)manualScroll();offset=start;repaint();return;}
    firstTrack=roundToInt(start);resized();repaint();
}
int Arrangement::trackAt(float y) const {
    if(!std::isfinite(y)||y<rulerHeight||y>=rowsBottom())return -1;
    const int i=(int)((y-rulerHeight)/rowHeight)+firstTrack;
    return isPositiveAndBelow(i,(int)rows.size())?rows[i]:-1;
}
double Arrangement::beatAt(float x) const { return (x-labelWidth)/beatWidth+offset; }
Rectangle<float> Arrangement::clipRect(int ti,const Clip& c) const {
    return {(float)(labelWidth+(c.start-offset)*beatWidth),(float)(rulerHeight+(rowIndex(ti)-firstTrack)*rowHeight+4),jmax(3.f,(float)(c.length*beatWidth-2)),(float)rowHeight-8};
}
void Arrangement::paint(Graphics& g) {
    g.fillAll(canvas); const auto& p=studio.project;const auto dirtyArea=g.getClipBounds();
    g.setColour(header); g.fillRect(0,0,getWidth(),rulerHeight); g.fillRect(0,rulerHeight,labelWidth,getHeight()-rulerHeight);
    const bool selecting=gesture==Drag::marquee;
    const bool hasRange=!selecting&&!timeSelection.isEmpty();
    const auto& picked=selecting?marqueeParts:parts;
    if(g.clipRegionIntersects({0,0,labelWidth,rulerHeight})){
        const bool choosing=selecting||!picked.empty();
        headerItem(g,{5,4,70,22},ko("트랙 ")+String((int)p.tracks.size()),secondary,false);
        const auto count=String((int)picked.size())+ko("개");
        headerItem(g,{78,4,66,22},choosing?count:ko("파트"),choosing?accent:ink,choosing);
        const auto beats=String(timeSelection.getLength(),3).trimCharactersAtEnd("0").trimCharactersAtEnd(".");
        headerItem(g,{148,4,66,22},hasRange&&beats.length()<7?beats+" b":ko("구간"),hasRange?studio_ui::warning:ink,hasRange);
    }
    std::array<bool,2> solo{};
    for(auto& t:p.tracks)if(t.solo)solo[t.reference]=true;
    for(int row=firstTrack;row<(int)rows.size()&&row<firstTrack+visibleRows();++row) {int ti=rows[row];
        const int y=rulerHeight+(row-firstTrack)*rowHeight;
        if(y>=dirtyArea.getBottom()||y+rowHeight<=dirtyArea.getY())continue;
        const auto& t=p.tracks[(size_t)ti]; const auto colour=studio_ui::displayTrackColour(t.colour);
        const bool focus=ti==studio.selectedTrack||selectedHeaders.count(t.id);
        if(focus||row%2==1){
            g.setColour(focus?Colour(0xff323342):Colour(0xff2a2937));
            g.fillRect(labelWidth,y,getWidth()-labelWidth,rowHeight);
        }
        if(focus||hover25.first==ti){
            g.setColour(focus?rowFocus:colour.withAlpha(.085f));g.fillRect(0,y,labelWidth,rowHeight);
            if(focus){g.setColour(colour.withAlpha(.12f));g.fillRect(0,y,labelWidth,rowHeight);}
        }
        g.setColour(divider.withAlpha(.69f));g.drawHorizontalLine(y+rowHeight-1,0,(float)getWidth());
        if(dirtyArea.getX()>=labelWidth)continue;
        g.setColour(colour); g.fillRect(0,y,3,rowHeight-1);
        const float peak=jlimit(0.f,1.f,studio.audio.trackLevel(ti));
        if(peak>0){g.setColour(peak>.95f?studio_ui::warning:colour.brighter(.5f));g.fillRect(0.f,y+rowHeight*(1-peak),3.f,rowHeight*peak);}
        // Playhead and peak meter updates do not need to resolve instrument
        // names, folder contents or the header controls on every frame.
        // While the view follows playback, the last pixels before the timeline are redrawn too.
        if(!g.clipRegionIntersects({5,y,labelWidth-12,rowHeight}))continue;
        const auto branch=folders21::collapsed(p,t.folder);
        const bool inFolder=t.folder.isNotEmpty(),collapsed=branch.isNotEmpty();
        const auto stats=folders21::summary(p,branch);
        const auto& displayFolder=collapsed?branch:t.folder;
        const bool hasAutomation=!t.automationClips.empty(),compact=rowHeight<44;
        const int middle=y+rowHeight/2,right=hasAutomation?140:164;
        if(inFolder){
            const float centre=(float)(middle+(compact?0:9));
            g.setColour(colour);
            pixel::centred(g,collapsed?pixel::folderClosed:pixel::folderOpen,19.f,centre);
        }
        for(int i=0;i<2;++i){
            const int enabled=i?stats.soloed:stats.muted;
            const bool active=collapsed?enabled==stats.count:(i?t.solo:t.mute);
            Rectangle<int> area(labelWidth-54+i*25,middle-12,22,24);
            g.setColour(active?(i?studio_ui::trackColour(4):studio_ui::warning):focus?header:toggle);g.fillRoundedRectangle(area.toFloat(),3.f);
            text(g,i?"S":"M",area,13,active?canvas:secondary,Justification::centred,true);
            if(enabled&&!active){
                g.setColour(i?studio_ui::trackColour(4):studio_ui::warning);
                g.fillRect(area.reduced(4,2).removeFromBottom(2));
            }
        }
        if(!inFolder||!compact)
            text(g,String(ti+1).paddedLeft('0',2),{7,middle-10-(inFolder?9:0),24,20},13,colour.interpolatedWith(ink,.22f),Justification::centred);
        auto title=(t.bus?String::charToString(juce_wchar(64+t.bus))+ko(studio.project.folded[t.bus-1]?" ▸ ":" · "):String())+t.name;
        if(collapsed)title=folders21::leaf(branch)+ko(" · ")+String(stats.count)+ko("개");
        else if(compact&&inFolder)title=folders21::leaf(t.folder)+ko(" · ")+title;
        text(g,title,{36,middle-(compact?10:20),right-36,20},14,ink,Justification::centredLeft,focus);
        if(!compact){
            String sound;
            if(inFolder){
                sound=displayFolder;
                if(sound.length()>18&&sound.containsChar('/'))
                    sound=ko("…/")+folders21::leaf(displayFolder);
                if(collapsed)sound=displayFolder.containsChar('/')?sound:t.name;
            }else if(t.instrument=="gm")sound=t.midiChannel==10?"GM Drum Kit":MidiMessage::getGMInstrumentName(t.gmProgram);
            else{
                sound=soundLabel(t);
                if(t.instrument=="salamander")sound=ko("Salamander · ")+sound;
            }
            text(g,sound,{36,middle+1,right-36,18},13,secondary);
        }
        if(hasAutomation){
            g.setColour(focus?header:toggle);
            g.fillRoundedRectangle(142.f,middle-12.f,22.f,24.f,3.f);
            g.setColour(accent);
            pixel::centred(g,{"...##...","...##...","..#..#..","..#...#.",".#....##","##....##","##......"},153.f,(float)middle);
        }
    }
    if(gesture==Drag::reorder&&insertionRow>=0&&dragChanged) {
        int y=rulerHeight+(insertionRow-firstTrack)*rowHeight;
        g.setColour(accent);g.fillRect(0,y-1,getWidth(),3);
    }
    if(dirtyArea.getRight()<labelWidth)return;
    g.saveState(); g.reduceClipRegion(labelWidth,0,getWidth()-labelWidth,getHeight());
    if(hasRange){
        const float x=labelWidth+(timeSelection.getStart()-offset)*beatWidth;
        const float width=timeSelection.getLength()*beatWidth;
        g.setColour(studio_ui::warning.withAlpha(.17f));g.fillRect(x,0.f,width,(float)rulerHeight);
        g.setColour(studio_ui::warning.withAlpha(.069f));g.fillRect(x,(float)rulerHeight,width,(float)(rowsBottom()-rulerHeight));
        g.setColour(studio_ui::warning);g.fillRect(x,3.f,width,2.f);
    }
    // Skip bars at overview zoom. Keep work proportional to visible pixels
    // even with 65,536 beats and denominator changes.
    const auto left=beatAt(labelWidth-65.f);
    const auto right=beatAt((float)dirtyArea.getRight()+1);
    double nextLabel=-1.e9;
    for(int bar=p.barNumber(jmax(0.,left))-1; ;){
        const auto b=p.beatForBar(bar);
        if(b>right||b>65536.)break;
        const auto meter=p.meterAt(b);
        const double unit=4./meter.denominator;
        const int x=labelWidth+roundToInt((b-offset)*beatWidth);
        g.setColour(divider);g.drawVerticalLine(x,rulerHeight,(float)getHeight());
        if(x>=nextLabel){
            text(g,String(bar+1),{x+7,0,61,p.markers.empty()?rulerHeight:15},13,secondary);
            nextLabel=x+(bar>=9999?60:bar>=999?49:38);
        }
        if(unit*beatWidth>=5){
            const double until=jmin(right,p.beatForBar(bar+1)-1.e-7);
            g.setColour(divider.withAlpha(.41f));
            for(int i=1;b+i*unit<=until;++i)
                g.drawVerticalLine(labelWidth+roundToInt((b+i*unit-offset)*beatWidth),rulerHeight,(float)getHeight());
        }
        bar=jmax(bar+1,p.barNumber(b+7./beatWidth)-1);
    }
    paintSections(g);
    if(studio.inPatternMode()&&studio.clip()){
        const auto& c=*studio.clip();
        const float x=labelWidth+(c.start-offset)*beatWidth,w=c.length*beatWidth;
        g.setColour(accent.withAlpha(.065f));g.fillRect(x,0.f,w,(float)getHeight());
        g.setColour(accent);g.fillRect(x,0.f,w,3.f);
    }else if(p.loop) { g.setColour(accent.withAlpha(.9f)); g.fillRect((float)(labelWidth+(p.loopStart-offset)*beatWidth),rulerHeight-2.f,(float)((p.loopEnd-p.loopStart)*beatWidth),2.f); }
    for(int row=firstTrack;row<(int)rows.size()&&row<firstTrack+visibleRows();++row) {int ti=rows[row];
        const auto& t=p.tracks[(size_t)ti]; const auto colour=studio_ui::displayTrackColour(t.colour);
        const bool quiet=t.mute||(solo[t.reference]&&!t.solo);
        if(!g.clipRegionIntersects({labelWidth,rulerHeight+(row-firstTrack)*rowHeight,getWidth()-labelWidth,rowHeight}))continue;
        for(int ci=0;ci<(int)t.clips.size();++ci) {
            const auto& c=t.clips[(size_t)ci]; auto r=clipRect(ti,c);
            if(r.getRight()<labelWidth||r.getX()>getWidth()||!g.clipRegionIntersects(r.getSmallestIntegerContainer()))continue;
            const bool selected=picked.count({ti,ci})>0||(!selecting&&ti==studio.selectedTrack&&ci==studio.selectedClip);
            const auto tint=c.muted?secondary:colour;
            const auto label=clipBody(g,r,tint,selected,quiet||c.muted,hover25==Part{ti,ci});
            if(r.getWidth()>22)text(g,(c.muted?String("[M]  "):String())+(c.patternId.isEmpty()?String():String("[L]  "))+
                 (isPositiveAndBelow(c.take,(int)c.takes.size())?"["+String(c.takes[(size_t)c.take].pass)+ko("회차]  "):String())+c.name,
                r.toNearestInt().reduced(7,0).withTrimmedTop(4).withHeight(17),13,label);
            if(r.getWidth()<=6.f||c.notes.empty())continue;
            g.saveState(); g.reduceClipRegion(r.reduced(3).toNearestInt());
            const float available=jmax(0.f,r.getHeight()-26);
            for(const auto& n:c.notes) {
                const float nx=r.getX()+(float)(n.start*beatWidth);
                if(nx>dirtyArea.getRight()+1||nx+n.length*beatWidth<dirtyArea.getX()-1)continue;
                const float ny=r.getY()+21+jlimit(0.f,1.f,(96-n.pitch)/72.f)*available;
                g.setColour(tint.withAlpha(n.muted?.14f:(quiet||c.muted)?.35f:.78f));
                g.fillRect(nx,ny,jmax(2.f,(float)(n.length*beatWidth)-1),1.5f);
            }
            g.restoreState();
        }
    }
    for(int row=firstTrack;row<(int)rows.size()&&row<firstTrack+visibleRows();++row){
        int ti=rows[row];
        const auto& t=p.tracks[ti];
        const bool quiet=t.mute||(solo[t.reference]&&!t.solo);
        if(!g.clipRegionIntersects({labelWidth,rulerHeight+(row-firstTrack)*rowHeight,getWidth()-labelWidth,rowHeight}))continue;
        for(int ci=0;ci<(int)t.audioClips.size();++ci){
            auto r=partRect(ti,-2-ci);
            if(r.getRight()<labelWidth||r.getX()>getWidth()||!g.clipRegionIntersects(r.getSmallestIntegerContainer()))continue;
            const auto& c=t.audioClips[ci];
            const auto colour=c.muted?secondary:studio_ui::displayTrackColour(t.colour);
            bool selected=picked.count({ti,-2-ci})>0||(!selecting&&ti==studio.selectedTrack&&ci==studio.selectedAudio);
            const auto label=clipBody(g,r,colour,selected,quiet||c.muted,hover25==Part{ti,-2-ci});
            if(r.getWidth()<=4.f)continue;
            g.saveState();g.reduceClipRegion(r.reduced(2).toNearestInt());
            if(auto asset=studio.audio.asset(c.file))
                drawWave(g,*asset,r.withTrimmedTop(21),c.sourceOffset,c.duration,colour.withAlpha((c.muted||quiet)?.32f:.75f),c.reversed);
            if(r.getWidth()>22)text(g,(c.muted?String("[M]  "):String())+(c.reversed?String("[R]  "):String())+c.name,
                 r.toNearestInt().reduced(7,0).withTrimmedTop(4).withHeight(17),13,label);
            g.restoreState();
        }
    }
    if(hasRange){
        g.setColour(studio_ui::warning.withAlpha(.86f));
        for(auto beat:{timeSelection.getStart(),timeSelection.getEnd()}){
            auto x=labelWidth+roundToInt((beat-offset)*beatWidth);
            g.drawVerticalLine(x,4.f,(float)rowsBottom());g.fillRect(x-2,3,5,7);
        }
    }
    if(draft&&dragChanged)paintPreview(g);
    if(selecting&&dragChanged){
        const auto c=marquee==edit::Marquee::subtract?studio_ui::warning:accent;
        g.setColour(c.withAlpha(.1f));g.fillRect(selectionRect);g.setColour(c);g.drawRect(selectionRect,1);
        const auto action=marquee==edit::Marquee::add?"추가":marquee==edit::Marquee::subtract?"제외":
                          marquee==edit::Marquee::toggle?"반전":"선택";
        const auto criterion=inclusion==edit::Inclusion::touch?"닿기":inclusion==edit::Inclusion::start?"시작점":"포함";
        auto info=ko(criterion)+ko(" · ")+ko(action)+"   "+String((int)picked.size())+ko("개");
        Rectangle<int> box(164,24);
        box.setPosition(jlimit(labelWidth+2,jmax(labelWidth+2,getWidth()-182),(int)pointer.x+12),
                        jlimit(rulerHeight,jmax(rulerHeight,rowsBottom()-24),(int)pointer.y-32));
        g.setColour(panel);g.fillRoundedRectangle(box.toFloat(),4);
        g.setColour(c);g.drawRoundedRectangle(box.toFloat(),4,1);
        text(g,info,box.reduced(5,1),13,ink,Justification::centred);
    }
    g.setColour(divider);g.drawVerticalLine(labelWidth,0,(float)getHeight());
    const int px=labelWidth+roundToInt((studio.displayedBeat()-offset)*beatWidth);
    if(px>=labelWidth&&px<getWidth()){
        g.setColour(studio_ui::warning);g.drawVerticalLine(px,0,(float)getHeight());
    }
    g.restoreState();
    // The marker may reach over the track headers, so that it is whole at the start of the song.
    if(px>=labelWidth&&px<getWidth()){g.setColour(studio_ui::warning);pixel::marker(g,px,0,4);}
}
Rectangle<float> Arrangement::partRect(int ti,int ci)const{const auto&t=studio.project.tracks[(size_t)ti];if(ci>=0)return clipRect(ti,t.clips[(size_t)ci]);const auto&c=t.audioClips[(size_t)(-2-ci)];Clip m;m.start=c.start;m.length=studio.project.audioLength(c);return clipRect(ti,m);}
void Arrangement::showBeat(double beat){
    double width=jmax(1.,(getWidth()-labelWidth-16)/beatWidth);
    if(beat<offset||beat>offset+width-.3)offset=jmax(0.,beat-width*.12);
    resized();repaint();
}
void Arrangement::zoom(double factor,float anchor){
    anchor=jlimit((float)labelWidth,(float)jmax(getWidth()-16,labelWidth),anchor);
    const double beat=beatAt(anchor);
    const double minimum=jmin(6.,jmax(1.,getWidth()-labelWidth-15.)/jlimit(1.,65536.,studio.project.endBeat()*1.08));
    beatWidth=jlimit(jmin(beatWidth,minimum),240.,beatWidth*factor);
    offset=jmax(0.,beat-(anchor-labelWidth)/beatWidth);
    trackScroll.reset();resized();repaint();
}
void Arrangement::manualScroll(){
    if(!follow||!studio.audio.isPlaying()||studio.exporting)return;
    follow=false;
    studio.followButton.setToggleState(false,dontSendNotification);
}
void Arrangement::repaintPlayhead(double oldBeat,double newBeat){
    auto* lane=studio.automationLane.get();
    if(follow&&gesture==Drag::none&&!timeline.isMouseButtonDown()&&(!lane||!lane->isMouseButtonDown())
        &&!studio.exporting&&studio.audio.isPlaying()&&timeline.getWidth()>0){
        const double visible=timeline.getCurrentRangeSize();
        // Keep a fitted song still. Recording may move beyond the last part.
        const double end=jmax(songEnd,studio.project.loop?studio.project.loopEnd:0.);
        const double limit=end<=visible&&newBeat<=visible?visible:
            jmin(65536.,jmax(timeline.getMaximumRangeLimit(),newBeat+visible*.6));
        const double next=followOffset(newBeat,visible,limit);
        if(next!=offset){
            offset=next;
            if(limit>timeline.getMaximumRangeLimit())
                timeline.setRangeLimits(0.,jmin(65536.,limit+visible),dontSendNotification);
            timeline.setCurrentRange(offset,visible,dontSendNotification);
            repaint(labelWidth-6,0,getWidth()-labelWidth+6,getHeight()-14);
            if(lane)lane->repaint(labelWidth,0,lane->getWidth()-labelWidth,lane->getHeight());
            return;
        }
    }
    for(double b:{oldBeat,newBeat}){
        const int x=labelWidth+roundToInt((b-offset)*beatWidth);
        repaint(x-1,0,3,getHeight());repaint(x-6,0,13,11);
    }
}
void Arrangement::focusPart(patterns::Part key){
    if(!patterns::valid(studio.project,key))return;
    studio.select(key.first,key.second>=0?key.second:-1);
    if(key.second<=-2){studio.selectedAudio=-2-key.second;studio.refreshInspector();}
}
void Arrangement::refreshSelection(){
    std::erase_if(parts,[&](auto k){return !patterns::valid(studio.project,k);});
    if(parts.empty()){
        if(studio.clip())parts.emplace(studio.selectedTrack,studio.selectedClip);
        else if(studio.audioClip())parts.emplace(studio.selectedTrack,-2-studio.selectedAudio);
    }
}
void Arrangement::paintPreview(Graphics& g){
    if(draft->items.empty())return;
    const bool invalid=draft->problem!=PlaylistBatch::Problem::none;
    g.saveState();g.reduceClipRegion(labelWidth,rulerHeight,getWidth()-labelWidth-14,rowsBottom()-rulerHeight);
    const auto& anchor=previewAnchor(*draft,grabbed);
    const auto& p=studio.project;
    std::set<int> targets;
    const bool resize=gesture==Drag::left||gesture==Drag::right;
    const int x=labelWidth+roundToInt(((gesture==Drag::right?anchor.at+anchor.length:anchor.at)-offset)*beatWidth);
    g.setColour((invalid?studio_ui::warning:accent).withAlpha(.74f));
    g.drawVerticalLine(x,rulerHeight,(float)rowsBottom());
    for(auto& item:draft->items){
        if(!isPositiveAndBelow(item.target,(int)p.tracks.size()))continue;
        const bool first=targets.insert(item.target).second;
        const int row=rowIndex(item.target);
        if(row<firstTrack||row>=firstTrack+visibleRows()||row>=(int)rows.size())continue;
        const int y=rulerHeight+(row-firstTrack)*rowHeight;
        const auto tint=invalid?studio_ui::warning:studio_ui::displayTrackColour(p.tracks[item.target].colour);
        if(first){g.setColour(tint.withAlpha(.065f));g.fillRect(labelWidth,y,getWidth()-labelWidth,rowHeight);}
        Rectangle<float> r((float)(labelWidth+(item.at-offset)*beatWidth),
                           y+4,
                           jmax(3.f,(float)(item.length*beatWidth-2)),rowHeight-8);
        if(r.getX()>getWidth()||r.getRight()<labelWidth)continue;
        g.setColour(canvas.withAlpha(.85f));g.fillRoundedRectangle(r,2);
        g.setColour(tint.withAlpha(.38f));g.fillRoundedRectangle(r,2);
        g.setColour(tint);g.drawRoundedRectangle(r,2,item.source==grabbed?2.f:1.f);
        const auto title=item.sound()?item.audio.name:item.midi.name;
        if(r.getWidth()>26)text(g,(copyGesture?String("+ "):String())+title,r.toNearestInt().reduced(7,0),13,ink);
    }
    g.restoreState();
    const auto at=anchor.at;
    String caption;
    if(invalid)caption=explain(draft->problem);
    else if(resize)caption=ko("길이  ")+beatLabel(anchor.length)+" beats";
    else{
        caption=ko(copyGesture?"복제":"이동");
        if(draft->items.size()>1)caption+=" "+String((int)draft->items.size())+ko("개");
        caption+=ko("  ·  ")+String(anchor.target+1).paddedLeft('0',2)+" "+p.tracks[anchor.target].name.substring(0,14);
        if(targets.size()>1)caption+=" +"+String((int)targets.size()-1);
        caption+=ko("  ·  ")+String(p.barNumber(at))+ko(" 마디  ")+
                 beatLabel(1+(at-p.barStart(at))*p.meterAt(at).denominator/4.)+ko(" 박");
    }
    const Font font{FontOptions(13.f)};
    const int w=(int)std::ceil(GlyphArrangement::getStringWidth(font,displayText(caption)))+22;
    Rectangle<int> bubble(jmin(w,jmax(1,getWidth()-labelWidth-25)),24);
    bubble.setPosition(jlimit(labelWidth+1,jmax(labelWidth+1,getWidth()-bubble.getWidth()-17),(int)pointer.x+13),
                       jlimit(rulerHeight,jmax(rulerHeight,getHeight()-40),(int)pointer.y+(pointer.y<rulerHeight+36?14:-35)));
    g.setColour(panel);g.fillRoundedRectangle(bubble.toFloat(),4);
    g.setColour(invalid?studio_ui::warning:accent);g.drawRoundedRectangle(bubble.toFloat(),4,1);
    text(g,caption,bubble.reduced(6,1),13,ink,Justification::centred);
}
void Arrangement::focusLost(FocusChangeType){
    horizontalSign=0;trackScroll.reset();
    if(gesture==Drag::none)return;
    // Switching away during a marquee, resize or scroll must not commit a
    // phantom release when the OS returns focus to the Playlist.
    if(gesture==Drag::height)setRowHeight(downHeight,downRow);
    else if(generation==studio.revision()){
        firstTrack=downRow;offset=downBeat;
        if(gesture==Drag::time)timeSelection=previousTime;
        resized();
    }
    resetGesture();repaint();
}
void Arrangement::resetGesture(){
    if(gesture!=Drag::none&&dragChanged)beginDragAutoRepeat(0);
    gesture=Drag::none;dragChanged=false;insertionRow=-1;
    copyGesture=false;draft.reset();baseParts.clear();marqueeParts.clear();grabbed={-1,-1};lastScroll=0;
    setMouseCursor(MouseCursor::NormalCursor);
}
void Arrangement::clearSelection(){
    resetGesture();parts.clear();timeSelection={};
    selectedHeaders.clear();headerAnchor.clear();
}
// After undo the same parts stay selected, as long as they can still be told apart.
void Arrangement::keepSelection(const Project& next){
    resetGesture();
    const auto& now=studio.project.tracks;
    const bool same=std::equal(now.begin(),now.end(),next.tracks.begin(),next.tracks.end(),[](const Track& a,const Track& b){
        return a.id==b.id&&a.clips.size()==b.clips.size()&&a.audioClips.size()==b.audioClips.size();});
    if(!same||!parts.contains(currentPart()))parts.clear();
    std::erase_if(selectedHeaders,[&](const String& id){return std::none_of(next.tracks.begin(),next.tracks.end(),[&](auto& t){return t.id==id;});});
    if(!selectedHeaders.contains(headerAnchor))headerAnchor.clear();
}
Arrangement::Part Arrangement::hit(Point<float> pos)const{
    if(pos.y<rulerHeight||pos.y>=rowsBottom())return {-1,-1};
    const int ti=trackAt(pos.y);
    if(ti<0||pos.x<labelWidth)return {ti,-1};
    const auto& t=studio.project.tracks[ti];
    for(int i=(int)t.audioClips.size()-1;i>=0;--i)if(partRect(ti,-2-i).contains(pos))return {ti,-2-i};
    for(int i=(int)t.clips.size()-1;i>=0;--i)if(partRect(ti,i).contains(pos))return {ti,i};
    return {ti,-1};
}
Arrangement::Drag Arrangement::edge(Part k,Point<float> pos) const {
    const auto r=partRect(k.first,k.second);
    if(r.getWidth()<18)return Drag::move;
    if(pos.x<r.getX()+6)return Drag::left;
    if(pos.x>r.getRight()-6)return Drag::right;
    return Drag::move;
}
void Arrangement::updateHover25(Part next){
    if(hover25==next)return;
    auto redraw=[&](int i){
        if(i<0||i>=(int)studio.project.tracks.size())return;
        const int r=rowIndex(i)-firstTrack;
        if(r>=0&&r<visibleRows())repaint(0,rulerHeight+r*rowHeight,getWidth(),rowHeight);
    };
    redraw(hover25.first);redraw(next.first);hover25=next;
}
void Arrangement::mouseMove(const MouseEvent& e){
    if(gesture!=Drag::none)return;
    auto k=hit(e.position);updateHover25(k);
    const bool actionRow=std::abs((e.y-rulerHeight)%rowHeight-rowHeight/2)<15;
    if(e.y<rulerHeight&&e.x>=labelWidth)setMouseCursor(MouseCursor::CrosshairCursor);
    else if(onHeightGrip(e.position))setMouseCursor(MouseCursor::UpDownResizeCursor);
    else if(e.y<rulerHeight||(k.first>=0&&e.x<labelWidth&&
        (e.x<10||(actionRow&&e.x>=labelWidth-54&&e.x<labelWidth-4)||(e.x<34&&studio.project.tracks[k.first].folder.isNotEmpty())
        ||(actionRow&&e.x>=142&&e.x<164&&!studio.project.tracks[k.first].automationClips.empty()))))
        setMouseCursor(MouseCursor::PointingHandCursor);
    else if(e.mods.isShiftDown()&&e.x>=labelWidth)setMouseCursor(MouseCursor::CrosshairCursor);
    else if(k.second!=-1&&!e.mods.isCommandDown()&&edge(k,e.position)!=Drag::move)
        setMouseCursor(MouseCursor::LeftRightResizeCursor);
    else if(e.x<labelWidth-55&&k.first>=0)setMouseCursor(MouseCursor::DraggingHandCursor);
    else setMouseCursor(MouseCursor::NormalCursor);
}
bool Arrangement::onHeightGrip(Point<float> pos)const{
    if(pos.x<34||pos.x>=140||pos.y<rulerHeight||pos.y>=rowsBottom())return false;
    return trackAt(pos.y)>=0&&((int)pos.y-rulerHeight)%rowHeight>=rowHeight-4;
}
void Arrangement::setRowHeight(int h,int topRow){
    rowHeight=jlimit(36,100,h);
    firstTrack=topRow;
    trackScroll.reset();resized();repaint();
}
void Arrangement::scrollEdges(Point<float> pos){
    const bool vertical=gesture==Drag::marquee||gesture==Drag::move||gesture==Drag::reorder;
    const bool horizontal=gesture!=Drag::reorder;
    const int dy=vertical?scrollDirection(pos.y,down.y,rulerHeight,rowsBottom()):0;
    const int dx=horizontal?scrollDirection(pos.x,down.x,labelWidth,getWidth()-15):0;
    if(!dx&&!dy){lastScroll=0;beginDragAutoRepeat(0);return;}
    const auto next=jlimit(0,jmax(0,(int)rows.size()-visibleRows()),firstTrack+dy);
    const double limit=jmax(0.,65536.-jmax(1.,(getWidth()-labelWidth-15)/beatWidth));
    const bool canPan=dx<0?offset>0:dx>0&&offset<limit;
    if(next==firstTrack&&!canPan){lastScroll=0;beginDragAutoRepeat(0);return;}
    beginDragAutoRepeat(45);
    const auto now=Time::getMillisecondCounterHiRes();
    if(!lastScroll){lastScroll=now+110.;return;}
    if(now-lastScroll<40.)return;
    lastScroll=now;
    const int target=next;
    const auto beyond=jmax(0.f,jmax(labelWidth-pos.x,pos.x-getWidth()+15));
    double scroll=jlimit(0.,limit,offset+dx*jmin(45.,9.+.35*beyond)/beatWidth);
    if(target!=firstTrack||scroll!=offset){
        firstTrack=target;offset=scroll;trackScroll.reset();resized();
    }
}
void Arrangement::mouseDown(const MouseEvent& e){
    if(studio.busy())return;
    updateHover25({-1,-1});
    grabKeyboardFocus();resetGesture();trackScroll.reset();horizontalSign=0;
    down=pointer=e.position;
    copyGesture=e.mods.isCommandDown();
    downBeat=offset;downRow=firstTrack;generation=studio.revision();
    if(e.mods.isMiddleButtonDown()){gesture=Drag::pan;return;}
    if(e.y<rulerHeight&&e.x<labelWidth){
        if(e.x>=78&&e.x<148)partMenu();
        else if(e.x>=148)rangeMenu(studio.audio.position());
        else trackViewMenu();
        return;
    }
    if(e.y<rulerHeight){
        const double at=jlimit(0.,65532.,std::round(beatAt(e.x)/studio.snap)*studio.snap);
        const double beat=studio.project.barStart(at);
        if(e.mods.isPopupMenu()){
            if(timeSelection.isEmpty()&&!songClipboard)studio.markerMenu(at);else rangeMenu(at);
            return;
        }
        if(e.mods.isShiftDown()||e.mods.isAltDown()){
            if(!editable(studio))return;
            studio.setPatternMode(false);studio.checkpoint();
            if(e.mods.isShiftDown())studio.project.loopStart=jmin(beat,studio.project.loopEnd-1);
            else studio.project.loopEnd=jmax(beat,studio.project.loopStart+1);
            studio.changed(true);
        }else{
            previousTime=timeSelection;
            timeAnchor=at;timeSelection={};
            if(!recording(studio))gesture=Drag::time;
            studio.audio.seek(at);
        }
        repaint();return;
    }
    if(e.y>=getHeight()-14)return;
    auto key=hit(e.position);auto [ti,ci]=key;
    if(e.x<labelWidth){
        if(ti<0)return;
        const auto& t=studio.project.tracks[ti];
        const bool menu=e.mods.isPopupMenu();
        if(!menu&&onHeightGrip(e.position)&&!e.mods.isAnyModifierKeyDown()){
            if(e.getNumberOfClicks()==2){setRowHeight(defaultRowHeight,firstTrack);return;}
            gesture=Drag::height;downHeight=rowHeight;grabbed=key;
            setMouseCursor(MouseCursor::UpDownResizeCursor);return;
        }
        const bool onName=e.x>=10&&e.x<labelWidth-54;
        const bool toggle=e.mods.isCommandDown()&&onName&&!menu;
        const bool extend=e.mods.isShiftDown()&&onName&&!menu;
        if(!menu&&onName&&e.x<34&&t.folder.isNotEmpty()&&!extend&&!toggle){
            auto folder=folders21::collapsed(studio.project,t.folder);
            if(folder.isEmpty())folder=t.folder;
            if(e.mods.isAltDown()){
                auto parent=folders21::parent(folder);
                if(parent.isNotEmpty())folder=parent;
            }
            toggleFolder(folder);return;
        }
        const bool actionRow=std::abs((e.y-rulerHeight)%rowHeight-rowHeight/2)<15;
        if(!menu&&!extend&&!toggle&&actionRow&&e.x>=142&&e.x<164&&!t.automationClips.empty()){
            if(!recording(studio))studio.editAutomationTrack(ti);
            return;
        }
        if(extend||toggle||!selectedHeaders.count(t.id)||(!menu&&!onName&&e.x>=10))
            selectHeaders(ti,extend,toggle);
        else{timeSelection={};parts.clear();}
        if(toggle&&!selectedHeaders.count(t.id)){
            for(int other:rows)if(selectedHeaders.count(studio.project.tracks[other].id)){
                studio.select(other,studio.project.tracks[other].clips.empty()?-1:0);break;
            }
            repaint();return;
        }
        const double target=studio.clip()?studio.clip()->start:studio.audio.position();
        int index=t.clips.empty()?-1:0;
        for(int i=0;i<(int)t.clips.size();++i)
            if(t.clips[i].start<=target&&target<t.clips[i].start+t.clips[i].length){index=i;break;}
        studio.select(ti,index);
        if(menu||e.x<10)headerMenu(ti,!menu);
        else if(actionRow&&e.x>=labelWidth-54&&e.x<labelWidth-4){
            if(auto branch=folders21::collapsed(studio.project,t.folder);branch.isNotEmpty())
                changeFolderFlag(branch,e.x>=labelWidth-30);
            else if(e.x<labelWidth-30)studio.toggleTrackMute();else studio.toggleTrackSolo();
        }else if(onName&&!recording(studio)&&!extend&&!toggle){
            gesture=Drag::reorder;grabbed=key;
            generation=studio.revision();
        }
        repaint();return;
    }
    if(!e.mods.isPopupMenu()&&(ci==-1||e.mods.isShiftDown())){
        if(recording(studio))return;
        // Delay changes to track, range and focused editor until release.
        // Escape therefore cancels even a plain replacement drag.
        marquee=selectionOperation(e.mods);
        grabbed=key;
        baseParts=parts;
        if(baseParts.empty()&&timeSelection.isEmpty()&&currentPart().first>=0)baseParts.insert(currentPart());
        gesture=Drag::marquee;selectionRect={down,down};
        if(marquee!=edit::Marquee::replace)marqueeParts=baseParts;
        if(ci!=-1)pickOne(marqueeParts,key,marquee==edit::Marquee::subtract?marquee:edit::Marquee::toggle);
        repaint();return;
    }
    if(ci==-1){
        if(e.mods.isPopupMenu()){
            if(songClipboard){rangeMenu(jlimit(0.,65532.,std::round(beatAt(e.x)/studio.snap)*studio.snap));return;}
            if(!clipboard||ti<0){partMenu();return;}
            const double at=std::round(beatAt(e.x)/studio.snap)*studio.snap;
            PopupMenu menu;menu.addItem(1,ko("여기에 붙여넣기"));menu.addItem(2,ko("겹쳐서 붙여넣기"));
            menu.showMenuAsync(PopupMenu::Options(),[safe=Component::SafePointer<Arrangement>(this),at,ti,rev=studio.revision()](int result){
                if(!safe||!result||safe->studio.revision()!=rev)return;
                safe->clearSelection();safe->studio.select(ti,-1);safe->pasteParts(at,result==2);
            });return;
        }
        return;
    }
    selectedHeaders.clear();headerAnchor.clear();timeSelection={};
    if(!parts.count(key))parts={key};
    focusPart(key);refreshSelection();
    if(e.mods.isPopupMenu()){
        PopupMenu m;
        const bool canEdit=!recording(studio);
        const bool allMidi=std::all_of(parts.begin(),parts.end(),[](auto k){return k.second>=0;});
        m.addItem(1,ko("편집창 열기"));m.addItem(5,ko(parts.size()>1?"선택 파트 이름 변경…    Shift+F2":"이름 변경    Shift+F2"),canEdit);
        m.addSubMenu(ko("파트 선택"),selectionItems());
        m.addItem(11,ko("파트 음소거      Alt + M"),canEdit,isMuted(studio.project,key));
        m.addSeparator();
        m.addItem(9,ko("복사"));m.addItem(10,ko("잘라내기"),canEdit);
        m.addItem(2,ko("독립 복제"),canEdit);m.addItem(6,ko("연결 반복"),allMidi&&canEdit);
        m.addItem(8,ko("같은 구간의 모든 악기 반복"),ci>=0&&canEdit);
        m.addItem(7,ko("연결 해제"),ci>=0&&canEdit&&studio.clip()->patternId.isNotEmpty());
        if(ci>=0&&!studio.clip()->takes.empty()){
            const auto& c=*studio.clip();
            PopupMenu takes;
            for(int i=0;i<(int)c.takes.size();++i)
                takes.addItem(1000+i,String(c.takes[(size_t)i].pass)+ko("회차    ")+String(loopTake::size(c,i))+ko("음"),canEdit,i==c.take);
            takes.addSeparator();takes.addItem(1999,ko("선택한 회차만 남기기"),canEdit);
            m.addSubMenu(ko("녹음 회차"),takes);
        }
        m.addSeparator();m.addItem(4,ko("여기서 나누기"),canEdit);m.addItem(3,ko("삭제"),canEdit);
        const double at=std::round(beatAt(e.x)/studio.snap)*studio.snap;
        m.showMenuAsync(PopupMenu::Options(),[safe=Component::SafePointer<Arrangement>(this),at,rev=studio.revision()](int r){
            if(!safe||safe->studio.revision()!=rev||safe->studio.busy())return;
            if(r>=(int)Pick::sameTrack&&r<=(int)Pick::search){safe->selectParts((Pick)r);return;}
            if(r>=1000&&r<=1999&&safe->studio.clip()){
                auto& s=safe->studio;
                if(r<1999&&r-1000==s.clip()->take)return;
                s.checkpoint();s.piano.clearSelection();
                if(r==1999)loopTake::flatten(*s.clip());else loopTake::choose(*s.clip(),r-1000);
                s.changed(true);return;
            }
            if(r==1)safe->studio.openEditor();
            if(r==2)safe->duplicateParts();
            if(r==3)safe->deleteParts();
            if(r==4)safe->studio.splitPart(at);
            if(r==5)safe->renameParts();
            if(r==6||r==8)safe->duplicateParts(true,r==8);
            if(r==7)safe->unlink();
            if(r==9||r==10)safe->copyParts(r==10);
            if(r==11)safe->togglePartMute();
        });
        return;
    }
    if(!recording(studio)){
        gesture=copyGesture?Drag::move:edge(key,e.position);
        grabbed=key;generation=studio.revision();
    }
    repaint();
}
void Arrangement::mouseDrag(const MouseEvent& e){
    if(gesture==Drag::none)return;
    if(gesture==Drag::height){
        // Row density is a view preference and never enters project history.
        if(studio.busy()||studio.revision()!=generation){resetGesture();return;}
        pointer=e.position;
        const int count=1+((int)down.y-rulerHeight)/downHeight;
        setRowHeight(draggedHeight(downHeight,count,e.position.y-down.y),downRow);
        studio.showStatus(ko("트랙 높이  ")+String(rowHeight)+" px");
        return;
    }
    if(studio.busy()||generation!=studio.revision()||recording(studio)){
        resetGesture();repaint();return;
    }
    if(gesture==Drag::pan){
        pointer=e.position;
        offset=jlimit(0.,65532.,downBeat-(e.x-down.x)/beatWidth);
        if(offset!=downBeat)manualScroll();
        firstTrack=jlimit(0,jmax(0,(int)rows.size()-visibleRows()),downRow-roundToInt((e.y-down.y)/rowHeight));
        resized();repaint();return;
    }
    if(!dragChanged&&e.position.getDistanceFrom(down)<5.f)return;
    pointer=e.position;
    dragChanged=true;
    scrollEdges(pointer);
    if(gesture==Drag::time){
        const double end=jlimit(0.,65536.,std::round(beatAt(pointer.x)/studio.snap)*studio.snap);
        timeSelection={jmin(timeAnchor,end),jmax(timeAnchor,end)};
        repaint();return;
    }
    if(gesture==Drag::marquee){
        dragSelection();
        repaint();return;
    }
    if(gesture==Drag::reorder){
        insertionRow=jlimit(firstTrack,jmin((int)rows.size(),firstTrack+visibleRows()),firstTrack+roundToInt((e.position.y-rulerHeight)/rowHeight));
        repaint();return;
    }
    auto& p=studio.project;
    if(!patterns::valid(p,grabbed)){clearSelection();return;}
    if(!draft){
        auto anchors=parts;
        if(gesture!=Drag::move){
            anchors={grabbed};
            if(grabbed.second>=0){
                const auto& clips=p.tracks[grabbed.first].clips;
                const auto& id=clips[grabbed.second].patternId;
                if(id.isNotEmpty()){
                    for(int i=0;i<(int)clips.size();++i)
                        if(clips[i].patternId==id)anchors.emplace(grabbed.first,i);
                }
            }
        }
        draft=std::make_shared<PlaylistBatch>(p,anchors);
        draft->prepare(p,anchors,copyGesture);
    }
    const double unit=e.mods.isAltDown()?1./960.:studio.snap;
    const double movement=beatAt(e.position.x)-downBeat-(down.x-labelWidth)/beatWidth;
    const double delta=std::round(movement/unit)*unit;
    if(gesture==Drag::move){
        const int row=jlimit(firstTrack,jmin((int)rows.size()-1,firstTrack+visibleRows()-1),
                             firstTrack+(int)std::floor((e.position.y-rulerHeight)/rowHeight));
        const int diff=row-rowIndex(grabbed.first);
        draft->place(p,jlimit(-draft->lo,jmax(0.,65536.-draft->hi),delta),diff,e.mods.isShiftDown(),&rows);
    }else if(grabbed.second>=0){
        draft->trimMidi(p,gesture==Drag::left,delta,e.mods.isShiftDown());
    }else{
        auto asset=studio.audio.asset(draft->items.front().audio.file);
        draft->trimSound(p,gesture==Drag::left,delta,e.mods.isShiftDown(),asset?asset->duration():0);
    }
    repaint();
}
void Arrangement::reorderTrack(){
    const int from=grabbed.first;
    auto& tracks=studio.project.tracks;
    if(!isPositiveAndBelow(from,(int)tracks.size())||insertionRow<0||rows.empty())return;
    const int before=insertionRow<(int)rows.size()?rows[insertionRow]:(int)tracks.size();
    if(studio.project.folded!=std::array<bool,limits21::buses>{}&&rows.size()!=tracks.size()){
        studio.showStatus(ko("접힌 Bus를 모두 펼친 뒤 트랙 순서를 바꿀 수 있습니다."));return;
    }
    const auto id=tracks[from].id;
    auto moving=selectedHeaders;moving.insert(id);
    const auto visibleSelection=moving;
    for(auto row:rows)if(moving.count(tracks[row].id)){
        auto branch=folders21::collapsed(studio.project,tracks[row].folder);
        if(branch.isNotEmpty())
            for(const auto& t:tracks)if(folders21::contains(t.folder,branch))moving.insert(t.id);
    }
    if(moving.size()==1&&(from==before||from+1==before))return;
    studio.checkpoint();
    const int ci=studio.selectedClip,ai=studio.selectedAudio;
    const int to=sections::moveTracks(studio.project,moving,before,id);
    clearSelection();resized();studio.select(to,ci);studio.selectedAudio=ai;studio.changed(true);
    selectedHeaders=visibleSelection;headerAnchor=id;
}
void Arrangement::applyDraft(){
    auto& p=studio.project;
    if(!draft||draft->items.empty())return;
    if(draft->problem!=PlaylistBatch::Problem::none){studio.showStatus(explain(draft->problem));return;}
    if(!draft->duplicate&&std::all_of(draft->items.begin(),draft->items.end(),[&](const auto& item){
        return item.target==item.source.first&&std::abs(item.start()-item.at)<1.e-7
            &&(!draft->resize||std::abs(draft->edgeDelta)<1.e-7);
    }))return;

    const auto& initial=previewAnchor(*draft,grabbed);
    double sourceLength=0;
    if(draft->resize&&initial.sound()){
        if(auto asset=studio.audio.asset(initial.audio.file))sourceLength=asset->duration();
    }
    const int wanted=initial.target;
    studio.checkpoint();
    const auto next=draft->commit(p,gesture==Drag::left,sourceLength);
    if(next.empty())return;
    double end=0;
    for(auto k:next)end=jmax(end,patterns::start(p,k)+patterns::length(p,k));
    autoExtendLoop(p,draft->duplicate?draft->lo:draft->hi,end);
    Part focus=*next.begin();
    for(auto k:next)if(k.first==wanted){
        focus=k;
        if((k.second<0)==initial.sound()&&std::abs(patterns::start(p,k)-initial.at)<1.e-7)break;
    }
    if(next.count(grabbed)&&grabbed.first==wanted&&!draft->duplicate)focus=grabbed;
    if(draft->resize)parts={focus};else parts=next;
    focusPart(focus);
    if(draft->resize){studio.piano.clearSelection();studio.piano.resetView();}
    studio.changed(true);
}
void Arrangement::mouseUp(const MouseEvent& e){
    if(gesture==Drag::none)return;
    // A fast release can carry a newer pointer position than the last drag.
    if(e.position!=pointer&&(gesture==Drag::pan||gesture==Drag::height||dragChanged||e.position.getDistanceFrom(down)>=5.f))
        mouseDrag(e);
    if(!studio.busy()&&!recording(studio)&&studio.revision()==generation){
        if(gesture==Drag::time&&dragChanged&&!timeSelection.isEmpty()){
            parts.clear();selectedHeaders.clear();headerAnchor.clear();
            studio.setPatternMode(false);studio.audio.seek(timeSelection.getStart());
            showSelectionStatus();
        }else if(gesture==Drag::reorder&&!dragChanged&&studio.track()){
            selectedHeaders={studio.track()->id};headerAnchor=studio.track()->id;
        }else if(gesture==Drag::marquee){
            selectedHeaders.clear();headerAnchor.clear();timeSelection={};
            parts=std::move(marqueeParts);
            // Keep the playing pattern when clicking an empty row.
            if(!parts.empty()||marquee!=edit::Marquee::replace||!studio.inPatternMode()){
                if(parts.empty()&&marquee==edit::Marquee::replace&&grabbed.first>=0){
                    // Empty-space drags may have scrolled far beyond the
                    // original row. Focus a visible row without jumping back.
                    const int row=trackAt(jlimit((float)rulerHeight,rowsBottom()-1.f,e.position.y));
                    const int top=firstTrack;
                    studio.select(dragChanged&&row>=0?row:grabbed.first,-1);
                    if(firstTrack!=top){firstTrack=top;resized();}
                }
                auto key=hit(e.position);
                if(!parts.contains(key))key=currentPart();
                settleParts(key,true);
            }
        }else if(gesture==Drag::reorder&&dragChanged)reorderTrack();
        else if(dragChanged&&draft)applyDraft();
    }
    resetGesture();updateHover25(hit(e.position));repaint();
}
void Arrangement::mouseDoubleClick(const MouseEvent&e){
    if(e.x>=10&&e.x<labelWidth-54&&!e.mods.isPopupMenu()&&!e.mods.isAnyModifierKeyDown()&&!onHeightGrip(e.position)){
        const int row=hit(e.position).first;
        if(row<0||studio.busy())return;
        const auto& t=studio.project.tracks[row];
        const bool onLane=std::abs((e.y-rulerHeight)%rowHeight-rowHeight/2)<15&&e.x>=142&&e.x<164&&!t.automationClips.empty();
        if((e.x<34&&t.folder.isNotEmpty())||onLane)return;
        studio.showTrackInspector(true);
        return;
    }
    if(e.x<labelWidth||e.y<rulerHeight||e.y>=rowsBottom()||e.mods.isPopupMenu()||e.mods.isShiftDown())return;
    auto [ti,ci]=hit(e.position);
    if(ti<0)return;
    clearSelection();
    if(ci!=-1){focusPart({ti,ci});studio.openEditor();return;}
    if(!editable(studio))return;
    auto& p=studio.project;
    auto& t=p.tracks[ti];
    if(t.instrument=="audio"){studio.importAudio();return;}
    if(t.clips.size()>=2048)return;
    const double click=jlimit(0.,65532.,beatAt(e.x));
    Clip c;c.start=p.barStart(click);
    double limit=65536;
    for(auto& next:t.clips){
        if(next.start>click)limit=jmin(limit,next.start);
        else if(next.start+next.length>click+1.e-7)return;
        else c.start=jmax(c.start,next.start+next.length);
    }
    c.length=jmin(limit-c.start,p.barLength(c.start)*2);
    if(c.start>65532||c.length<.01)return;
    studio.checkpoint();c.name=t.name+" "+String(t.clips.size()+1);t.clips.push_back(c);
    studio.select(ti,(int)t.clips.size()-1);
    autoExtendLoop(p,c.start,c.start+c.length);
    studio.changed(true);studio.openEditor();
}
void Arrangement::deleteParts(){
    refreshSelection();
    if(parts.empty()||!editable(studio))return;
    studio.checkpoint();
    PlaylistBatch::remove(studio.project,parts);
    for(auto& t:studio.project.tracks)patterns::validateLinks(t);
    clearSelection();studio.selectedClip=-1;studio.selectedAudio=-1;studio.piano.clearSelection();studio.changed(true);studio.followEditor();
}
void Arrangement::duplicateParts(bool link,bool aligned){
    auto& p=studio.project;
    refreshSelection();
    auto selected=aligned&&studio.clip()?patterns::aligned(p,*studio.clip()):parts;
    if(selected.empty()||!editable(studio))return;
    PlaylistBatch batch(p,selected);batch.prepare(p,selected,true);
    if(!batch.place(p,batch.hi-batch.lo,0,false,nullptr,true)){
        studio.showStatus(explain(batch.problem));return;
    }
    const double shift=batch.items.front().at-batch.items.front().start();
    if(!patterns::canRepeat(p,selected,shift,link)){
        studio.showStatus(ko("복제할 수 없는 범위이거나 오디오 파트가 포함됐습니다."));return;
    }
    studio.checkpoint();
    parts=patterns::repeat(p,selected,shift,link);
    auto next=*parts.begin();
    for(auto k:parts)if(k.first==studio.selectedTrack){next=k;break;}
    double until=0;
    for(auto k:parts)until=jmax(until,patterns::start(p,k)+patterns::length(p,k));
    autoExtendLoop(p,batch.hi,until);
    focusPart(next);showBeat(batch.lo+shift);studio.changed(true);
}
void Arrangement::copyParts(bool cut){
    refreshSelection();if(parts.empty()||studio.busy()||(cut&&!editable(studio)))return;
    songClipboard.reset();clipboard=std::make_shared<PlaylistBatch>(studio.project,parts);
    if(studio.track()){clipboard->clipboardTrack=studio.track()->id;clipboard->clipboardRow=studio.selectedTrack;}
    if(cut)deleteParts();
    studio.showStatus(ko("파트 ")+String((int)clipboard->items.size())+ko(cut?"개 잘라냄":"개 복사됨"));
}
void Arrangement::pasteParts(double at,bool overlap){
    if(!clipboard||clipboard->items.empty()||!editable(studio))return;
    auto& p=studio.project;
    if(!isPositiveAndBelow(studio.selectedTrack,(int)p.tracks.size()))return;
    at=jlimit(0.,65532.,at);
    draft=std::make_shared<PlaylistBatch>(*clipboard);
    draft->prepare(p,{},true);
    // The track may have moved since the copy.
    const int rowDelta=studio.selectedTrack-(studio.track()->id==clipboard->clipboardTrack?clipboard->clipboardRow:clipboard->top);
    if(draft->place(p,at-draft->lo,rowDelta,overlap)){
        applyDraft();showBeat(at);
    }else studio.showStatus(explain(draft->problem));
    draft.reset();
}
void Arrangement::togglePartMute(){
    refreshSelection();if(parts.empty()||!editable(studio))return;
    auto& p=studio.project;
    const bool value=std::any_of(parts.begin(),parts.end(),[&](auto k){return !isMuted(p,k);});
    studio.checkpoint();
    for(auto [ti,ci]:parts){
        auto& t=p.tracks[ti];
        if(ci>=0)t.clips[ci].muted=value;
        else t.audioClips[-2-ci].muted=value;
    }
    studio.changed(true);
}
void Arrangement::unlink(){
    refreshSelection();if(!editable(studio))return;
    studio.checkpoint();
    for(auto [ti,ci]:parts)if(ci>=0)studio.project.tracks[ti].clips[ci].patternId.clear();
    for(auto& t:studio.project.tracks)patterns::validateLinks(t);
    studio.changed(true);
}
bool Arrangement::playlistShortcut(const KeyPress& k){
    if(studio.busy()||dynamic_cast<TextEditor*>(Component::getCurrentlyFocusedComponent()))return false;
    auto mods=k.getModifiers();
    if(gesture!=Drag::none){
        if(k.getKeyCode()==KeyPress::escapeKey){
            if(gesture==Drag::height)setRowHeight(downHeight,downRow);
            else{offset=downBeat;firstTrack=downRow;trackScroll.reset();resized();}
            if(gesture==Drag::time)timeSelection=previousTime;
            resetGesture();repaint();
        }
        return true;
    }
    const int code=k.getKeyCode();
    const bool shift=mods.isShiftDown(),cmd=mods.isCommandDown();
    const double position=studio.audio.position();
    if(!mods.isAltDown()&&!cmd&&!mods.isCtrlDown()){
        if(!shift&&(code=='M'||code=='S')&&studio.track()){
            const auto branch=folders21::collapsed(studio.project,studio.track()->folder);
            if(branch.isNotEmpty()){changeFolderFlag(branch,code=='S');return true;}
        }
        if(shift&&code=='R'){openArranger();return true;}
        if(shift&&code==KeyPress::F2Key){renameParts();return true;}
        if(code=='Z'){fitPlaylist(shift);return true;}
        if(code=='H'){selectParts(shift?Pick::linked:Pick::sameTrack);return true;}
        if(code=='I'&&!shift){selectParts(Pick::invert);return true;}
    }
    if(cmd&&shift&&!mods.isAltDown()&&code=='A'&&!timeSelection.isEmpty()){
        selectParts(Pick::inside);return true;
    }
    if(code==KeyPress::escapeKey&&!parts.empty()){
        const bool pattern=studio.inPatternMode();
        clearSelection();
        if(!pattern)settleParts({-1,-1},true);
        repaint();return true;
    }
    if(code==KeyPress::escapeKey&&(!timeSelection.isEmpty()||!selectedHeaders.empty())){
        clearSelection();repaint();return true;
    }
    if(!mods.isAltDown()&&!timeSelection.isEmpty()){
        if(!cmd&&(code==KeyPress::deleteKey||code==KeyPress::backspaceKey)){
            editTime(shift?Section::remove:Section::erase,position);return true;
        }
        if(cmd&&shift&&code=='I'){editTime(Section::insert,position);return true;}
        if(cmd&&!shift){
            if(code=='D'){editTime(Section::duplicate,position);return true;}
            if(code=='C'||code=='X'){editTime(code=='C'?Section::copy:Section::cut,position);return true;}
            if(code=='L'){editTime(Section::loop,position);return true;}
        }
    }
    if(mods.isAltDown()&&k.getKeyCode()=='M'&&!mods.isCommandDown()&&!mods.isShiftDown()){togglePartMute();return true;}
    if(!mods.isAnyModifierKeyDown()&&(code==KeyPress::deleteKey||code==KeyPress::backspaceKey)&&(!parts.empty()||studio.clip()||studio.audioClip())){
        refreshSelection();deleteParts();return true;
    }
    if(!mods.isCommandDown()||mods.isAltDown())return false;
    switch(k.getKeyCode()){
        case 'G':{
            auto ids=selectedHeaders;
            if(ids.empty()&&studio.track())ids.insert(studio.track()->id);
            if(shift)liftTracks(ids);else promptFolder(ids);
            return true;
        }
        case 'D':duplicateParts(shift,shift&&studio.inPatternMode());return true;
        case 'C':case 'X':
            if(shift)return false;
            copyParts(k.getKeyCode()=='X');return true;
        case 'V':
            if(songClipboard)editTime(Section::paste,position);else pasteParts(position,shift);
            return true;
        case 'A':
            if(shift)return false;
            clearSelection();
            for(int ti=0;ti<(int)studio.project.tracks.size();++ti){
                auto& t=studio.project.tracks[ti];
                for(int i=0;i<(int)t.clips.size();++i)parts.emplace(ti,i);
                for(int i=0;i<(int)t.audioClips.size();++i)parts.emplace(ti,-2-i);
            }
            if(!parts.empty())focusPart(*parts.begin());
            repaint();return true;
    }
    return false;
}
bool Arrangement::keyPressed(const KeyPress& k){
    return playlistShortcut(k)||studio.keyPressed(k);
}
void Arrangement::mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& w){
    if(gesture!=Drag::none||(w.deltaX==0&&w.deltaY==0))return;
    if(!std::isfinite(w.deltaX)||!std::isfinite(w.deltaY))return;
    if(e.mods.isCommandDown()){
        if(w.isInertial)return;
        horizontalSign=0;trackScroll.reset();
        zoom(std::exp(jlimit(-2.f,2.f,w.deltaY)*1.2),e.position.x);return;
    }
    if(e.mods.isAltDown()&&!e.mods.isShiftDown()&&w.deltaY!=0){
        if(w.isInertial)return;
        horizontalSign=0;trackScroll.reset();
        const int y=jlimit(0,jmax(0,rowsBottom()-rulerHeight-1),e.y-rulerHeight);
        const int anchor=firstTrack+y/rowHeight;
        heightWheel+=jlimit(-2.f,2.f,w.deltaY)*(w.isSmooth?50.:36.);
        const int delta=(int)heightWheel;
        heightWheel-=delta;
        if(delta){
            const int h=jlimit(36,100,rowHeight+delta);
            if(h!=rowHeight)setRowHeight(h,anchor-jmin(y/h,jmax(0,(getHeight()-rulerHeight-46)/h-1)));
        }
        return;
    }
    const double now=e.eventTime.toMilliseconds();
    const auto oldOffset=offset;const auto oldFirst=firstTrack;
    const bool horizontal=e.mods.isShiftDown()||std::abs(w.deltaX)>std::abs(w.deltaY);
    if(horizontal){
        // Resolve diagonal trackpad jitter in favour of the dominant axis.
        const float delta=std::abs(w.deltaX)>std::abs(w.deltaY)?w.deltaX:w.deltaY;
        const int sign=delta>0?1:-1;
        if(w.isInertial&&(sign!=horizontalSign||now<horizontalTime||now-horizontalTime>250))return;
        horizontalSign=sign;horizontalTime=now;trackScroll.reset();
        offset=jlimit(0.,65532.,offset-delta*12.);
    }else{
        if(!w.isInertial)horizontalSign=0;
        firstTrack=trackScroll.move(firstTrack,jmax(0,(int)rows.size()-visibleRows()),w.deltaY,w.isSmooth,w.isInertial,now);
    }
    if(offset==oldOffset&&firstTrack==oldFirst)return;
    if(offset!=oldOffset)manualScroll();
    updateHover25({-1,-1});
    resized();updateHover25(hit(e.position));repaint();
}

bool verifyPlaylistUpgrade(){
    using E=sections::Error;
    auto near=[](double x,double y){return std::abs(x-y)<1.e-6;};
    if(!near(followOffset(0,10,100),0)||!near(followOffset(7,10,8),0)||
       !near(followOffset(99,10,100),90)||!near(followOffset(1,10,100),0))return false;
    for(int frame=0;frame<1200;++frame){
        const double beat=4.+frame/30.;
        if(!near(followOffset(beat,10,100),beat-4.))return false;
    }
    Project p;p.bpm=120;p.meters={{4,3,4}};p.tempos={{4,60},{7,150}};
    p.markers={{1,"a"},{2,"b"},{5,"c"},{6,"d"}};p.loopEnd=8;p.rebuildTimeline();
    p.tracks.resize(3);
    auto& t=p.tracks[0];t.folder=p.tracks[2].folder="FX";p.collapsedFolders.insert("FX");
    t.automationClips.push_back({automation::level,0,8,false,{{0,.2f,.6f,2},{8,.8f,0,0}}});
    Clip c;c.start=0;c.length=8;c.patternId="shared";c.notes={{1,6,40,.7f,-.4f}};
    c.controls={{0,7,10},{1,64,127},{7,64,0},{8,7,90}};c.linearLanes.insert(7);
    t.clips.push_back(c);c.start=8;t.clips.push_back(c);
    // A long source covers both boundaries, and an overlapping clip is
    // entirely contained in the selected range. All edits are non-destructive.
    auto& audio=p.tracks[2];audio.instrument="audio";
    AudioClip region;region.start=0;region.sourceOffset=1;region.duration=10;
    region.stretchBeats=8;region.reversed=true;
    audio.audioClips.push_back(region);
    region.start=3;region.stretchBeats=1;region.duration=.5;
    audio.audioClips.push_back(region);
    SongClipboard copied;
    if(sections::copy(p,{2,6},copied)!=E::ok||copied.rows.size()!=2||copied.length!=4)return false;
    const auto& part=copied.rows.at(t.id).midi.front();
    if(part.patternId.isNotEmpty()||part.start!=0||part.length!=4||
       part.notes.size()!=1||part.notes.front().start!=0||part.notes.front().length!=4||
       part.notes.front().pan!=-.4f||part.controls.size()!=3||part.controls.front().value!=30||
       part.controls[1].value!=127||part.controls.back().value!=70)return false;
    const auto& sound=copied.rows.at(audio.id).audio;
    if(sound.size()!=2||!near(sound[0].duration,10.*3./5.4)||
       !near(sound[0].sourceOffset,1+10.*1.4/5.4)||sound[0].stretchBeats!=4||
       !sound[0].reversed||sound[0].fadeIn!=0||sound[0].fadeOut!=0)return false;
    Project removed;
    if(sections::splice(p,removed,{2,6},0)!=E::ok||removed.tracks[0].clips.size()!=3||
       removed.tracks[0].clips[1].start!=2||removed.tracks[0].clips[2].start!=4||
       removed.tracks[0].clips[2].patternId.isNotEmpty()||removed.tracks[2].audioClips.size()!=2||
       removed.tempoAt(2)!=60||removed.tempoAt(3)!=150||removed.meterAt(2).numerator!=3||
       removed.markers.size()!=2||removed.markers.back().beat!=2||removed.loopEnd!=4)return false;
    Project restored;
    if(sections::splice(removed,restored,{2,2},4,&copied)!=E::ok||
       restored.tracks[0].clips.size()!=4||restored.tracks[2].audioClips.size()!=4||
       restored.loopEnd!=8||restored.markers.size()!=4||restored.markers[1].name!="b")return false;
    for(double x:{0.,1.5,2.,4.,5.99,6.,7.3,8.,13.}){
        if(!near(restored.secondsAt(x),p.secondsAt(x))||restored.meterAt(x).numerator!=p.meterAt(x).numerator||
           !near(automation::at(restored.tracks[0],automation::level,x,-1),
                 automation::at(t,automation::level,x,-1)))return false;
    }
    Project duplicate;
    if(sections::splice(p,duplicate,{6,6},4,&copied)!=E::ok||
       duplicate.tempoAt(6)!=120||duplicate.tempoAt(8)!=60||duplicate.tempoAt(11)!=150||
       duplicate.markers.size()!=6||duplicate.loopEnd!=12||duplicate.tracks[2].audioClips.size()!=5)return false;
    Project clear;
    if(sections::splice(p,clear,{2,6},0,nullptr,true)!=E::ok||
       clear.loopEnd!=8||clear.tracks[0].clips[1].start!=6||clear.markers.size()!=4||
       clear.tempos.size()!=2||clear.tracks[2].audioClips.size()!=2)return false;
    Project blank;
    if(sections::splice(p,blank,{1,1},4)!=E::ok||blank.tracks[0].clips[1].start!=5||
       blank.tempoAt(7)!=120||blank.tempoAt(8)!=60||blank.markers.front().beat!=5)return false;
    auto deleted=p;deleted.tracks.pop_back();
    if(sections::splice(deleted,blank,{1,1},4,&copied)!=E::missing||
       sections::splice(p,blank,{65532,65532},8)!=E::range||
       sections::splice(p,blank,{1.003,1.003},4)!=E::shortPart)return false;
    if(sections::visibleTracks(p)!=std::vector<int>{0,1})return false;
    const auto id=t.id,b=audio.id;
    if(sections::moveTracks(p,{id,b},3,id)!=1||p.tracks[1].id!=id||p.tracks[2].id!=b||
       sections::visibleTracks(p)!=std::vector<int>{0,1})return false;
    p.collapsedFolders.clear();
    return sections::visibleTracks(p).size()==3&&p.tracks[1].clips[0].patternId=="shared";
}

// Deterministic model checks use data only and never create an audio device.
bool verifyPlaylistEditing(){
    using Parts=patterns::Parts;
    if(draggedHeight(54,3,12)!=58||draggedHeight(54,3,-12)!=50||
       draggedHeight(54,1,220)!=100||draggedHeight(54,1,-100)!=36||
       scrollDirection(32,32,30,600)!=0||scrollDirection(603,580,30,600)!=1||
       scrollDirection(35,570,30,600)!=-1||scrollDirection(60,580,30,600)!=0)return false;
    {
        Project song;
        song.bpm=110;
        song.tempos={{4,90},{7,105}};
        song.meters={{4,3,4},{7,4,4}};
        song.markers={{7,"Outro",5},{0,"Intro",0},{4,"B",3}};
        song.loopStart=4;song.loopEnd=7;song.loop=true;
        song.rebuildTimeline();
        song.tracks.resize(2);
        auto& track=song.tracks[0];
        Clip a;a.name="A";a.length=4;a.patternId="repeat";a.controls={{0,10,63}};
        Clip b;b.name="B";b.start=4;b.length=3;b.controls={{1,64,127}};
        auto c=a;c.start=7;
        track.clips={a,b,c};
        auto& sound=song.tracks[1];sound.instrument="audio";
        AudioClip clip;clip.name="FX";clip.start=4;clip.duration=.125;
        sound.audioClips={clip};
        song.master.automationClips.push_back({automation::level,4,3,false,{{0,.2f},{3,.6f}}});
        const auto ordered=arrangeRows(song);
        if(ordered.size()!=3||ordered[0].mark.name!="Intro"||ordered[1].source!=2||
           ordered[1].span()!=Range<double>(4.,7.)||ordered[2].end!=11.)return false;
        const auto names=numberedNames(song,{{0,0},{0,1},{1,-2}},"Orbit");
        if(names.size()!=4||names.at({0,0})!="Orbit 01"||names.at({0,2})!="Orbit 01"||
           names.at({0,1})!="Orbit 02"||names.at({1,-2})!="Orbit 03")return false;
        Project moved;
        if(sections::exchange(song,moved,0,4,7)!=sections::Error::ok)return false;
        const auto& clips=moved.tracks[0].clips;
        if(clips.size()!=3||clips[0].name!="B"||clips[0].start!=0||clips[0].controls!=b.controls||
           clips[1].name!="A"||clips[1].start!=3||clips[1].patternId!="repeat"||
           clips[2].start!=7||clips[2].patternId!="repeat"||
           moved.tempoAt(0)!=90||moved.tempoAt(3)!=110||moved.tempoAt(7)!=105||
           moved.barLength(0)!=3||moved.barLength(3)!=4||moved.markers[0].colour!=3||
           moved.markers[1].name!="Intro"||moved.markers[1].beat!=3||
           moved.loopStart!=0||moved.loopEnd!=3||moved.tracks[1].audioClips.front().start!=0||
           moved.master.automationClips.front().start!=0)return false;
        Project restored;
        if(sections::exchange(moved,restored,0,3,7)!=sections::Error::ok||
           restored.tracks.front().clips!=track.clips||restored.loopStart!=4||restored.loopEnd!=7||
           restored.markers.at(1).colour!=3||restored.master.automationClips!=song.master.automationClips)return false;
        SongClipboard data;
        if(sections::copy(moved,{0,3},data)!=sections::Error::ok||data.markers.front().colour!=3)return false;
        if(sections::exchange(moved,restored,0,0,3)!=sections::Error::range||
           sections::exchange(moved,restored,0,.001,3)!=sections::Error::shortPart)return false;
    }
    {
        // Shared time axis, non-contiguous displayed rows, and coincident
        // link IDs across tracks. No audio device or MIDI events required.
        Project song;song.bpm=120;song.tempos={{4,60}};song.rebuildTimeline();
        song.tracks.resize(4);
        Clip first;first.start=1;first.length=3;first.patternId="same";
        auto second=first;second.start=5;
        song.tracks[0].clips={first,second};
        song.tracks[1].clips={first};
        song.tracks[2].clips={first};
        song.tracks[3].instrument="audio";
        AudioClip audio;audio.start=3;audio.duration=1.5;
        song.tracks[3].audioClips.push_back(audio);
        const std::vector<int> visible{0,2,3};
        using In=edit::Inclusion;
        auto choose=[&](Pick pick,Parts set,Range<double> range={},In how=In::touch){
            return matchingParts(song,visible,set,{},0,pick,range,how);
        };
        if(choose(Pick::linked,{{0,1}})!=Parts{{0,0},{0,1}}||
           choose(Pick::linked,{{3,-2}})!=Parts{}||
           choose(Pick::sameTrack,{{0,1},{3,-2}})!=Parts{{0,0},{0,1},{3,-2}}||
           matchingParts(song,visible,{}, {song.tracks[2].id},0,Pick::sameTrack,{},In::touch)!=Parts{{2,0}}||
           choose(Pick::invert,{{0,0},{1,0}})!=Parts{{0,1},{2,0},{3,-2}}||
           choose(Pick::inside,{},{4.,5.})!=Parts{{3,-2}}||
           choose(Pick::inside,{},{2.,4.},In::start)!=Parts{{3,-2}}||
           choose(Pick::inside,{},{2.,4.},In::enclosed)!=Parts{}||
           choose(Pick::inside,{},{3.,5.},In::enclosed)!=Parts{{3,-2}})return false;
        Parts picked{{0,0},{2,0}};
        pickOne(picked,{0,0},edit::Marquee::toggle);
        pickOne(picked,{3,-2},edit::Marquee::add);
        pickOne(picked,{2,0},edit::Marquee::subtract);
        if(picked!=Parts{{3,-2}})return false;
        for(const Range<double> range:{Range<double>{0.,65536.},{65535.,65536.},{8.,8.25},{4.,512.}}){
            auto fit=fitBeats(range,660);
            if(fit.width<=0||fit.width>240||fit.offset<0||fit.offset>range.getStart()||
               fit.offset+660/fit.width+1.e-7<range.getEnd())return false;
        }
    }
    Project p;p.bpm=120;p.tracks.resize(5);
    for(int i:{3,4})p.tracks[i].instrument="audio";
    Clip a;a.start=1;a.length=4;a.muted=true;a.patternId="linked";
    a.notes.push_back({1,1,60,.65f});a.controls.push_back({.5,1,72});
    Clip b=a;b.start=6;b.muted=false;
    p.tracks[0].clips={a,b};
    Clip c;c.start=2;c.length=2;
    p.tracks[1].clips={c};
    Parts pair{{0,0},{1,0}};
    PlaylistBatch move(p,pair);move.prepare(p,pair,false);
    if(move.place(p,1,2,false)||move.problem!=PlaylistBatch::Problem::type)return false;
    if(move.place(p,5,0,false)||move.problem!=PlaylistBatch::Problem::collision)return false;
    if(!move.place(p,5,0,true)||!move.place(p,0,1,false))return false;
    const auto& preview=previewAnchor(move,{1,0});
    if(preview.target!=2||preview.at!=2||preview.length!=2||p.tracks[1].clips[0]!=c)return false;
    if(move.commit(p)!=Parts{{1,0},{2,0}}||p.tracks[0].clips.size()!=1||
       p.tracks[0].clips[0].patternId.isNotEmpty()||p.tracks[1].clips[0].patternId.isNotEmpty()||
       !p.tracks[1].clips[0].muted||p.tracks[1].clips[0].notes!=a.notes||p.tracks[2].clips[0]!=c)return false;
    // The clipboard snapshot must survive deletion and remain independent.
    move.prepare(p,{},true);
    if(move.place(p,0,1,false)||!move.place(p,0,1,false,nullptr,true))return false;
    if(move.items[0].at!=5||move.commit(p)!=Parts{{1,1},{2,1}}||p.tracks[2].clips[1].start!=6)return false;
    auto original=p.tracks[0].clips;
    p.tracks[0].clips={a,b};
    Parts linked{{0,0},{0,1}};
    PlaylistBatch trim(p,linked);trim.prepare(p,linked,false);
    if(!trim.trimMidi(p,true,3,false)||trim.edgeDelta!=.5||trim.commit(p,true)!=linked)return false;
    for(const auto& part:p.tracks[0].clips)
        if(part.controls[0].beat!=0||part.notes[0].start!=.5||part.length!=3.5||part.patternId!="linked")return false;
    PlaylistBatch tail(p,linked);tail.prepare(p,linked,false);
    if(!tail.trimMidi(p,false,-3,false)||tail.commit(p)!=linked||p.tracks[0].clips.front().length!=1.5)return false;
    p.tracks[0].clips=original;
    Project blank;blank.tracks.resize(2);
    auto& destination=blank.tracks[1];
    Clip placeholder=a;
    placeholder.patternId.clear();placeholder.muted=false;placeholder.notes.clear();placeholder.controls.clear();
    placeholder.name=destination.name+" 01";destination.clips={placeholder};
    blank.tracks[0].clips={a};
    Parts one{{0,0}};
    PlaylistBatch fill(blank,one);fill.prepare(blank,one,true);
    if(!fill.place(blank,0,1,false)||fill.commit(blank)!=Parts{{1,0}}||
       destination.clips.size()!=1||destination.clips.front().notes!=a.notes||fill.place(blank,0,1,false))return false;
    AudioClip audio;audio.start=0;audio.sourceOffset=.5;audio.duration=2;audio.reversed=true;audio.muted=true;
    AudioClip audio2=audio;audio2.start=6;
    p.tracks[3].audioClips={audio,audio2};
    Parts audioParts{{3,-2},{3,-3}};
    PlaylistBatch sound(p,audioParts);sound.prepare(p,audioParts,false);
    if(sound.place(p,0,-1,false)||!sound.place(p,1,1,false))return false;
    if(sound.commit(p)!=Parts{{4,-2},{4,-3}}||!p.tracks[3].audioClips.empty())return false;
    auto& dest=p.tracks[4].audioClips;
    if(dest.size()!=2||dest[0].start!=7||dest[1].start!=1||!dest[0].muted||!dest[0].reversed)return false;
    Parts slice{{4,-3}};
    PlaylistBatch right(p,slice);right.prepare(p,slice,false);
    if(!right.trimSound(p,false,-2,false,5)||right.commit(p,false,5)!=slice||
        dest.back().sourceOffset!=1.5||dest.back().duration!=1)return false;
    PlaylistBatch extend(p,slice);extend.prepare(p,slice,false);
    if(!extend.trimSound(p,false,2,false,5)||extend.commit(p,false,5)!=slice||
        dest.back().sourceOffset!=.5||dest.back().duration!=2)return false;
    return true;
}
}
