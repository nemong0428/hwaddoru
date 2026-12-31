#include "Studio.h"
#include "DrumOutputs.h"
#include "Patterns.h"

namespace hw {
using namespace juce;
namespace {
using namespace studio_ui;
String ko(const char* v){return String::fromUTF8(v);}
String timeText(double seconds){
    const auto ms=(juce::int64)std::llround(seconds*1000);
    return String(ms/60000).paddedLeft('0',2)+":"+String(ms/1000%60).paddedLeft('0',2)+"."+String(ms%1000).paddedLeft('0',3);
}
}
Range<double> Studio::selectedBeats()const{
    double lo=1e100,hi=0;
    auto read=[&](patterns::Part k){
        if(!patterns::valid(project,k))return;
        const double start=patterns::start(project,k);
        lo=jmin(lo,start);hi=jmax(hi,start+patterns::length(project,k));
    };
    if(!arrangement.parts.empty())for(auto k:arrangement.parts)read(k);
    else if(selectedClip>=0)read({selectedTrack,selectedClip});
    else if(selectedAudio>=0)read({selectedTrack,-2-selectedAudio});
    return hi>lo?Range<double>(lo,hi):Range<double>();
}
class ExportDialog final : public Component {
    Studio& studio;
    ComboBox mode,region,rate,bits;
    TextButton wav{"WAV"},flac{"FLAC"},mp3{"MP3"},go{ko("저장 위치 선택…")},cancel{ko("취소")};
    int format=1;
    uint64_t revision;
    std::vector<Range<double>> regions;
    void addRange(String name,Range<double> range){
        regions.push_back(range);region.addItem(name,(int)regions.size());
    }
    Range<double> range()const{
        int selected=region.getSelectedItemIndex();
        return isPositiveAndBelow(selected,(int)regions.size())?regions[selected]:Range<double>{};
    }
    void formatChanged(int which){
        format=which;
        wav.setToggleState(which==1,dontSendNotification);
        flac.setToggleState(which==2,dontSendNotification);
        mp3.setToggleState(which==3,dontSendNotification);
        rate.setItemEnabled(96000,which!=3);
        if(which==3&&rate.getSelectedId()==96000)rate.setSelectedId(48000,dontSendNotification);
        bits.setVisible(which!=3);repaint();
    }
    void done(bool save){
        if(save&&revision!=studio.revision()){
            studio.showStatus(ko("프로젝트가 바뀌었습니다. 내보낼 구간을 다시 확인하세요."));
            MessageManager::callAsync([s=Component::SafePointer<Studio>(&studio)]{if(s)s->exportAudio();});
            return;
        }
        const auto r=range();
        const int outputMode=mode.getSelectedId();
        if(save){
            studio.exportMp3=format==3;studio.exportFlac=format==2;
            studio.exportRate=rate.getSelectedId();studio.exportBits=bits.getSelectedId();
        }
        MessageManager::callAsync([s=Component::SafePointer<Studio>(&studio),dialog=Component::SafePointer<ExportDialog>(this),save,r,outputMode]{
            auto* window=s?s->settingsWindow.holding(dialog):nullptr;
            if(!window)return;
            s->settingsWindow.close(window);
            if(save)s->beginRender(outputMode==4?"drums":outputMode==3?"buses":outputMode==2?"stems":"mix",r);
        });
    }
public:
    explicit ExportDialog(Studio& s,bool stems=false):studio(s),revision(s.revision()){
        setWantsKeyboardFocus(true);
        for(auto* c:{&mode,&region,&rate,&bits}){
            addAndMakeVisible(c);
            c->onChange=[this]{repaint();};
        }
        for(auto* b:{&wav,&flac,&mp3,&go,&cancel}){
            addAndMakeVisible(b);b->setWantsKeyboardFocus(false);
        }
        mode.addItem(ko("전체 믹스"),1);mode.addItem(ko("트랙별 스템"),2);
        mode.addItem(ko("Bus별 스템"),3);
        mode.setItemEnabled(2,std::any_of(s.project.tracks.begin(),s.project.tracks.end(),[](const auto& t){return !t.reference;}));
        mode.setItemEnabled(3,std::any_of(s.project.tracks.begin(),s.project.tracks.end(),[](const auto& t){return !t.reference;}));
        mode.addItem(ko("드럼 개별 채널"),4);
        mode.setItemEnabled(4,!drumOut::stems(s.project).empty());
        mode.setSelectedId(stems?2:1,dontSendNotification);
        addRange(ko("곡 전체 · 잔향 포함"),{});
        addRange(ko("루프 구간"),{s.project.loopStart,s.project.loopEnd});
        if(!s.arrangement.selectionBeats().isEmpty())addRange(ko("눈금 선택 범위"),s.arrangement.selectionBeats());
        if(!s.selectedBeats().isEmpty())addRange(ko("선택 파트 범위"),s.selectedBeats());
        if(s.inPatternMode()&&s.clip())addRange(ko("현재 패턴"),{s.clip()->start,s.clip()->start+s.clip()->length});
        auto markers=s.project.markers;
        std::stable_sort(markers.begin(),markers.end(),[](auto& a,auto& b){return a.beat<b.beat;});
        for(size_t i=0;i<markers.size();++i){
            auto end=i+1<markers.size()?markers[i+1].beat:s.project.endBeat(false);
            if(end>markers[i].beat)addRange(ko("마커  ·  ")+markers[i].name,{markers[i].beat,end});
        }
        region.setSelectedId(1,dontSendNotification);
        for(auto sr:{44100,48000,96000})rate.addItem(String(sr/1000.,sr==44100?1:0)+" kHz",sr);
        rate.setSelectedId((int)s.exportRate,dontSendNotification);
        for(int b:{16,24})bits.addItem(String(b)+" bit",b);
        bits.setSelectedId(s.exportBits,dontSendNotification);
        wav.onClick=[this]{formatChanged(1);};flac.onClick=[this]{formatChanged(2);};mp3.onClick=[this]{formatChanged(3);};
        formatChanged(s.exportMp3?3:(s.exportFlac?2:1));
        go.setColour(TextButton::buttonColourId,accent);go.setColour(TextButton::textColourOffId,bg);
        go.onClick=[this]{done(true);};cancel.onClick=[this]{done(false);};
        go.setEnabled(!s.project.tracks.empty());
        setSize(612,414);
    }
    void resized()override{
        const int w=getWidth()-164;mode.setBounds(140,62,w,32);region.setBounds(140,106,w,32);
        const int col=(w-12)/3;
        wav.setBounds(140,165,col,31);flac.setBounds(146+col,165,col,31);mp3.setBounds(152+2*col,165,col,31);
        rate.setBounds(140,208,(w-8)/2,32);bits.setBounds(rate.getRight()+8,208,(w-8)/2,32);
        go.setBounds(getWidth()-190,getHeight()-53,166,33);cancel.setBounds(go.getX()-98,go.getY(),88,33);
    }
    void paint(Graphics& g)override{
        auto text=[&](String title,Rectangle<int> rect,Colour colour=ink,int size=15){
            g.setColour(colour);g.setFont(FontOptions((float)size));g.drawText(displayText(title),rect,Justification::centredLeft,true);
        };
        g.fillAll(bg);g.setColour(panel);g.fillRect(0,0,getWidth(),46);
        text(studio.project.title,{24,6,getWidth()-160,34},ink,17);
        text(String((int)std::count_if(studio.project.tracks.begin(),studio.project.tracks.end(),[](const auto& t){return !t.reference;}))+ko(" 트랙"),{getWidth()-112,6,98,34},muted);
        for(auto item:std::initializer_list<std::pair<int,String>>{{62,ko("출력")},{106,ko("구간")},{165,ko("형식")},{208,ko("해상도")}})
            text(item.second,{24,item.first,110,32},keyWhite);
        if(format==3)text("VBR   V2",{rate.getRight()+18,208,170,32});
        const auto r=range();const auto& project=studio.project;
        double start=project.secondsAt(r.getStart()),end=project.secondsAt(r.isEmpty()?project.endBeat(false):r.getEnd());
        g.setColour(line);g.drawHorizontalLine(257,24,getWidth()-24);
        auto duration=timeText(start)+ko("   —   ")+timeText(end)+"       "+ko("길이   ")+timeText(end-start);
        text(duration,{24,269,getWidth()-48,26},accent);
        text(mode.getSelectedId()==4?ko("채널 FX까지 담습니다. 키트 스템과 함께 쓰면 같은 소리가 두 번 합쳐집니다."):
            mode.getSelectedId()==3?ko("Direct · Bus · Reverb를 따로 저장합니다. Master FX는 제외됩니다."):
            mode.getSelectedId()==2?ko("트랙마다 한 파일로 저장합니다. Master FX는 제외됩니다."):
            ko("현재 믹서와 Master FX 설정이 반영됩니다."),{24,297,getWidth()-48,22},ink,14);
        text(r.isEmpty()?ko("곡이 끝난 후 남는 잔향을 최대 30초까지 담습니다."):
            ko("선택한 시간만 저장합니다. 구간 끝에서 잔향을 자릅니다."),{24,320,getWidth()-48,22},keyWhite,14);
    }
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()==KeyPress::escapeKey){done(false);return true;}
        if(k.getKeyCode()==KeyPress::returnKey&&go.isEnabled()){done(true);return true;}
        return false;
    }
};
Component* makeExportDialog(Studio& s,bool stems){return new ExportDialog(s,stems);}
void Studio::exportAudio(){showExportDialog(false);}
void Studio::showExportDialog(bool stems){
    if(exporting||audio.isRecording()||audio.midiRecording())return;
    openUtility(String::fromUTF8("오디오 내보내기"),makeExportDialog(*this,stems));
    settingsWindow->setResizable(false,false);settingsWindow->getContentComponent()->grabKeyboardFocus();
}
}
