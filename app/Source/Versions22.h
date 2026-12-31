#pragma once
#include "DrumOutputs.h"
#include "BusRouting.h"
#include "Folders21.h"

namespace hw::versions22 {
using namespace juce;
inline String msg(const char* s){return String::fromUTF8(s);}
inline Result fail(const char* s){return Result::fail(msg(s));}

inline String pathKey(const File& project){
    auto path=project.getFullPathName();
   #if JUCE_WINDOWS
    path=path.toLowerCase();
   #endif
    return SHA256(path.toUTF8()).toHexString();
}

struct Item {
    File folder;
    String name,trackId,trackName,summary,checksum,freeze;
    int64 time=0,bytes=0;
    File info()const{return folder.getChildFile("version.json");}
    File data()const{return folder.getChildFile("data.hwaddoru");}
    bool whole()const{return trackId.isEmpty();}
};

inline int findTrack(const Project& p,const String& id){
    int found=-1;
    for(int i=0;i<(int)p.tracks.size();++i)if(p.tracks[(size_t)i].id==id){
        if(found!=-1)return -2;
        found=i;
    }
    return found;
}

inline bool validName(const String& text){
    if(text.isEmpty()||text.length()>64||text.trim()!=text)return false;
    for(auto ch:text)if(ch<32||ch==127)return false;
    return true;
}

// A channel snapshot does not contain other channels' notes, media or presets.
// The decoder resolves sidechains and multi-output links by ID, so give it
// inert dependency rows. Only the first row can ever enter the live project.
inline Result captureTrack(const Project& source,const String& id,Project& out){
    const int n=findTrack(source,id);
    if(n<0||id.isEmpty()||id==source.master.id)return fail("저장할 트랙을 다시 선택하세요.");
    const auto& t=source.tracks[(size_t)n];
    out.busCount=source.busCount;
    out.tracks.push_back(t);
    auto add=[&](const String& key){
        if(key.isEmpty()||findTrack(out,key)>=0)return true;
        const int i=findTrack(source,key);
        if(i<0||source.tracks[(size_t)i].reference)return false;
        auto& stub=out.tracks.emplace_back();
        stub.id=key;stub.instrument=key==t.outputSourceId?"vst3":"audio";
        return key!=t.outputSourceId||source.tracks[(size_t)i].instrument=="vst3";
    };
    if(!add(t.sidechainId)||!add(t.outputSourceId)||
       !std::all_of(t.sidechainExtra.begin(),t.sidechainExtra.end(),add)||out.validateSidechains())
        return fail("트랙 입력을 확인한 뒤 저장하세요.");
    // Freeze renders depend on tempo, meter and independent control tracks.
    // Compare this signature with the actual destination before reusing one.
    if(t.frozenFile.isNotEmpty()&&t.freezeStamp!=freezeSignature(source,t)){
        out.tracks.front().frozenFile.clear();out.tracks.front().freezeStamp.clear();
    }
    return Result::ok();
}

struct Library {
    const File base;
    const String owner;
    const File root;
    Library(const File& folder,const File& project):base(folder),owner(pathKey(project)),root(folder.getChildFile(owner)){}

