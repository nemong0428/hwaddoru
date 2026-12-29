#include "RequiredSetup.h"
#include "Fami.h"
#include "KiloheartsWin.h"
#include "PrivateWin.h"

namespace hw::setup {
using namespace juce;

File famisynthFolder(){
   #if JUCE_MAC
    return privateFolder().getSiblingFile("FAMISYNTH-II");
   #else
    return File::getSpecialLocation(File::currentExecutableFile).getSiblingFile("Instruments/FAMISYNTH-II");
   #endif
}
bool famisynthInstalled(){
   #if JUCE_MAC
    return famiFolder().getChildFile("FAMISYNTH-II.component/Contents/MacOS/SeAu").existsAsFile();
   #else
    return famisynthFolder().getChildFile("FAMISYNTH-II.vst3").existsAsFile();
   #endif
}
// The same selection as app/tools/fetch_famisynth.py. A ZIP folder never becomes an output path.
int unpackFamisynth(const File& archive,const File& target,const std::function<bool()>& cancelled){
    constexpr int64 archiveSize=2156635;
    MemoryBlock bytes;
    FileInputStream input(archive);
    if(!input.openedOk()||input.getTotalLength()!=archiveSize||
       input.readIntoMemoryBlock(bytes,(ssize_t)archiveSize+1)!=(size_t)archiveSize||
       SHA256(bytes).toHexString()!="33c4190877707a4dc54ae749fe4b5ef61ea95a6adee8e502df507bf4ad888b66")return 3;
    const auto parent=target.getParentDirectory();
    if(target.exists()||target.isSymbolicLink())return 6;
    if(!parent.isDirectory()||parent.isSymbolicLink())return 1;
    const auto stage=parent.getChildFile(".fami-"+Uuid().toString());
    if(stage.exists()||stage.isSymbolicLink()||stage.getChildFile("Presets").createDirectory().failed())return 1;
    const ScopeGuard cleanup{[&]{stage.deleteRecursively(false);}};
    MemoryInputStream stream(bytes,false);
    ZipFile zip(stream);
    for(int i=0;i<zip.getNumEntries();++i){
        if(cancelled())return 1;
        const auto* entry=zip.getEntry(i);
        const auto path=entry->filename;
        if(path.endsWithChar('/'))continue;
        auto name=path.fromLastOccurrenceOf("/",false,false);
        if(name.endsWith(".pdf"))name="How to install - mu-station.pdf";
        else if(name.endsWith(".vstpreset"))name="Presets/"+name;
        else if(!path.contains("/into VST3 folder/FAMISYNTH-II/"))continue;
        if(entry->isSymbolicLink||name.containsAnyOf("\\:")||name.contains("..")||entry->uncompressedSize>int64(8)<<20)return 3;
        const auto out=stage.getChildFile(name);
        std::unique_ptr<InputStream> data(zip.createStreamForEntry(i));
        MemoryBlock content;
        if(out.exists()||!data||(int64)data->readIntoMemoryBlock(content,(ssize_t)entry->uncompressedSize+1)!=entry->uncompressedSize)return 3;
        if(!out.replaceWithData(content.getData(),content.getSize()))return 1;
    }
    if(SHA256(stage.getChildFile("FAMISYNTH-II.vst3")).toHexString()!="0bb4411ed1333cbd71ff45bc89af10e5633006ae3346ce71da25ac96380ff0f8")return 3;
    if(cancelled())return 1;
    return stage.moveFileTo(target)?0:target.exists()?6:1;
}

#if JUCE_WINDOWS
// This worker holds no references to the view or to user credentials.
struct AddOnTask::Job {
    std::atomic<int> result{-1};
    std::atomic<bool> cancelled{false};

