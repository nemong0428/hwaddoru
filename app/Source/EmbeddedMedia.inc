// Single-file projects. The serialized path is only a lookup key. It never
// selects the cache location, and a bad attachment cannot fall back to disk.
namespace embedded {
constexpr size_t maxBytes=128*1024*1024;
constexpr int maxFiles=4096;
// Model self-tests exercise the real read/write transactions in an isolated directory.
thread_local const File* testRoot=nullptr;
Result invalid(){return Result::fail(String::fromUTF8("프로젝트에 포함된 미디어를 확인하세요."));}
String suffix(const String& name){
    const auto ext=name.fromLastOccurrenceOf(".",false,false).toLowerCase();
    for(auto x:{"wav","flac","aif","aiff","mp3","m4a","ogg","sf2"})if(ext==x)return "."+ext;
    return {};
}
template<typename F> Result paths(Project& p,F visit){
    for(auto& t:p.tracks){
        for(auto& c:t.audioClips)if(auto r=visit(c.file);r.failed())return r;
        if(t.instrument=="drumsampler")for(auto& [key,pad]:t.drumPads)for(auto* path:pad.files())if(auto r=visit(*path);r.failed())return r;
        if(t.frozenFile.isNotEmpty())if(auto r=visit(t.frozenFile);r.failed())return r;
        if(t.instrument=="gm"&&t.pluginXml.isNotEmpty())if(auto r=visit(t.pluginXml);r.failed())return r;
    }
    return Result::ok();
}
Result pack(Project& p,var& result){
    std::map<String,String> stored;
    std::set<String> ids;
    size_t remaining=maxBytes;
    Array<var> rows;
    auto status=paths(p,[&](String& path){
        if(auto found=stored.find(path);found!=stored.end()){path=found->second;return Result::ok();}
        const auto ext=suffix(path);
        if(ext.isEmpty()||!File::isAbsolutePath(path))return invalid();
        File source(path);
        const auto size=source.getSize();
        if(project25::linked(source)||!source.existsAsFile()||size<=0)
            return Result::fail(String::fromUTF8("미디어 원본을 확인하세요 · ")+source.getFileName());
        if(size>(int64)remaining||stored.size()>=maxFiles)
            return Result::fail(String::fromUTF8("단일 프로젝트에 포함할 미디어는 최대 128 MiB, 4,096개입니다."));
        FileInputStream input(source);
        MemoryBlock data;
        if(!input.openedOk()||input.readIntoMemoryBlock(data,(int)size)!=(size_t)size||
           input.getStatus().failed()||source.getSize()!=size)return invalid();
        const auto digest=SHA256(data).toHexString();
        const auto key="Media/"+digest+ext;
        if(ids.insert(key).second){
            remaining-=data.getSize();
            auto row=object();
            put(row,"path",key);put(row,"sha256",digest);
            put(row,"data",Base64::toBase64(data.getData(),data.getSize()));
            rows.add(row);
        }
        stored.emplace(path,key);path=key;
        return Result::ok();
    });
    if(status.failed())return status;
    for(auto& t:p.tracks)if(t.frozenFile.isNotEmpty())t.freezeStamp=freezeSignature(p,t);
    result=rows;
    return Result::ok();
}
Result cache(const File& file,const MemoryOutputStream& bytes){
    auto matches=[&](){
        if(project25::linked(file)||file.getSize()!=(int64)bytes.getDataSize())return false;
        FileInputStream in(file);
        if(!in.openedOk())return false;
        char buffer[16384];
        for(size_t offset=0;offset<bytes.getDataSize();){
            const int count=(int)std::min(sizeof(buffer),bytes.getDataSize()-offset);
            if(in.read(buffer,count)!=count||std::memcmp(buffer,(const char*)bytes.getData()+offset,(size_t)count)!=0)return false;
            offset+=(size_t)count;
        }
        return in.getStatus().wasOk();
    };
    if(project25::linked(file))return invalid();
    if(!file.exists()){
        const auto dir=file.getParentDirectory();
        TemporaryFile tmp(file,dir.getChildFile(".hw-embedded-"+Uuid().toString()+".tmp"));
        const auto draft=tmp.getFile();
        if(project25::linked(dir)||draft.exists()||project25::linked(draft)||
           !draft.appendData(bytes.getData(),bytes.getDataSize()))return invalid();
        // Another window may have already published the same content.
        if(project25::linked(dir)||(!project25::moveNew(draft,file)&&!file.exists()))return invalid();
    }
    return matches()?Result::ok():invalid();
}
Result unpack(Project& p,const var& payload){
    const auto* rows=payload.getArray();
    if(!rows||rows->size()>maxFiles)return invalid();
    std::map<String,String> targets;
    auto check=paths(p,[&](String& key){
        if(key.isEmpty()||key.length()>4096||suffix(key).isEmpty())return invalid();
        targets.emplace(key,String());
        return targets.size()<=maxFiles?Result::ok():invalid();
    });
    if(check.failed()||targets.size()!=(size_t)rows->size())return invalid();
    auto root=testRoot?*testRoot:File::getSpecialLocation(File::userApplicationDataDirectory);
    if(root==File()||project25::linked(root))return invalid();
    for(auto name:{"Hwaddoru","EmbeddedMedia"}){
        root=root.getChildFile(name);
        if(project25::linked(root)||root.createDirectory().failed()||project25::linked(root))
            return Result::fail(String::fromUTF8("화또루 미디어 캐시를 열 수 없습니다."));
    }
    size_t remaining=maxBytes;
    for(const auto& row:*rows){
        if(!row.isObject()||!row["path"].isString()||!row["data"].isString()||!row["sha256"].isString())return invalid();
        const auto key=row["path"].toString();
        auto found=targets.find(key);
        if(found==targets.end()||found->second.isNotEmpty())return invalid();
        const auto text=row["data"].toString();
        const auto length=text.getNumBytesAsUTF8();
        if(!length||length%4||length>4*((remaining+2)/3))return invalid();
        MemoryOutputStream bytes(length/4*3);
        if(!Base64::convertFromBase64(bytes,text)||bytes.getDataSize()>remaining||
           Base64::toBase64(bytes.getData(),bytes.getDataSize())!=text)return invalid();
        remaining-=bytes.getDataSize();
        const auto digest=SHA256(bytes.getData(),bytes.getDataSize()).toHexString();
        if(digest!=row["sha256"].toString())return invalid();
        const auto target=root.getChildFile(digest+suffix(key));
        if(auto r=cache(target,bytes);r.failed())return r;
        found->second=target.getFullPathName();
    }
    p.embedMedia=true;
    return paths(p,[&](String& key){key=targets.at(key);return Result::ok();});
}
}
