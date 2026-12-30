#pragma once
#include "Model.h"
#include "SearchText.h"

namespace hw::folders21 {
using juce::String;
using Paths=std::set<String>;

// These are logical track paths. No path is used as a filename. A project
// made before folders were nested may contain e.g. "FX//Room" as one
// label. Keep such labels indivisible until the user renames them.
inline bool valid(const String& path){
    if(path.isEmpty())return true;
    if(path.length()>256)return false;
    auto p=path.getCharPointer();
    int len=0;
    bool lastSpace=false;
    while(!p.isEmpty()){
        const auto c=p.getAndAdvance();
        if(c=='/'){
            if(!len||lastSpace)return false;
            len=0;
        }else{
            lastSpace=juce::CharacterFunctions::isWhitespace(c);
            if(c<32||(!len&&lastSpace)||++len>64)return false;
        }
    }
    return len>0&&!lastSpace;
}
inline bool contains(const String& path,const String& parent){
    if(parent.isEmpty())return false;
    if(path==parent)return true;
    return startsWithText(path,parent)&&path[parent.length()]=='/'&&valid(path);
}
inline String parent(const String& path){
    const int slash=path.lastIndexOfChar('/');
    return slash>0&&valid(path)?path.substring(0,slash):String{};
}
inline String leaf(const String& path){
    const int slash=path.lastIndexOfChar('/');
    return slash>0&&valid(path)?path.substring(slash+1):path;
}
template <typename Fn>
inline void visit(const String& path,Fn&& fn){
    if(path.isEmpty())return;
    int slash=path.indexOfChar('/');
    if(slash>=0&&valid(path)){
        do{
            if(!fn(path.substring(0,slash)))return;
            slash=path.indexOfChar(slash+1,'/');
        }while(slash>=0);
    }
    fn(path);
}
inline juce::StringArray ancestors(const String& path){
    juce::StringArray result;
    visit(path,[&](const auto& branch){result.add(branch);return true;});
    return result;
}
inline String collapsed(const Project& p,const String& path){
    if(p.collapsedFolders.empty())return {};
    String outer;
    visit(path,[&](const auto& branch){
        if(!p.collapsedFolders.contains(branch))return true;
        outer=branch;
        return false;
    });
    return outer;
}
inline void reveal(Project& p,const String& path){
    if(p.collapsedFolders.empty())return;
    visit(path,[&](const auto& branch){p.collapsedFolders.erase(branch);return true;});
}
inline Paths all(const Project& p){
    Paths result;
    for(auto& track:p.tracks)
        visit(track.folder,[&](const auto& branch){result.insert(branch);return true;});
    return result;
}
inline void prune(Project& p){
    if(p.collapsedFolders.empty())return;
    const auto active=all(p);
    std::erase_if(p.collapsedFolders,[&](const auto& branch){return !active.contains(branch);});
}
}

namespace hw::folders21 {
// Modify paths independently of audio, clips and routing. Use a plan so
// checking a proposed move never copies or mutates the project.
struct Plan {
    std::vector<std::pair<size_t,String>> changes;
    Paths folded;
    void commit(Project& p){
        for(auto& [i,path]:changes)p.tracks[i].folder=std::move(path);
        p.collapsedFolders=std::move(folded);
        prune(p);
    }
};
enum class Status { ok,invalid,conflict,recursive,missing };

inline Status remap(const Project& p,const String& from,const String& target,bool dissolve,Plan& plan){
    if(from.isEmpty()||(!dissolve&&(target.isEmpty()||!valid(target))))return Status::invalid;
    if(!dissolve&&contains(target,from))return Status::recursive;
    const String to=dissolve?parent(from):target;
    const auto rename=[&](const String& path){
        if(path==from)return to;
        return path.replaceSection(0,from.length()+(to.isEmpty()?1:0),to);
    };
    Paths other;
    Plan next;
    for(size_t i=0;i<p.tracks.size();++i){
        const auto& path=p.tracks[i].folder;
        if(!contains(path,from)){
            visit(path,[&](const auto& name){other.insert(name);return true;});
            continue;
        }
        auto nextPath=rename(path);
        if(!valid(nextPath))return Status::invalid;
        next.changes.emplace_back(i,std::move(nextPath));
    }
    if(next.changes.empty())return Status::missing;
    // Moving to an occupied branch must not silently merge it. When a
    // parent is dissolved its own tracks go to the parent directory,
    // but named children may not merge with neighbouring branches.
    if(!dissolve){
        if(other.contains(to)||contains(from,to))return Status::conflict;
    }else{
        for(const auto& [i,path]:next.changes){
            if(path==to)continue;
            const int slash=path.indexOfChar(to.isEmpty()?0:to.length()+1,'/');
            if(other.contains(slash<0?path:path.substring(0,slash)))return Status::conflict;
        }
    }
    for(const auto& path:p.collapsedFolders){
        if(!contains(path,from))next.folded.insert(path);
        else if(!dissolve||path!=from)next.folded.insert(rename(path));
    }
    if(!dissolve)visit(parent(to),[&](const auto& path){next.folded.erase(path);return true;});
    plan=std::move(next);
    return Status::ok;
}
struct Summary {
    int count=0,muted=0,soloed=0;
};
inline Summary summary(const Project& p,const String& branch){
    Summary s;
    if(branch.isNotEmpty())for(auto& t:p.tracks)if(contains(t.folder,branch)){
        ++s.count;
        if(t.mute)++s.muted;
        if(t.solo)++s.soloed;
    }
    return s;
}
}