    int download(String address,const File& target,int64 limit) const {
        const auto deadline=Time::getMillisecondCounterHiRes()+120000.;
        for(int hop=0;hop<=5 && !cancelled;++hop){
            if(!address.startsWithIgnoreCase("https://") || address.containsAnyOf("\r\n\\") ||
               address.substring(8).upToFirstOccurrenceOf("/",false,false).containsChar('@'))return 3;
            const auto url=URL::createWithoutParsing(address);
            if(url.getDomain().isEmpty() || Time::getMillisecondCounterHiRes()>=deadline)return 3;
            WebInputStream web(url,false);
            web.withConnectionTimeout(20000).withNumRedirectsToFollow(0)
               .withExtraHeaders("User-Agent: Hwaddoru/" JUCE_APPLICATION_VERSION_STRING "\r\n");
            if(!web.connect(nullptr))return 2;
            const int status=web.getStatusCode();
            if(status==301||status==302||status==303||status==307||status==308){
                auto location=web.getResponseHeaders()["Location"].trim();
                if(location.isEmpty())return 2;
                if(location.startsWith("//"))location="https:"+location;
                else if(location.startsWithChar('/'))location="https://"+url.getDomain()+location;
                else if(!location.containsChar(':'))location=url.getParentURL().getChildURL(location).toString(true);
                address=location;continue;
            }
            if(status!=200)return 2;
            const auto length=web.getTotalLength();
            if(length==0 || length>limit || target.exists() || target.isSymbolicLink())return 3;
            FileOutputStream out(target);
            if(!out.openedOk())return 1;
            HeapBlock<char> buffer(65536);
            int64 received=0;
            while(!cancelled && Time::getMillisecondCounterHiRes()<deadline){
                const int n=web.read(buffer,65536);
                if(n<=0){
                    out.flush();
                    if(out.getStatus().failed())return 1;
                    return received>0 && (length<0 || received==length) && !web.isError()?0:2;
                }
                received+=n;
                if(received>limit)return 3;
                if(!out.write(buffer,(size_t)n))return 1;
            }
            return 2;
        }
        return 2;
    }
    int run(AddOn product) const {
        const auto dir=File::getSpecialLocation(File::tempDirectory).getChildFile("Hwaddoru-"+Uuid().toString());
        if(dir.exists() || dir.isSymbolicLink() || dir.createDirectory().failed() || dir.isSymbolicLink())return 1;
        struct Cleanup {
            File folder;
            bool keep=false;
            ~Cleanup(){if(!keep&&!folder.isSymbolicLink())folder.deleteRecursively();}
        } cleanup{dir};
        if(product==AddOn::essentials){
            const auto file=dir.getChildFile("Kilohearts Installer.exe");
            if(auto code=download("https://kilohearts.com/data/install/_/win",file,64<<20))return code;
            if(cancelled)return 1;
            const int code=launchKilohearts(file);
            cleanup.keep=code==0; // The official installer may relaunch itself.
            return code;
        }
        const auto stop=[this]{return cancelled.load();};
        auto fetch=[&](const char* address,const win::Pinned& item){return download(address,dir.getChildFile(item.name),item.size);};
        if(product==AddOn::famisynth){
            const auto zip=dir.getChildFile("famisynth.zip");
            if(auto code=download("https://mu-station.chillout.jp/plugins/FAMISYNTH-II/FAMISYNTH-II_Win64bitVST3.zip",zip,2156635))return code;
            return unpackFamisynth(zip,famisynthFolder(),stop);
        }
        if(product==AddOn::ott){
            if(auto code=fetch("https://xferrecords.com/product_downloads/25/freeware",win::ottSetup))return code;
            if(auto code=fetch("https://github.com/ip7z/7zip/releases/download/26.06/7zr.exe",win::sevenSmall))return code;
            if(auto code=fetch("https://github.com/ip7z/7zip/releases/download/26.06/7z2606-x64.exe",win::sevenSetup))return code;
            return win::installOtt(dir,privateFolder(),stop);
        }
        if(auto code=fetch("https://valhallaproduction.s3.us-west-2.amazonaws.com/supermassive/ValhallaSupermassiveWin_V6_0_1.zip",win::supermassiveZip))return code;
        if(auto code=fetch("https://constexpr.org/innoextract/files/innoextract-1.9-windows.zip",win::innoZip))return code;
        return win::installSupermassive(dir,privateFolder(),stop);
    }
};

AddOnTask::~AddOnTask(){if(job)job->cancelled=true;}
bool AddOnTask::start(AddOn product){
    job=std::make_shared<Job>();
    return Thread::launch([task=job,product]{
        try {task->result=task->run(product);}
        catch(...){task->result=1;}
    });
}
int AddOnTask::poll(){return job->result.load();}
#else
AddOnTask::~AddOnTask()=default;
bool AddOnTask::start(AddOn product){
    auto scripts=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory().getChildFile("Resources");
    const bool effect=product==AddOn::supermassive||product==AddOn::ott;
    const auto script=scripts.getChildFile(effect?"PrivatePlugins-mac.sh":product==AddOn::famisynth?"FAMISYNTH-II-mac.sh":"Kilohearts-mac.sh");
    if(script.isSymbolicLink()||!script.existsAsFile())return false;
    session=std::make_unique<TemporaryFile>();
    const auto& token=session->getFile();
    if(token.exists()||token.isSymbolicLink()||token.create().failed())return false;
    StringArray args{"/bin/bash",script.getFullPathName(),"--session",token.getFullPathName()};
    if(effect)args.addArray({product==AddOn::ott?"ott":"supermassive",privateFolder().getFullPathName()});
    if(product==AddOn::famisynth)args.add(famisynthFolder().getFullPathName());
    return child.start(args,0);
}
int AddOnTask::poll(){
    if(child.isRunning())return -1;
    session.reset();
    return (int)child.getExitCode();
}
#endif

bool verifyRequiredSetup(){
    Summary example;
    example.missing.add("Delay");
    const auto all=InstallPlan::recommended(example,false);
    if(!all.essentials||all.localJobs()!=std::vector<AddOn>{AddOn::supermassive,AddOn::ott,AddOn::famisynth})return false;
    const auto onlyKh=InstallPlan::focused(example,{AddOn::essentials});
    const auto onlySuper=InstallPlan::focused(example,{AddOn::supermassive});
    if(!onlyKh.essentials||!onlyKh.localJobs().empty()||onlySuper.essentials||
       onlySuper.localJobs()!=std::vector<AddOn>{AddOn::supermassive}||
       !InstallPlan::focused(example,{AddOn::ott,AddOn::famisynth}).empty())return false;
    example.supermassive=true;
    example.missing.clear();
    if(InstallPlan::recommended(example,true).localJobs()!=std::vector<AddOn>{AddOn::ott})return false;
    example.ott=true;
    if(!InstallPlan::recommended(example,true).empty()||
       InstallPlan::recommended(example,false).localJobs()!=std::vector<AddOn>{AddOn::famisynth})return false;
    InstallWatch watch;
    using Event=InstallWatch::Event;
    watch.start(0.);
    if(watch.poll(500.,"A")!=Event::wait||watch.poll(2500.,"AB")!=Event::wait||
       watch.poll(4500.,"AB")!=Event::scan||watch.poll(6500.,"AB")!=Event::wait||
       watch.poll(18000.,"AB")!=Event::scan||watch.poll(38500.,"AB")!=Event::wait||
       watch.poll(39500.,"ABC")!=Event::wait||watch.poll(42000.,"ABC")!=Event::scan)return false;
    watch.stop();
    if(watch.poll(44500.,"D")!=Event::wait||watch.running())return false;
    watch.start(45000.);
    if(watch.poll(45000.+1200000.,"E")!=Event::expired||watch.running())return false;

    const auto dir=File::getSpecialLocation(File::tempDirectory).getChildFile("hw-setup-"+Uuid().toString());
    if(dir.createDirectory().failed())return false;
    const ScopeGuard cleanup{[&]{dir.deleteRecursively(false);}};
    const auto never=[]{return false;};
    const auto file=dir.getChildFile("source.vst3");
    if(!file.replaceWithText("plug-in"))return false;
    // Anything but the vendor's exact archive is refused before a folder appears.
    if(unpackFamisynth(file,dir.getChildFile("fami"),never)!=3||dir.getChildFile("fami").exists())return false;
   #if JUCE_WINDOWS
    const auto hash=SHA256(file).toHexString();
    const win::Pinned plugin{"Test.vst3",file.getSize(),hash.toRawUTF8()};
    const auto folder=dir.getChildFile(String::fromUTF8("전용 폴더 🌠"));
    if(win::place(file,folder,plugin,[]{return true;})!=1||folder.getChildFile(plugin.name).exists())return false;
    if(win::place(dir.getChildFile("none.vst3"),folder,plugin,never)!=3)return false;
    if(win::place(file,folder,plugin,never)!=0||win::place(file,folder,plugin,never)!=0)return false;
    if(folder.getNumberOfChildFiles(File::findFilesAndDirectories)!=1||folder.getChildFile(plugin.name).loadFileAsString()!="plug-in")return false;
    // The user's own file with the same name stays.
    if(!folder.getChildFile(plugin.name).replaceWithText("other"))return false;
    if(win::place(file,folder,plugin,never)!=6||folder.getChildFile(plugin.name).loadFileAsString()!="other")return false;
   #endif
    return true;
}
}
