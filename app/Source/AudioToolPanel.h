#pragma once
#include "PixelIcons.h"
#include "AudioTools12.h"
#include "Editors.h"

namespace hw::cliptools {
using namespace studio_ui;
inline String ko(const char* s){return String::fromUTF8(s);}

// The full-file thumbnails are coarse when zooming into a long recording.
// Build one signed min/max pair per visible column off the message thread.
// Keep the previous low-resolution overview available while scrolling.
class WaveDetail {
    struct Request {
        std::shared_ptr<const AudioAsset> asset;
        int start=0,frames=0,columns=0;
        bool operator==(const Request&)const=default;
    };
    struct Scan {
        Request request;
        std::atomic<bool> cancel{false},done{false};
        std::vector<Range<float>> envelope;
        bool read(){
            const auto& [asset,start,count,columns]=request;
            if(!asset||columns<=0||count<=0)return false;
            envelope.resize((size_t)columns);
            // Size each read in whole columns to keep boundary extrema.
            const int batch=jmax(1,(int)(int64_t(scanFrames)*columns/count));
            auto frame=[&](int col){return (int)(int64_t(col)*count/columns);};
            AudioBuffer<float> data;
            for(int left=0;left<columns;left+=batch){
                const int right=jmin(left+batch,columns),offset=frame(left);
                if(cancel||!asset->readRegion(start+offset,frame(right)-offset,data))return false;
                for(int col=left;col<right;++col){
                    const int begin=frame(col)-offset,n=frame(col+1)-frame(col);
                    float lo=0,hi=0;
                    for(int ch=0;ch<data.getNumChannels();++ch){
                        auto limits=data.findMinMax(ch,begin,n);
                        lo=jmin(lo,limits.getStart());hi=jmax(hi,limits.getEnd());
                    }
                    envelope[(size_t)col]={lo,hi};
                }
            }
            return true;
        }
    };
    Request requested;
    std::shared_ptr<Scan> pending;
    bool displayed=false;
    int ticks=0;
public:
    ~WaveDetail(){clear();}
    void clear(){
        if(pending)pending->cancel=true;
        pending.reset();requested={};displayed=false;ticks=0;
    }
    bool poll(ThreadPool& pool,const std::shared_ptr<const AudioAsset>& asset,double from,double length,int width){
        if(!asset||!asset->stream||width<1||length<=0){clear();return false;}
        int start=jlimit(0,asset->frames()-1,(int)std::floor(from*asset->sampleRate));
        int count=jlimit(1,asset->frames()-start,(int)std::ceil((from+length)*asset->sampleRate)-start);
        const int columns=jmin(width,count,8192);
        if(double(count)/columns>=double(asset->frames())/asset->peaks.size()||
           count==asset->frames()){clear();return false;}
        Request target{asset,start,count,columns};
        if(requested!=target){clear();requested=target;return false;}
        if(!pending){
            if(++ticks<2)return false;
            pending=std::make_shared<Scan>();pending->request=target;
            pool.addJob([job=pending]{
                bool ok=false;
                try{if(!job->cancel)ok=job->read();}catch(...){}
                if(!ok)job->envelope.clear();
                job->done=true;
            });
        }
        if(displayed||!pending->done.load())return false;
        displayed=true;return true;
    }
    void draw(Graphics& g,const AudioAsset& a,Rectangle<float> bounds,double from,double length,Colour tint,bool reverse)const{
        if(!displayed||!pending||requested.asset.get()!=&a||pending->envelope.empty()||
           from*a.sampleRate<requested.start-1.e-5||
           (from+length)*a.sampleRate>requested.start+requested.frames+1.e-5){
            drawWave(g,a,bounds,from,length,tint,reverse);return;
        }
        if(bounds.getWidth()<1||length<=0)return;
        const auto region=g.getClipBounds().getIntersection(bounds.getSmallestIntegerContainer());
        const float mid=bounds.getCentreY(),radius=.475f*bounds.getHeight();
        const auto& bins=pending->envelope;
        g.setColour(tint);
        for(int x=region.getX();x<region.getRight();++x){
            const double px=reverse?bounds.getRight()-x-1:x-bounds.getX();
            const double pos=from*a.sampleRate-requested.start+px*length*a.sampleRate/bounds.getWidth();
            const auto& range=bins[(size_t)jlimit(0,requested.columns-1,(int)(pos*requested.columns/requested.frames))];
            g.drawVerticalLine(x,mid-jmin(1.f,range.getEnd())*radius-.5f,mid-jmax(-1.f,range.getStart())*radius+.5f);
        }
    }
};

class ToolPanel final:public Component,private Timer {
public:
    enum Mode { basic, timing, takes };
private:
    Studio& studio;
    Mode mode=basic;
    int trackIndex=-1,partIndex=-1;
    String trackId,message;
    uint64_t revision=0;
    AudioClip base;
    std::shared_ptr<const AudioAsset> asset;
    std::vector<Lane> lanes;
    Pins pins;
    Cuts cuts{{}};
    struct History {Pins pins;Cuts cuts;};
    std::vector<History> past,future;
    int scroll=0,dragLane=-1,dragPin=-1,soloLane=-1;
    double cursor=0,anchor=0,playStart=0,outputRate=0;
    bool activeDrag=false;
    History before;
    Range<double> visible{0.,1.};
    TextButton play{ko("미리 듣기")},reset{ko("초기화")},undo{ko("실행 취소")},apply;
    TextButton prev{"<"},next{">"},slice{"Slice"},toPins{ko("마커로")};
    TextButton up{ko("위로")},down{ko("아래로")},minus{"-"},plus{"+"},fit{ko("전체")};
    ToggleButton snap{"Snap"},mute{ko("원본 트랙 음소거")};
    Slider sensitivity,blend;
    struct Scan {
        std::atomic<bool> cancel{false},done{false};
        std::vector<Onset> onsets;
    };
    struct Preview {
        std::atomic<bool> cancel{false},done{false};
        AudioBuffer<float> buffer;
        bool success=false;
    };
    ThreadPool pool{1};
    WaveDetail detail;
    std::vector<std::unique_ptr<WaveDetail>> takeDetails;
    bool awaitingOverview=false;
    int overviewTick=0;
    std::shared_ptr<Scan> job;
    std::shared_ptr<Preview> audition;
    std::vector<double> hits;
    uint64 token=0;
    static constexpr int laneH=56;
    int rowCount()const{return jmax(1,(getHeight()-175)/laneH);}
    int left()const{return mode==timing?22:145;}
    Rectangle<float> grid()const{return {(float)left(),112.f,float(getWidth()-left()-22),mode==timing?(float)getHeight()-178.f:float(rowCount()*laneH)};}
    double at(float x)const{return jlimit(visible.getStart(),visible.getEnd(),visible.getStart()+visible.getLength()*(x-grid().getX())/grid().getWidth());}
    float xAt(double f)const{return grid().getX()+grid().getWidth()*(float)((f-visible.getStart())/visible.getLength());}
    bool ready()const{
        const auto* c=studio.audioClip();const auto* t=studio.track();
        return asset&&c&&t&&t->id==trackId&&studio.selectedTrack==trackIndex&&studio.selectedAudio==partIndex&&
            revision==studio.revision()&&!studio.busy()&&!studio.audio.isRecording()&&!studio.audio.midiRecording();
    }
    void status(String text){message=text;repaint();}
    void stop(){
        if(audition)audition->cancel=true;
        audition.reset();
        if(token)studio.audio.stopSamplePreview(token);
        token=0;soloLane=-1;play.setButtonText(ko("미리 듣기"));repaint();
    }
    void clear(){
        stop();
        detail.clear();takeDetails.clear();awaitingOverview=false;
        if(job)job->cancel=true;
        job.reset();scanShown=false;hits.clear();cuts={{}};pins.clear();lanes.clear();asset.reset();
        past.clear();future.clear();visible={0.,1.};cursor=0;scroll=0;
        activeDrag=false;dragLane=dragPin=-1;message.clear();
    }
    void commitGesture(){
        if(pins!=before.pins||cuts!=before.cuts){
            past.push_back(before);
            if(past.size()>64)past.erase(past.begin());
            future.clear();
        }
        updateButtons();
    }
    void step(bool redo){
        if(activeDrag)return;
        auto& from=redo?future:past;auto& to=redo?past:future;
        if(from.empty())return;
        stop();to.push_back({pins,cuts});pins.swap(from.back().pins);cuts.swap(from.back().cuts);
        from.pop_back();message.clear();updateButtons();
    }
    void updateButtons(){
        const bool available=ready();
        const bool markers=available&&!hits.empty();
        for(auto* b:{&prev,&next,&slice,&toPins})b->setEnabled(markers);
        toPins.setEnabled(markers&&hits.size()<=256);
        undo.setEnabled(!past.empty());reset.setEnabled(!past.empty()||!pins.empty()||cuts!=Cuts{{}});
        apply.setEnabled(available&&(mode==timing?!pins.empty():lanes.size()>1&&studio.project.tracks.size()<limits21::tracks));
        play.setEnabled(available);
        up.setEnabled(scroll>0);down.setEnabled(scroll+rowCount()<(int)lanes.size());
        repaint();
    }
    void updateHits(){
        if(!job||!job->done.load())return;
        hits=filter(job->onsets,sensitivity.getValue(),base.duration);updateButtons();
    }
    void findLanes(){
        const auto& p=studio.project;
        const auto& t=p.tracks[(size_t)trackIndex];
        lanes.push_back({trackIndex,t.name,base,asset,0,1});
        // The base always supplies gaps. Other takes are selectable only
        // within their own overlap, including incomplete recording passes.
        for(int i=0;i<(int)p.tracks.size()&&lanes.size()<limits21::tracks;++i){
            auto& other=p.tracks[i];
            if(i==trackIndex||other.reference||other.instrument!="audio"||other.frozenFile.isNotEmpty()||
               other.folder!=t.folder)continue;
            for(const auto& c:other.audioClips){
                const double first=jmax(0.,fractionAt(p,base,c.start)),last=jmin(1.,fractionAt(p,base,endOf(p,c)));
                if(first>=last||(last-first)*span(p,base)<.002)continue;
                auto a=studio.audio.asset(c.file);if(!a||!validFileRegion(p,c,*a))continue;
                auto title=other.name;
                if(other.audioClips.size()>1)title+=ko("  ·  ")+c.name;
                lanes.push_back({i,title,c,a,first,last});
                if(lanes.size()==limits21::tracks)break;
            }
        }
        mute.setToggleState(t.folder.startsWith("Takes "),dontSendNotification);
        for(const auto& lane:lanes)
            takeDetails.emplace_back(lane.asset->stream?std::make_unique<WaveDetail>():nullptr);
        if(lanes.size()<2)message=ko("같은 폴더에서 시간이 겹치는 다른 Audio 트랙을 찾지 못했습니다.");
        if(p.tracks.size()>=limits21::tracks)message=ko("새 Comp 트랙을 만들려면 트랙 수를 ")+String(limits21::tracks)+ko("개 미만으로 줄이세요.");
    }
    void load(){
        clear();
        auto* t=studio.track();auto* c=studio.audioClip();
        revision=studio.revision();trackIndex=studio.selectedTrack;partIndex=studio.selectedAudio;trackId=t?t->id:String();
        if(c&&t){
            base=*c;asset=studio.audio.asset(c->file);
            if(!asset||!validFileRegion(studio.project,*c,*asset)){asset.reset();message=ko("파일이나 파트 길이를 확인하세요.");}
            else if(t->frozenFile.isNotEmpty()||t->reference||t->instrument!="audio"){
                asset.reset();message=ko("Freeze와 레퍼런스를 해제한 Audio 트랙에서 편집하세요.");
            }
        }
        if(asset&&mode==timing){
            job=std::make_shared<Scan>();
            pool.addJob([task=job,source=asset,clip=base]{
                try{if(!task->cancel)task->onsets=detect(*source,clip,task->cancel);}catch(...){task->onsets.clear();}
                task->done=true;
            });
        }else if(asset&&mode==takes)findLanes();
        awaitingOverview=(asset&&!asset->thumbnailReady())||
            std::any_of(lanes.begin(),lanes.end(),[](auto& lane){return !lane.asset->thumbnailReady();});
        updateButtons();
    }
    void moveCursor(double f){
        stop();cursor=jlimit(0.,1.,f);
        if(!visible.contains(cursor)){
            const double len=visible.getLength(),start=jlimit(0.,1.-len,cursor-len*.5);
            visible={start,start+len};
        }
        studio.audio.seek(beatAt(studio.project,base,cursor));repaint();
    }
    void jump(bool forward){
        if(!ready()||hits.empty())return;
        auto f=mapFraction(pins,cursor,true);
        auto at=forward?std::upper_bound(hits.begin(),hits.end(),f+1.e-7):std::lower_bound(hits.begin(),hits.end(),f-1.e-7);
        if(forward){if(at==hits.end())at=hits.begin();}
        else{if(at==hits.begin())at=hits.end();--at;}
        moveCursor(mapFraction(pins,*at));
    }
    void useHits(){
        if(hits.empty()||hits.size()>256||!ready())return;
        stop();before={pins,cuts};pins.clear();
        for(auto hit:hits)pins.push_back({hit,hit});
        commitGesture();
    }
    bool plan(Pieces& out,bool slicing=false){
        if(!ready())return false;
        bool ok=false;
        if(mode==takes)ok=comp(studio.project,lanes,cuts,blend.getValue()*.001,out);
        else{
            Pins edits=pins;
            if(slicing){
                if(!pins.empty()){status(ko("Slice를 사용하려면 먼저 편집 중인 Warp 마커를 적용하거나 초기화하세요."));return false;}
                for(auto f:hits)edits.push_back({f,f});
            }
            if(edits.size()+studio.track()->audioClips.size()>2048){
                status(ko("파트 한도를 넘습니다. 감도를 낮춰 보세요."));return false;
            }
            ok=warp(studio.project,base,edits,out);
        }
        if(!ok){
            status(mode==timing?ko("구간이 너무 짧거나 많이 늘어났습니다. 마커 간격과 이동량을 조절하세요."):
                    ko("구간이 너무 짧습니다. 경계를 몇 ms 옮겨 보세요."));return false;
        }
        double renderBytes=0;
        for(auto& c:out){
            auto data=studio.audio.asset(c.file);
            if(!data||!validFileRegion(studio.project,c,*data)){status(ko("파일이나 Time Stretch 길이를 확인하세요."));return false;}
            if(c.needsStretch())
                renderBytes+=span(studio.project,c)*data->sampleRate*data->channels()*sizeof(float);
        }
        if(renderBytes>256.*1024*1024){status(ko("편집 범위가 큽니다. 짧은 파트로 나눠 주세요."));return false;}
        return true;
    }
    void commit(bool slicing){
        if(!ready()||activeDrag)return;
        stop();Pieces result;
        if(!plan(result,slicing))return;
        auto& p=studio.project;
        if(mode==takes){
            if(p.tracks.size()>=limits21::tracks)return;
            Track output;
            output.instrument="audio";output.name=ko("Comp  ·  ")+studio.track()->name;
            output.colour=trackColour((int)p.tracks.size());output.space=0;
            output.gain=studio.track()->gain;output.pan=studio.track()->pan;
            output.audioClips=std::move(result);
            studio.checkpoint();
            if(mute.getToggleState()){
                bool hadSolo=false;
                for(const auto& lane:lanes){
                    auto& t=p.tracks[(size_t)lane.track];
                    if(!t.folder.startsWith("Takes ")&&lane.track!=trackIndex&&
                       std::none_of(cuts.begin(),cuts.end(),[&](const auto& c){return lanes[c.lane].track==lane.track;}))continue;
                    hadSolo|=t.solo;t.mute=true;t.solo=false;
                }
                output.solo=hadSolo;
            }
            p.tracks.push_back(std::move(output));
            // Follow the result without destroying this editor in its button callback.
            studio.arrangement.resized();
            studio.select((int)p.tracks.size()-1,-1,true);
        }else{
            auto& clips=studio.track()->audioClips;
            studio.checkpoint();
            clips.erase(clips.begin()+partIndex);
            clips.insert(clips.begin()+partIndex,result.begin(),result.end());
        }
        const bool built=mode==takes;
        studio.arrangement.clearSelection();studio.piano.clearSelection();studio.changed(true);
        studio.showStatus(built?ko("Comp 트랙 추가됨"):ko("오디오 파트 나눔"));
        if(exitToBasic)exitToBasic();
    }
    void laneCommand(int row,int action){
        if(!ready()||activeDrag||!isPositiveAndBelow(row,(int)lanes.size()))return;
        if(action==0&&soloLane==row&&token){stop();return;}
        stop();
        const auto& lane=lanes[(size_t)row];
        if(action==0){
            if(cursor<lane.first||cursor>=lane.last-.001)cursor=lane.first;
            listen(row);return;
        }
        if(action==1){
            before={pins,cuts};cuts=choose(cuts,row,lane.first,lane.last);commitGesture();return;
        }
        // Promote only a complete, single-file take track within its own
        // recording group. Unrelated mics and other folders remain untouched.
        auto& tracks=studio.project.tracks;
        const auto& group=tracks[(size_t)trackIndex].folder;
        if(!group.startsWith("Takes ")||tracks[(size_t)lane.track].audioClips.size()!=1)return;
        if(cuts!=Cuts{{}}){status(ko("Comp 편집을 적용하거나 초기화한 뒤 채택하세요."));return;}
        bool changed=false,solo=false;
        for(const auto& entry:lanes){
            const auto& t=tracks[(size_t)entry.track];
            if(t.audioClips.size()!=1)continue;
            solo|=t.solo;
            changed|=t.mute!=(entry.track!=lane.track)||(t.solo&&entry.track!=lane.track);
        }
        if(!changed)return;
        studio.checkpoint();
        for(const auto& entry:lanes){
            auto& t=tracks[(size_t)entry.track];
            if(t.audioClips.size()!=1)continue;
            t.mute=entry.track!=lane.track;
            t.solo=solo&&!t.mute;
        }
        studio.select(lane.track,-1,true);studio.changed(true);
        load();status(ko("테이크 채택됨 · 같은 입력의 다른 테이크 음소거"));
    }
    void listen(int selected=-1){
        if(token){stop();return;}
        if(!ready()||activeDrag)return;
        Pieces pieces;
        if(selected<0){if(!plan(pieces))return;}
        else{
            auto c=lanes[(size_t)selected].clip;c.muted=false;
            pieces.push_back(c);soloLane=selected;
        }
        if(studio.audio.isPlaying())studio.audio.setPlaying(false);
        token=studio.audio.requestSamplePreview(outputRate);if(!token)return;
        if(cursor>.999&&selected<0)cursor=0;
        playStart=cursor;
        const double start=studio.project.secondsAt(beatAt(studio.project,base,cursor));
        const double end=studio.project.secondsAt(selected<0?endOf(studio.project,base):
            beatAt(studio.project,base,lanes[(size_t)selected].last));
        Project timeline;
        timeline.bpm=studio.project.bpm;timeline.tempos=studio.project.tempos;
        Assets media;
        for(auto& c:pieces)media[c.file]=studio.audio.asset(c.file);
        audition=std::make_shared<Preview>();
        pool.addJob([task=audition,timeline=std::move(timeline),parts=std::move(pieces),media=std::move(media),start,end,rate=outputRate]{
            try{if(!task->cancel)task->success=preview(timeline,parts,media,start,end,rate,task->buffer,task->cancel);}catch(...){}
            task->done=true;
        });
        play.setButtonText(ko("정지"));status(ko("미리 듣기 준비 중…"));
    }
    void timerCallback()override{
        if(mode==basic)return;
        if(studio.revision()!=revision||studio.selectedTrack!=trackIndex||studio.selectedAudio!=partIndex){
            if(activeDrag)return;
            // A mixer-only update or new selection may invalidate source IDs.
            load();return;
        }
        if(ready()!=play.isEnabled())updateButtons();
        if(job&&job->done.load()&&!scanShown){scanShown=true;updateHits();}
        if(awaitingOverview&&++overviewTick%5==0){
            awaitingOverview=(asset&&!asset->thumbnailReady())||
                std::any_of(lanes.begin(),lanes.end(),[](auto& lane){return !lane.asset->thumbnailReady();});
            repaint(grid().getSmallestIntegerContainer());
        }
        if(mode==timing&&asset&&asset->stream){
            const auto a=mapFraction(pins,visible.getStart(),true),b=mapFraction(pins,visible.getEnd(),true);
            const double start=base.sourceOffset+base.duration*(base.reversed?1.-b:a);
            if(detail.poll(pool,asset,start,base.duration*(b-a),roundToInt(grid().getWidth())))
                repaint(grid().getSmallestIntegerContainer());
        }
        if(mode==takes){
            for(size_t i=0;i<takeDetails.size();++i)if(auto& view=takeDetails[i]){
                const auto& lane=lanes[i];
                const double a=jmax(lane.first,visible.getStart()),b=jmin(lane.last,visible.getEnd());
                if((int)i<scroll||(int)i>=scroll+rowCount()||b<=a){view->clear();continue;}
                const auto& p=studio.project;
                const auto& c=lane.clip;
                const double first=fractionAt(p,c,beatAt(p,base,a)),last=fractionAt(p,c,beatAt(p,base,b));
                const double start=c.sourceOffset+c.duration*(c.reversed?1.-last:first);
                if(view->poll(pool,lane.asset,start,c.duration*(last-first),roundToInt(xAt(b)-xAt(a))))
                    repaint(left(),112+((int)i-scroll)*laneH,getWidth()-left(),laneH);
            }
        }
        if(!token)return;
        if(!ready()){stop();return;}
        if(audition){
            if(!audition->done.load())return;
            if(!audition->success||!studio.audio.playSamplePreview(token,audition->buffer,outputRate)){
                stop();status(ko("미리 들을 수 있는 소리가 없습니다."));return;
            }
            message.clear();audition.reset();
        }
        const int pos=studio.audio.samplePreviewPosition(token);
        if(pos<0){stop();return;}
        cursor=jmin(1.,playStart+pos/outputRate/span(studio.project,base));repaint();
    }
    bool scanShown=false;
    void zoom(double ratio,double focus){
        const double len=jlimit(.001,1.,visible.getLength()*ratio);
        const double start=jlimit(0.,1.-len,focus-(focus-visible.getStart())*len/visible.getLength());
        visible={start,start+len};repaint();
    }
    void movePage(int direction){
        scroll=jlimit(0,jmax(0,(int)lanes.size()-rowCount()),scroll+direction);
        updateButtons();
    }
    double snapped(double f,ModifierKeys mods)const{
        if(!snap.getToggleState()||mods.isAltDown()||studio.snap<=0)return f;
        const double b=beatAt(studio.project,base,f);
        return jlimit(0.,1.,fractionAt(studio.project,base,std::round(b/studio.snap)*studio.snap));
    }
    int nearPin(float x)const{
        int index=-1;
        float best=9;
        for(int i=0;i<(int)pins.size();++i){
            const float dist=std::abs(xAt(pins[i].target)-x);
            if(dist<best){best=dist;index=i;}
        }
        return index;
    }
public:
    std::function<void()> exitToBasic;
    explicit ToolPanel(Studio& s):studio(s){
        setComponentID("audioTools");setWantsKeyboardFocus(true);
        for(auto* b:{&play,&reset,&undo,&apply,&prev,&next,&slice,&toPins,&minus,&plus,&fit,&up,&down}){
            addAndMakeVisible(b);b->setWantsKeyboardFocus(false);
        }
        for(auto* b:{&minus,&plus,&fit,&prev,&next,&up,&down})editor21::style(*b);
        for(auto* b:{&play,&reset,&undo,&slice,&toPins})editor21::style(*b,"field");
        editor21::style(sensitivity);editor21::style(blend);
        for(auto* t:{&snap,&mute}){addAndMakeVisible(t);t->setWantsKeyboardFocus(false);}
        for(auto* v:{&sensitivity,&blend}){
            addAndMakeVisible(v);v->setSliderStyle(Slider::LinearHorizontal);
            v->setScrollWheelEnabled(false);v->setTextBoxStyle(Slider::TextBoxRight,false,56,25);
        }
        sensitivity.setRange(0,100,1);sensitivity.setValue(55,dontSendNotification);sensitivity.setTextValueSuffix("%");
        sensitivity.onValueChange=[this]{updateHits();};
        blend.setRange(0,50,1);blend.setValue(8,dontSendNotification);blend.setTextValueSuffix(" ms");
        blend.onValueChange=[this]{stop();};
        prev.setTooltip(ko("이전 Transient"));next.setTooltip(ko("다음 Transient"));
        slice.setTooltip(ko("감지한 모든 Transient에서 파트를 나눕니다."));
        toPins.setTooltip(ko("감지한 Transient를 Warp 마커로 사용합니다.\n기존 마커를 교체합니다."));
        play.setTooltip(ko("커서부터 최대 15초 동안 트랙 FX 없이 듣기"));
        snap.setTooltip(ko("Playlist의 Snap 간격 사용\nAlt로 잠시 끄기"));
        mute.setTooltip(ko("Take 폴더 전체를 음소거합니다. 일반 폴더는 기준 트랙과 사용한 트랙만 음소거합니다."));
        play.onClick=[this]{listen();};
        apply.onClick=[this]{commit(false);};
        slice.onClick=[this]{commit(true);};
        toPins.onClick=[this]{useHits();};
        prev.onClick=[this]{jump(false);};next.onClick=[this]{jump(true);};
        minus.onClick=[this]{zoom(2,cursor);};plus.onClick=[this]{zoom(.5,cursor);};fit.onClick=[this]{visible={0,1};repaint();};
        up.onClick=[this]{movePage(-rowCount());};down.onClick=[this]{movePage(rowCount());};
        reset.onClick=[this]{stop();before={pins,cuts};pins.clear();cuts={{}};commitGesture();message.clear();};
        undo.onClick=[this]{step(false);};
        apply.setColour(TextButton::buttonColourId,accent);apply.setColour(TextButton::textColourOffId,bg);
    }
    ~ToolPanel()override{stopTimer();clear();}
    void show(Mode m){
        if(mode==m)return;
        mode=m;clear();stopTimer();setVisible(m!=basic);
        if(m==basic)return;
        for(auto* b:{&prev,&next,&slice,&toPins})b->setVisible(m==timing);
        for(auto* b:{&up,&down})b->setVisible(m==takes);
        sensitivity.setVisible(m==timing);mute.setVisible(m==takes);blend.setVisible(m==takes);
        apply.setButtonText(m==timing?ko("Warp 적용"):ko("Comp 만들기"));
        load();resized();startTimerHz(22);if(isShowing())grabKeyboardFocus();
    }
    void resized()override{
        const int w=getWidth(),h=getHeight();
        play.setBounds(22,10,103,30);snap.setBounds(139,10,85,30);
        reset.setBounds(w-248,h-48,86,30);undo.setBounds(w-347,h-48,92,30);apply.setBounds(w-154,h-48,132,30);
        prev.setBounds(448,10,33,30);next.setBounds(487,10,33,30);toPins.setBounds(526,10,84,30);
        slice.setBounds(616,10,67,30);sensitivity.setBounds(269,10,171,30);
        up.setBounds(632,10,70,30);down.setBounds(707,10,70,30);blend.setBounds(311,10,146,30);mute.setBounds(471,10,156,30);
        minus.setBounds(w-141,10,31,30);fit.setBounds(w-105,10,50,30);plus.setBounds(w-50,10,29,30);
        scroll=jlimit(0,jmax(0,(int)lanes.size()-rowCount()),scroll);updateButtons();
    }
    void paint(Graphics& g)override{
        const int w=getWidth(),h=getHeight();
        auto label=[&](String text,int x,int y,int width,Colour col=ink,int size=14){
            g.setColour(col);g.setFont(FontOptions((float)size));
            g.drawText(displayText(text),x,y,width,24,Justification::centredLeft,true);
        };
        g.fillAll(bg);g.setColour(panel);g.fillRect(0,0,w,54);
        label(mode==timing?ko("감도"):String("Crossfade"),223,13,86,muted);
        auto r=grid();g.setColour(keyBlack);g.fillRect(r);
        if(!ready()){
            label(message.isNotEmpty()?message:ko("녹음과 내보내기를 마친 뒤 편집할 수 있습니다."),27,90,w-54,muted);
            return;
        }
        const auto& p=studio.project;
        const auto duration=span(p,base);
        label(mode==timing?ko("마커 이동은 드래그, 삭제는 우클릭"):ko("다른 테이크에서 사용할 구간을 드래그하세요."),22,56,w-370,keyWhite);
        String summary;
        if(mode==timing){
            summary=job&&!job->done.load()?ko("분석 중…"):String("Transient  ")+String((int)hits.size());
            summary+="     Warp  "+String((int)pins.size());
        }else summary=String("Takes  ")+String((int)lanes.size())+"     Comp  "+String((int)cuts.size());
        label(summary,w-301,56,279,muted);
        if(mode==takes)label(ko("기준 · 첫 줄"),22,83,111,accent);
        for(int i=0;i<7;++i){
            int x=left()+roundToInt(i*r.getWidth()/7.f);
            label(String((visible.getStart()+visible.getLength()*i/7.)*duration,3)+" s",x+2,82,105,keyWhite,13);
        }
        if(mode==takes){
            for(int i=scroll;i<jmin((int)lanes.size(),scroll+rowCount());++i){
                const int y=112+(i-scroll)*laneH;
                const auto& t=p.tracks[(size_t)lanes[i].track];
                const bool take=t.folder.startsWith("Takes ")&&t.audioClips.size()==1;
                label(lanes[i].title,22,y+4,left()-24,trackColour(i));
                label(ko(i==soloLane?"정지":"듣기"),22,y+27,38,i==soloLane?accent:keyWhite,13);
                label(ko("선택"),63,y+27,38,keyWhite,13);
                if(take)label(ko(t.mute?"채택":"사용"),104,y+27,38,t.mute?keyWhite:accent,13);
            }
        }
        {
            Graphics::ScopedSaveState scope(g);g.reduceClipRegion(r.toNearestInt());
            for(int i=0;i<=7;++i){
                int x=left()+roundToInt(i*r.getWidth()/7.f);
                g.setColour(line);g.drawVerticalLine(x,r.getY(),r.getBottom());
            }
            if(snap.getToggleState()&&studio.snap>0){
                double step=studio.snap;
                double from=beatAt(p,base,visible.getStart()),to=beatAt(p,base,visible.getEnd());
                while((to-from)/step>r.getWidth()/10)step*=2;
                g.setColour(muted.withAlpha(.18f));
                for(double b=std::ceil(from/step)*step;b<to;b+=step)
                    g.drawVerticalLine(roundToInt(xAt(fractionAt(p,base,b))),r.getY(),r.getBottom());
            }
            if(mode==timing){
                Pin prevPin;
                for(size_t i=0;i<=pins.size();++i){
                    auto pin=i<pins.size()?pins[i]:Pin{1,1};
                    if(pin.target>visible.getStart()&&prevPin.target<visible.getEnd()){
                        const auto from=jmax(prevPin.target,visible.getStart()),to=jmin(pin.target,visible.getEnd());
                        const auto a=mapFraction(pins,from,true),b=mapFraction(pins,to,true);
                        Rectangle<float> bounds{xAt(from),r.getY()+25,xAt(to)-xAt(from),r.getHeight()-33};
                        detail.draw(g,*asset,bounds,base.sourceOffset+base.duration*(base.reversed?1.-b:a),base.duration*(b-a),accent,base.reversed);
                    }
                    prevPin=pin;
                }
                const auto a=mapFraction(pins,visible.getStart(),true),b=mapFraction(pins,visible.getEnd(),true);
                int previous=-100;
                for(auto i=std::lower_bound(hits.begin(),hits.end(),a);i!=hits.end()&&*i<=b;++i){
                    const int x=roundToInt(xAt(mapFraction(pins,*i)));
                    if(x-previous<3)continue;
                    previous=x;
                    g.setColour(keyWhite.withAlpha(.55f));g.drawVerticalLine(x,r.getY()+5,r.getBottom());
                    g.fillRect(x-1,(int)r.getY(),3,8);
                }
                g.setColour(warning);
                for(const auto& pin:pins){
                    auto x=xAt(pin.target);
                    g.drawVerticalLine(roundToInt(x),r.getY(),r.getBottom());
                    hw::pixel::marker(g,roundToInt(x),(int)r.getY()+2,4);
                }
            }else{
                for(int i=scroll;i<jmin((int)lanes.size(),scroll+rowCount());++i){
                    const auto& lane=lanes[i];
                    const auto y=r.getY()+(i-scroll)*laneH;
                    const double start=jmax(lane.first,visible.getStart()),end=jmin(lane.last,visible.getEnd());
                    if(end>start){
                        const auto& c=lane.clip;
                        auto a=fractionAt(p,c,beatAt(p,base,start)),b=fractionAt(p,c,beatAt(p,base,end));
                        Rectangle<float> bounds{xAt(start),y+2,xAt(end)-xAt(start),float(laneH-4)};
                        g.setColour(panel);g.fillRect(bounds);
                        for(const auto& cut:cuts)if(cut.lane==i){
                            Rectangle<float> area{xAt(cut.first),y+2,xAt(cut.last)-xAt(cut.first),float(laneH-4)};
                            g.setColour(trackColour(i).withAlpha(.21f));g.fillRect(area);
                            g.setColour(trackColour(i));g.drawRect(area,1.5f);
                        }
                        const auto& view=takeDetails[i]?*takeDetails[i]:detail;
                        view.draw(g,*lane.asset,bounds.reduced(0,3),c.sourceOffset+c.duration*(c.reversed?1.-b:a),
                                  c.duration*(b-a),trackColour(i),c.reversed);
                    }
                }
            }
            g.setColour(ink);g.drawVerticalLine(roundToInt(xAt(cursor)),r.getY(),r.getBottom());
        }
        if(mode==takes)for(auto cut:cuts){
            auto x1=jmax(r.getX(),xAt(cut.first)),x2=jmin(r.getRight(),xAt(cut.last));
            if(x2>x1){g.setColour(trackColour(cut.lane));g.fillRect(x1,106.f,x2-x1,4.f);}
        }
        auto text=message.isNotEmpty()?message:String(cursor*duration,3)+" s     "+String(beatAt(p,base,cursor),3)+" beats";
        if(mode==timing&&activeDrag&&isPositiveAndBelow(dragPin,(int)pins.size())){
            auto pin=pins[(size_t)dragPin];
            text=String(pin.source*duration,3)+ko(" s   →   ")+String(pin.target*duration,3)+" s";
        }
        label(text,22,h-46,w-385,message.isNotEmpty()?warning:muted);
    }
    void mouseDown(const MouseEvent& e) override{
        if(!ready())return;
        if(isShowing())grabKeyboardFocus();
        if(mode==takes&&e.x>=20&&e.x<left()&&e.y>=112&&e.y<112+rowCount()*laneH&&(e.y-112)%laneH>=26){
            laneCommand(scroll+(e.y-112)/laneH,(e.x-20)/41);return;
        }
        stop();message.clear();
        if(e.y>=80&&e.y<112&&e.x>=left()){moveCursor(at(e.position.x));return;}
        if(!grid().contains(e.position))return;
        const auto where=at(e.position.x);
        before={pins,cuts};
        if(mode==takes){
            dragLane=scroll+(e.y-112)/laneH;
            if(!isPositiveAndBelow(dragLane,(int)lanes.size()))return;
            auto& lane=lanes[(size_t)dragLane];
            if(where<lane.first||where>lane.last)return;
            anchor=jlimit(lane.first,lane.last,snapped(where,e.mods));cursor=anchor;
            activeDrag=true;
        }else{
            dragPin=nearPin(e.position.x);
            if(e.mods.isPopupMenu()){
                if(dragPin>=0){pins.erase(pins.begin()+dragPin);commitGesture();}
                dragPin=-1;return;
            }
            if(dragPin<0){
                if(pins.size()>=256){status(ko("마커를 최대 256개까지 놓을 수 있습니다."));return;}
                double src=mapFraction(pins,where,true);
                const auto n=std::lower_bound(hits.begin(),hits.end(),src);
                double nearest=9;
                if(!e.mods.isAltDown())for(int d=-1;d<=0;++d){
                    int i=int(n-hits.begin())+d;
                    if(!isPositiveAndBelow(i,(int)hits.size()))continue;
                    const auto dist=std::abs(xAt(mapFraction(pins,hits[i]))-e.x);
                    if(dist<nearest){nearest=dist;src=hits[i];}
                }
                const auto dest=mapFraction(pins,src);
                if(dest<=0||dest>=1)return;
                auto it=std::lower_bound(pins.begin(),pins.end(),src,[](const Pin& pin,double f){return pin.source<f;});
                dragPin=(int)(it-pins.begin());
                if(it==pins.end()||std::abs(it->source-src)>1.e-7)pins.insert(it,{src,dest});
            }
            cursor=pins[(size_t)dragPin].target;activeDrag=true;
        }
        repaint();
    }
    void mouseDrag(const MouseEvent& e) override{
        if(!activeDrag||!ready())return;
        const auto dest=snapped(at(e.position.x),e.mods);
        if(mode==takes){
            auto& lane=lanes[(size_t)dragLane];
            cursor=jlimit(lane.first,lane.last,dest);
            cuts=choose(before.cuts,dragLane,jmin(anchor,cursor),jmax(anchor,cursor));
        }else{
            auto lo=dragPin>0?pins[(size_t)dragPin-1].target:0.;
            auto hi=dragPin+1<(int)pins.size()?pins[(size_t)dragPin+1].target:1.;
            auto margin=jmin(.004/span(studio.project,base),(hi-lo)*.25);
            cursor=jlimit(lo+margin,hi-margin,dest);
            pins[(size_t)dragPin].target=cursor;
        }
        repaint();
    }
    void mouseUp(const MouseEvent&)override{
        if(!activeDrag)return;
        activeDrag=false;dragPin=dragLane=-1;
        if(!ready()){load();return;}
        commitGesture();
    }
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& w)override{
        if(mode==takes&&!e.mods.isCommandDown()){if(w.deltaY!=0)movePage(w.deltaY<0?1:-1);}
        else if(e.mods.isCommandDown()){
            if(w.deltaY!=0&&!w.isInertial)zoom(std::exp(-1.7*w.deltaY),at(e.position.x));
        }else{
            const double len=visible.getLength(),amount=std::abs(w.deltaX)>std::abs(w.deltaY)?w.deltaX:w.deltaY;
            const double start=jlimit(0.,1.-len,visible.getStart()-amount*len*.5);
            visible={start,start+len};repaint();
        }
    }
    bool keyPressed(const KeyPress& k)override{
        if(k.getKeyCode()==KeyPress::spaceKey){listen();return true;}
        if(k.getModifiers().isCommandDown()&&k.getKeyCode()=='Z'){
            step(k.getModifiers().isShiftDown());return true;
        }
        if(k.getKeyCode()==KeyPress::escapeKey){
            if(activeDrag){pins=before.pins;cuts=before.cuts;activeDrag=false;dragLane=dragPin=-1;updateButtons();}
            else if(token)stop();
            else if(exitToBasic)exitToBasic();
            return true;
        }
        if(mode==timing&&k.getKeyCode()==KeyPress::leftKey){jump(false);return true;}
        if(mode==timing&&k.getKeyCode()==KeyPress::rightKey){jump(true);return true;}
        return false;
    }
};
}
