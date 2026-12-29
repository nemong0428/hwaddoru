// Included inside hw::update. All installation paths use the same compiled-in
// manifest, including local media. Never write through a linked/external root.
namespace {
constexpr const char* legacyCatalogHash="4f80abe802c0287b1bb4a167cb924250efdd93a5923ca8c6acaa9623ee35ca37";
String libraryTitle(const String& id){
    return id=="vcsl"?"VCSL":id=="salamander"?"Salamander Grand Piano":"VSCO 2 CE";
}
String librarySize(const String& id){
    int64 packed=0,unpacked=0;
    for(const auto& p:libraryParts)if(id==p.id){packed+=p.archive.size;unpacked+=p.archive.unpacked;}
    auto gb=[](int64 n){return String(n/1.0e9,2)+" GB";};
    return ko("받기 ")+gb(packed)+ko("    설치 후 ")+gb(unpacked);
}
bool localFile(const File& file,const LibraryFile& item,const std::function<bool()>& stop){
    return file.existsAsFile()&&!file.isSymbolicLink()&&file.getSize()==item.size&&fileHash(file,stop)==item.sha256;
}
bool cleanRoot(const File& dir){
    return !dir.isSymbolicLink()&&!dir.getChildFile("Licenses").isSymbolicLink();
}
}

Result Service::samplesNow(){
    return installLibrary(state().library,installParent().getChildFile("libraries"),true);
}

