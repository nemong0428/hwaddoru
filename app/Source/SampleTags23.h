#pragma once
#include <JuceHeader.h>
#include <map>
#include "Language.h"
#include "SearchText.h"
#include <vector>
#include <memory>

namespace hw::samples {
struct Tags23 final {
    using Table=std::map<juce::String,juce::StringArray>;
    std::shared_ptr<const Table> table=std::make_shared<Table>();
    static juce::String fold(juce::String s){return displayText(s).toLowerCase().removeCharacters(" -_./");}
    static bool parse(juce::String raw,juce::StringArray& result) {
        using namespace juce;
        result.clear();
        if(raw.length()>560)return false;
        auto pieces=StringArray::fromTokens(raw," ,#;\t\n\r","");
        for(auto word:pieces){
            word=displayText(word.trim());
            if(word.isEmpty())continue;
            if(word.length()>32||word.startsWithChar('-')||fold(word).isEmpty())return false;
            bool duplicate=false;
            for(auto& tag:result)if(fold(tag)==fold(word)){duplicate=true;break;}
            if(!duplicate)result.add(word);
            if(result.size()>16)return false;
        }
        return true;
    }
    bool read(const juce::File& storage){
        using namespace juce;
        auto fresh=std::make_shared<Table>();
        if(storage.isSymbolicLink()||storage.getSize()>8*1024*1024)return false;
        if(storage.exists()){
            const auto data=JSON::parse(readText(storage));
            auto* rows=data.getArray();
            if(!rows||rows->size()>16000)return false;
            for(auto& r:*rows){
                if(!r.isObject()||!r["path"].isString()||!r["tags"].isString())return false;
                const String path=r["path"].toString();
                StringArray tags;
                if(!File::isAbsolutePath(path)||!File(path).hasFileExtension("wav;aif;aiff;flac;mp3;m4a")||
                   !parse(r["tags"].toString(),tags)||tags.isEmpty()||fresh->count(path))return false;
                fresh->emplace(path,std::move(tags));
            }
        }
        table=std::move(fresh);return true;
    }
    bool write(const juce::File& storage,const juce::File& file,const juce::StringArray& tags){
        using namespace juce;
        if(file==File()||!file.hasFileExtension("wav;aif;aiff;flac;mp3;m4a")||!read(storage))return false;
        StringArray checked;
        if(!parse(tags.joinIntoString(" "),checked)||checked!=tags)return false;
        auto next=std::make_shared<Table>(*table);
        if(tags.isEmpty())next->erase(file.getFullPathName());
        else (*next)[file.getFullPathName()]=tags;
        if(next->size()>16000||storage.getParentDirectory().createDirectory().failed())return false;
        Array<var> list;
        for(auto& [path,words]:*next){
            var row(new DynamicObject());
            row.getDynamicObject()->setProperty("path",path);
            row.getDynamicObject()->setProperty("tags",words.joinIntoString(" "));
            list.add(row);
        }
        const auto text=JSON::toString(var(list),true);
        TemporaryFile tmp(storage);
        if(text.getNumBytesAsUTF8()>8*1024*1024||!tmp.getFile().replaceWithText(text)||!tmp.overwriteTargetFileWithTemporary())return false;
        table=std::move(next);return true;
    }
    const juce::StringArray* find(const juce::File& f) const{
        auto it=table->find(f.getFullPathName());
        return it==table->end()?nullptr:&it->second;
    }
    juce::String display(const juce::File& f) const{
        if(auto* words=find(f))return "#"+words->joinIntoString("  #");
        return {};
    }
    struct Word {
        juce::String text;
        bool exclude=false,exact=false;
    };
    using Filter=std::vector<Word>;
    static Filter query(const juce::String& raw){
        Filter result;
        for(auto w:juce::StringArray::fromTokens(raw.trim()," \t","")){
            Word key;
            if(w.startsWithChar('-')&&w.length()>1){key.exclude=true;w=w.substring(1);}
            if(w.startsWithChar('#')){key.exact=true;w=w.substring(1);}
            key.text=fold(w);
            if(key.text.isNotEmpty()||key.exact)result.push_back(key);
        }
        return result;
    }
    bool matches(const juce::File& file,const juce::String& terms,const Filter& keys)const{
        if(keys.empty())return true;
        auto* list=find(file);
        for(auto& token:keys){
            bool match=!token.exact&&holdsText(terms,token.text);
            if(!match&&list)for(auto& value:*list){
                if(token.exact?(token.text.isEmpty()||fold(value)==token.text):holdsText(fold(value),token.text)){match=true;break;}
            }
            if(match==token.exclude)return false;
        }
        return true;
    }
};
}
