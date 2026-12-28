#pragma once
#include <JuceHeader.h>
#include "Language.h"
#include "Display22.h"
#include "EditorStyle21.h"
#include <array>
#include <map>

namespace hw {
struct Toolbar23 {
    static constexpr int count=6;
    std::array<int,count> order{0,1,2,3,4,5};
    std::array<bool,count> visible{true,true,true,true,true,true};
    bool operator==(const Toolbar23&)const=default;
    static juce::String name(int k){
        static const char* const names[count]={"Playlist","Piano Roll · Audio Editor","Mixer","Channel Rack","Browser","Automation"};
        return juce::String::fromUTF8(names[k]);
    }
    juce::var encode()const{
        juce::Array<juce::var> items;
        for(int i:order)items.add(visible[i]?i+1:-i-1);
        return juce::var(items);
    }
    bool decode(const juce::var& data){
        auto* values=data.getArray();
        if(!values||values->size()!=count)return false;
        Toolbar23 trial;
        std::array<bool,count> seen{};
        for(int i=0;i<count;++i){
            const auto& item=values->getReference(i);
            if(!item.isInt())return false;
            int v=(int)item;
            if(v==0||v>count||v< -count)return false;
            int id=std::abs(v)-1;
            if(seen[id])return false;
            seen[id]=true;trial.order[i]=id;trial.visible[id]=v>0;
        }
        *this=trial;return true;
    }
};
struct LayoutPreset23 {
    juce::String name;
    Toolbar23 toolbar;
    bool inspector=false;
    int height=54;
    using Map=std::map<juce::String,juce::Rectangle<int>>;
    Map windows;
    std::map<juce::String,display22::Screen> screens;
    juce::var encode()const{
        using namespace juce;
        var entry(new DynamicObject());
        auto& o=*entry.getDynamicObject();
        o.setProperty("name",name);o.setProperty("tools",toolbar.encode());o.setProperty("inspector",inspector);o.setProperty("height",height);
        var data(new DynamicObject());
        for(auto& [key,bounds]:windows){
            var info(new DynamicObject());
            info.getDynamicObject()->setProperty("bounds",bounds.toString());
            auto screen=screens.find(key);
            if(screen!=screens.end()&&screen->second.valid())info.getDynamicObject()->setProperty("display",screen->second.encode());
            data.getDynamicObject()->setProperty(key,info);
        }
        o.setProperty("windows",data);
        return entry;
    }
    bool decode(const juce::var& entry){
        using namespace juce;
        if(!entry.isObject()||!entry["name"].isString()||!entry["height"].isInt()||!entry["inspector"].isBool()||
           !toolbar.decode(entry["tools"]))return false;
        name=entry["name"].toString().trim();height=(int)entry["height"];inspector=(bool)entry["inspector"];
        if(name.isEmpty()||name.length()>40||height<36||height>100)return false;
        const auto* data=entry["windows"].getDynamicObject();
        if(!data||data->getProperties().size()>128)return false;
        for(auto& kv:data->getProperties()){
            auto key=kv.name.toString();
            if(!kv.value.isObject()||!kv.value["bounds"].isString()||key.length()>60||!key.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_"))return false;
            auto r=Rectangle<int>::fromString(kv.value["bounds"].toString());
            if(r.getWidth()<220||r.getHeight()<120||r.getWidth()>8192||r.getHeight()>8192||
                r.getX()< -65536||r.getX()>65536||r.getY()< -65536||r.getY()>65536)return false;
            windows[key]=r;
            auto screen=display22::Screen::decode(kv.value["display"]);
            if(screen.valid())screens[key]=screen;
        }
        return true;
    }
};
struct LayoutShelf23 {
    using Entries=std::vector<LayoutPreset23>;
    juce::File file;
    Entries items;
    static int index(const Entries& entries,const juce::String& name){
        for(int i=0;i<(int)entries.size();++i)if(entries[i].name.equalsIgnoreCase(name))return i;
        return -1;
    }
    bool load(const juce::File& path){
        using namespace juce;
        if(path.isSymbolicLink()||path.getSize()>1024*1024)return false;
        Entries next;
        if(path.exists()){
            auto data=JSON::parse(readText(path));
            if(!data.isObject()||!data["version"].isInt()||(int)data["version"]!=1)return false;
            auto* list=data["items"].getArray();
            if(!list||list->size()>24)return false;
            for(const auto& item:*list){
                LayoutPreset23 p;
                if(!p.decode(item)||index(next,p.name)>=0)return false;
                next.push_back(std::move(p));
            }
        }
        items=std::move(next);file=path;return true;
    }
    bool commit(Entries next){
        using namespace juce;
        if(file==File()||file.isSymbolicLink()||next.size()>24||file.getParentDirectory().createDirectory().failed())return false;
        var data(new DynamicObject());Array<var> rows;
        for(const auto& item:next)rows.add(item.encode());
        data.getDynamicObject()->setProperty("version",1);data.getDynamicObject()->setProperty("items",var(rows));
        const auto text=JSON::toString(data,true);
        TemporaryFile temp(file);
        LayoutShelf23 verified;
        if(text.getNumBytesAsUTF8()>1024*1024||!temp.getFile().replaceWithText(text)||
           !verified.load(temp.getFile())||!temp.overwriteTargetFileWithTemporary())return false;
        items=std::move(next);return true;
    }
};
}