    bool safe()const{return !base.isSymbolicLink()&&!root.isSymbolicLink();}
    bool inspect(const File& folder,Item& out)const{
        Item item;item.folder=folder;
        const auto tag=folder.getFileName();
        if(!safe()||folder.getParentDirectory()!=root||!tag.startsWith("v-")||tag.length()!=34||
           !tag.substring(2).containsOnly("abcdef0123456789")||folder.isSymbolicLink()||!folder.isDirectory()||
           item.info().isSymbolicLink()||!item.info().existsAsFile()||item.info().getSize()>64*1024||
           item.data().isSymbolicLink()||!item.data().existsAsFile())return false;
        const auto v=parseJSON(readText(item.info()));
        if(!v.isObject()||v["format"].toString()!="HwaddoruVersion1"||v["project"].toString()!=owner||
           !v["track"].isString()||!v["name"].isString()||!v["time"].isInt64())return false;
        item.name=v["name"].toString();item.trackId=v["track"].toString();
        item.trackName=v["trackName"].toString().substring(0,128);
        item.summary=v["summary"].toString().substring(0,160);
        item.time=(int64)v["time"];item.bytes=item.data().getSize();
        item.checksum=v["sha256"].toString();
        item.freeze=v["freeze"].toString().substring(0,16);
        if(!validName(item.name)||item.time<=0||item.trackId.length()>4096||
           item.checksum.length()!=64||!item.checksum.containsOnly("0123456789abcdef")||
           item.bytes<=0||item.bytes>256*1024*1024)return false;
        out=std::move(item);
        return true;
    }
    std::vector<Item> list()const{
        std::vector<Item> rows;
        if(!safe()||!root.isDirectory())return rows;
        for(const auto& folder:root.findChildFiles(File::findDirectories,false,"v-*",File::FollowSymlinks::no)){
            Item i;if(inspect(folder,i))rows.push_back(std::move(i));
        }
        std::sort(rows.begin(),rows.end(),[](auto& a,auto& b){
            return a.time==b.time?a.folder.getFileName()>b.folder.getFileName():a.time>b.time;
        });
        return rows;
    }
    Result writeInfo(const Item& i)const{
        var v(new DynamicObject);
        auto& d=*v.getDynamicObject();
        d.setProperty("format","HwaddoruVersion1");d.setProperty("project",owner);
        d.setProperty("name",i.name);d.setProperty("track",i.trackId);d.setProperty("trackName",i.trackName);
        d.setProperty("summary",i.summary);d.setProperty("time",i.time);d.setProperty("sha256",i.checksum);
        if(i.freeze.isNotEmpty())d.setProperty("freeze",i.freeze);
        TemporaryFile tmp(i.info());
        if(!tmp.getFile().replaceWithText(JSON::toString(v,true))||!tmp.overwriteTargetFileWithTemporary())
            return fail("버전 정보를 기록할 수 없습니다.");
        return Result::ok();
    }
    Result change(const Item& original,const String& name,bool trash)const{
        Item i;
        if(!inspect(original.folder,i)||i.name!=original.name||i.checksum!=original.checksum)
            return fail("목록이 변경됐습니다. 새로고침한 뒤 다시 시도하세요.");
        if(trash){
            if(i.folder.getNumberOfChildFiles(File::findFilesAndDirectories)!=2||!i.folder.moveToTrash())
                return fail("버전을 휴지통으로 옮기지 못했습니다.");
            return Result::ok();
        }
        i.name=name.trim();
        if(!validName(i.name))return fail("버전 이름을 1~64자로 입력하세요.");
        return writeInfo(i);
    }
    Result save(const Project& p,const String& name,const String& track,File& result)const{
        Item i;i.name=name.trim();i.trackId=track;i.time=Time::currentTimeMillis();
        if(!validName(i.name))return fail("버전 이름을 1~64자로 입력하세요.");
        Project local;
        if(!i.whole()){
            if(auto r=captureTrack(p,track,local);r.failed())return r;
            auto& t=local.tracks.front();
            i.trackName=t.name.substring(0,128);
            i.freeze=t.freezeStamp;
            i.summary=instrumentName(t.instrument)+"   ·   "+String(t.clips.size()+t.audioClips.size())+msg("개 파트");
        }else{
            i.summary=String(p.tracks.size())+msg("개 트랙   ·   ")+String(p.tempoAt(0),1)+" BPM";
        }
        // The title is metadata only. Neither a title nor a project component
        // can escape this device's per-project directory.
        if(!safe()||root.createDirectory().failed())return fail("버전 보관 폴더를 열 수 없습니다.");
        const auto token=Uuid().toString();
        const auto dest=root.getChildFile("v-"+token);
        i.folder=root.getChildFile("pending-"+token);
        if(dest.exists()||i.folder.exists()||i.folder.isSymbolicLink()||i.folder.createDirectory().failed())
            return fail("버전 보관 폴더를 만들 수 없습니다.");
        struct Cleanup {
            File folder;
            ~Cleanup(){if(folder.isDirectory()&&!folder.isSymbolicLink())folder.deleteRecursively();}
        } cleanup{i.folder};
        if(auto r=writeProjectSnapshot(i.data(),i.whole()?p:local);r.failed())return r;
        {
            Project check;
            if(auto r=readProject(i.data(),check);r.failed())return r;
            const auto& input=i.whole()?p:local;
            if(check.tracks.size()!=input.tracks.size())return fail("저장한 트랙 수를 확인할 수 없습니다.");
            for(size_t n=0;n<check.tracks.size();++n){
                const auto& a=input.tracks[n];const auto& b=check.tracks[n];
                if(a.id!=b.id||a.sidechainId!=b.sidechainId||a.sidechainExtra!=b.sidechainExtra||
                   a.outputSourceId!=b.outputSourceId||a.outputPair!=b.outputPair)
                   return fail("트랙 연결을 확인한 뒤 저장하세요.");
            }
        }
        i.checksum=SHA256(i.data()).toHexString();
        if(auto r=writeInfo(i);r.failed())return r;
        if(dest.exists()||dest.isSymbolicLink()||!i.folder.moveFileTo(dest))return fail("버전 저장을 마치지 못했습니다.");
        result=dest;
        return Result::ok();
    }
    Result load(const File& folder,Item& item,Project& stored)const{
        if(!inspect(folder,item)||SHA256(item.data()).toHexString()!=item.checksum)
            return fail("이 프로젝트의 버전이 아니거나 저장본이 손상됐습니다.");
        if(auto r=readProject(item.data(),stored);r.failed())return r;
        if(!item.whole()&&(stored.tracks.empty()||stored.tracks.front().id!=item.trackId||
                          stored.tracks.size()>10||item.trackId==stored.master.id))
            return fail("트랙 정보를 확인할 수 없습니다.");
        // readProject derives a new stamp from its own timeline. This snapshot
        // lacks the original arrangement's timeline and independent CC tracks.
        if(!item.whole())stored.tracks.front().freezeStamp=item.freeze;
        return Result::ok();
    }
};

struct Effect {
    int index=0,lost=0;
    bool appended=false,unfrozen=false;
};
// Work on a candidate copy. A target removed since capture can be reinserted
// with its original ID. Other track inputs and independent MIDI tracks belong
// to the current arrangement and must not be silently disconnected.
inline Result merge(Project& next,Track track,Effect& effect){
    const auto id=track.id;
    auto index=findTrack(next,id);
    if(index==-2||id.isEmpty()||id==next.master.id)return fail("트랙 ID가 중복되거나 잘못됐습니다.");
    const bool add=index<0;
    const int before=add?0:1+(int)next.tracks[(size_t)index].channels.size();
    if((int)next.tracks.size()+drumOut::count(next)-before+1+(int)track.channels.size()>limits21::tracks)return fail("복원할 트랙 공간이 없습니다. 최대 512개까지 쓸 수 있습니다.");
    if(track.reference||track.instrument=="audio"){
        for(auto& lane:next.controlTracks)if(lane.targetId==id)
            return fail("이 트랙의 MIDI 컨트롤 연결을 먼저 해제하세요.");
    }
    for(auto& other:next.tracks){
        if(other.id==id)continue;
        if((track.reference||track.instrument!="vst3")&&other.outputSourceId==id)
            return fail("이 트랙에서 받는 멀티 출력을 먼저 해제하세요.");
        if(track.reference&&(other.sidechainId==id||
           std::find(other.sidechainExtra.begin(),other.sidechainExtra.end(),id)!=other.sidechainExtra.end()))
            return fail("이 트랙에서 받는 Sidechain 연결을 먼저 해제하세요.");
    }
    if(add){index=(int)next.tracks.size();next.tracks.push_back(std::move(track));}
    else next.tracks[(size_t)index]=std::move(track);
    auto& t=next.tracks[(size_t)index];
    if(t.frozenFile.isNotEmpty()&&(!File(t.frozenFile).existsAsFile()||freezeSignature(next,t)!=t.freezeStamp)){
        t.frozenFile.clear();t.freezeStamp.clear();effect.unfrozen=true;
    }
    size_t notes=0,points=0,controls=0;
    for(auto& lane:next.controlTracks)controls+=lane.controls.size();
    for(auto& channel:next.tracks)for(auto& clip:channel.clips){
        notes+=clip.notes.size();controls+=clip.controls.size();
        for(auto& note:clip.notes)points+=note.expression.size();
    }
    if(jmax(notes,points,controls)>limits21::events)return fail("복원하면 프로젝트 이벤트 한도를 넘습니다.");
    next.busCount=jmax(next.busCount,minimumBusCount22(next));
    effect.index=index;effect.appended=add;effect.lost=next.validateSidechains();
    folders21::prune(next);folders21::reveal(next,t.folder);
    if(t.bus>0&&t.bus<=limits21::buses)next.folded[(size_t)t.bus-1]=false;
    if(std::none_of(next.tracks.begin(),next.tracks.end(),[](auto& row){return row.reference;}))next.listenReference=false;
    if(JSON::toString(encode(next),true).getNumBytesAsUTF8()>256*1024*1024)
        return fail("복원하면 프로젝트의 저장 한도 256 MB를 넘습니다.");
    return Result::ok();
}
}