Result Service::installLibrary(const String& id,const File& media,bool allowDownload){
    if(!isSampleLibrary(id))return Result::fail(ko("라이브러리를 찾지 못했습니다."));
    auto stop=[this]{return threadShouldExit();};
    const auto base=defaultSamples21(),target=base.getChildFile(id);
    const auto stage=base.getChildFile("."+id+"-v1.part");
    const auto partial=stage.getChildFile("SampleLibraries"),ready=partial.getChildFile(id);
    auto failWrite=Result::fail(ko("저장 공간과 쓰기 권한을 확인하세요. ")+base.getFullPathName());
    const auto damaged=Result::fail(ko("파일 검증 실패 · 설치 파일을 확인하고 다시 시도하세요."));
    const auto cancelled=Result::fail({});
    auto progress=[&](String line){
        set([&](State& s){
            s.sampleLine=libraryTitle(id)+"   "+line;s.unpacking=true;s.done=s.total=0;
            s.samplesReady=false;s.sampleProblem=false;
        });
    };
    auto complete=[&](String line){
        set([&](State& s){s.samplesReady=true;s.sampleProblem=false;s.done=s.total;s.sampleLine=libraryTitle(id)+"   "+line;});
        return Result::ok();
    };
    refreshSamples21();
    const auto existing=sampleInfo21(id);
    const auto source=existing.folder;
    progress(ko("기존 설치 확인 중…"));
    // Reuse a healthy combined/external pack, including its original catalogue.
    // If damaged, install in the managed directory, leaving the original untouched.
    if(existing.banks&&source!=target){
        const auto catalog=source.getChildFile("catalog.json");
        const bool legacy=fileHash(catalog,stop)==legacyCatalogHash;
        bool healthy=true;
        for(const auto& part:libraryParts)if(id==part.id)for(const auto& item:libraryFiles){
            if(String(item.archive)!=part.archive.name||(legacy&&String(item.path)=="catalog.json"))continue;
            if(stop())return cancelled;
            if(!localFile(source.getChildFile(item.path),item,stop)){healthy=false;break;}
        }
        if(stop())return cancelled;
        if(healthy)return complete(ko("기존 설치 확인 완료"));
    }
    if(stop())return cancelled;
    if(base.isSymbolicLink()||!cleanRoot(target)||stage.isSymbolicLink()||partial.isSymbolicLink()||
       !cleanRoot(ready)||stage.createDirectory().failed()||!writable(stage))return failWrite;
    // Bank-sized checkpoints. A stale marker alone never proves the bytes survived.
    std::vector<const LibraryPart*> missing;
    std::vector<Swap> changes;
    int64 need=0,largest=0;
    int checked=0;
    for(const auto& part:libraryParts)if(id==part.id){
        const auto& pack=part.archive;
        progress(ko("파일 검사 중  ")+String(++checked));
        bool requirePart=false;
        for(const auto& item:libraryFiles)if(String(item.archive)==pack.name){
            const auto dest=target.getChildFile(item.path),temp=ready.getChildFile(item.path);
            if(stop())return cancelled;
            if(dest.isSymbolicLink()||temp.isSymbolicLink())return failWrite;
            if(localFile(dest,item,stop))continue;
            changes.push_back({temp,dest});
            if(localFile(temp,item,stop))continue;
            // Preserve a damaged external/legacy folder. Its intact banks
            // can seed a managed repair without downloading those parts.
            if(source!=File()&&source!=target&&String(item.path).endsWith(".pcm")){
                const auto old=source.getChildFile(item.path);
                if(localFile(old,item,stop)&&ready.createDirectory().wasOk()){
                    bool copied=false;
                   #if JUCE_MAC
                    if(!temp.exists())copied=::clonefile(old.getFullPathName().toRawUTF8(),temp.getFullPathName().toRawUTF8(),0)==0;
                   #endif
                    if(!copied&&!stop())copied=old.copyFileTo(temp);
                    if(copied&&localFile(temp,item,stop))continue;
                }
            }
            requirePart=true;
        }
        if(requirePart){
            missing.push_back(&part);
            need+=pack.unpacked;
            if(!media.getChildFile(pack.name).existsAsFile())largest=jmax(largest,(int64)pack.size);
        }
    }
    if(stop())return cancelled;
    const auto free=stage.getBytesFreeOnVolume();
    if(need&&free>0&&free<need+largest+(int64(128)<<20))
        return Result::fail(ko("저장 공간이 부족합니다. ")+File::descriptionOfSizeInBytes(need+largest+(int64(128)<<20))+ko(" 이상 비워 주세요."));
    // One scale across every missing archive. Local media and network downloads
    // both contribute their packed bytes, then the bytes extracted to staging.
    int64 total=need,offset=0;
    for(const auto* part:missing)total+=part->archive.size;
    int index=0;
    for(const auto* part:missing){
        if(stop())return cancelled;
        const auto& p=part->archive;
        const auto local=media.getChildFile(p.name);
        const bool fromDisk=local.existsAsFile();
        const auto prefix=libraryTitle(id)+"   "+String(++index)+" / "+String((int)missing.size())+"   ";
        set([&](State& s){
            s.sampleLine=prefix+(fromDisk?ko("파일 검사 중…"):ko("받는 중…"));
            s.done=offset;s.total=total;s.unpacking=fromDisk;
        });
        auto zip=fromDisk?local:stage.getChildFile("download.zip");
        if(!fromDisk&&!allowDownload)return Result::fail(ko("설치 파일 없음 · ")+p.name);
        auto result=fromDisk?(zip.getSize()==p.size&&fileHash(zip,stop)==p.sha256?Result::ok():damaged)
            :fetch({p.name,libraryDownloads()+samplePackTag+"/"+p.name,p.sha256,p.size},zip,offset,total);
        if(result.wasOk())result=inspectArchive(zip,"SampleLibraries/"+id,p.unpacked);
        if(result.wasOk()){
            offset+=p.size;
            set([&](State& s){s.done=offset;s.unpacking=true;s.sampleLine=prefix+ko("압축 푸는 중…");});
            result=unpack(zip,stage,stop,[&](int64 bytes){
                // Leave the last step for checksum verification and atomic replacement.
                set([&](State& s){s.done=jmin(total-1,offset+bytes);});
            });
            offset+=p.unpacked;
        }
        if(!fromDisk&&!zip.isSymbolicLink())zip.deleteFile();
        if(result.failed())return result;
        set([&](State& s){s.sampleLine=prefix+ko("음원 확인 중…");});
        for(const auto& item:libraryFiles)if(String(item.archive)==p.name)
            if(!localFile(ready.getChildFile(item.path),item,stop))return stop()?cancelled:damaged;
    }
    if(stop())return cancelled;
    // Only verified, changed files participate. Keep the previous set if a mapped
    // Windows bank is locked or if any move fails. Never swap the library parent.
    const auto backup=stage.getChildFile("old-"+Uuid().toString());
    if(!changes.empty()&&!replaceItems(changes,backup))
        return Result::fail(ko("사용 중인 음색을 닫고 다시 시도하세요. 기존 파일 보관 위치 · ")+backup.getFullPathName());
    if(!inspectBanks21(target,id).banks)return damaged;
    if(linkedSamples21(id)){
        if(!linkSamples21(target,id))return failWrite;
    }else refreshSamples21();
    if(sampleInfo21(id).folder!=target)return damaged;
    if(!changes.empty())backup.deleteRecursively(false);
    // Discard only our own known staging files, never a user's other files.
    for(const auto& part:libraryParts)if(id==part.id)for(const auto& item:libraryFiles)
        if(String(item.archive)==part.archive.name)ready.getChildFile(item.path).deleteFile();
    ready.getChildFile("Licenses").deleteFile();ready.deleteFile();partial.deleteFile();stage.deleteFile();
    return complete(changes.empty()?ko("기존 설치 확인 완료"):ko("설치 완료 · 사용 중인 음색은 프로젝트를 다시 열면 바뀝니다."));
}

