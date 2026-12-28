#include "RequiredSetup.h"
#include "KiloheartsWin.h"
#include "SupermassiveWin.h"

namespace hw::setup {
using namespace juce;
#if JUCE_WINDOWS
// This worker holds no references to the view or to user credentials.
struct RequiredTask::Job {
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
    int run(Required product) const {
        const auto dir=File::getSpecialLocation(File::tempDirectory).getChildFile("Hwaddoru-"+Uuid().toString());
        if(dir.exists() || dir.isSymbolicLink() || dir.createDirectory().failed() || dir.isSymbolicLink())return 1;
        struct Cleanup {
            File folder;
            bool keep=false;
            ~Cleanup(){if(!keep&&!folder.isSymbolicLink())folder.deleteRecursively();}
        } cleanup{dir};
        if(product==Required::essentials){
            const auto file=dir.getChildFile("Kilohearts Installer.exe");
            if(auto code=download("https://kilohearts.com/data/install/_/win",file,64<<20))return code;
            if(cancelled)return 1;
            const int code=launchKilohearts(file);
            cleanup.keep=code==0; // The official installer may relaunch itself.
            return code;
        }
        if(auto code=download("https://valhallaproduction.s3.us-west-2.amazonaws.com/supermassive/ValhallaSupermassiveWin_V6_0_1.zip",
                              dir.getChildFile("supermassive.zip"),3159342))return code;
        if(auto code=download("https://constexpr.org/innoextract/files/innoextract-1.9-windows.zip",
                              dir.getChildFile("innowin.zip"),520705))return code;
        return installSupermassive(dir,privateFolder(),[this]{return cancelled.load();});
    }
};

RequiredTask::~RequiredTask(){if(job)job->cancelled=true;}
bool RequiredTask::start(Required product){
    job=std::make_shared<Job>();
    return Thread::launch([task=job,product]{
        try {task->result=task->run(product);}
        catch(...){task->result=1;}
    });
}
int RequiredTask::poll(){return job->result.load();}
#else
RequiredTask::~RequiredTask()=default;
bool RequiredTask::start(Required product){
    auto scripts=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory().getParentDirectory().getChildFile("Resources");
    bool kh=product==Required::essentials;
    auto script=scripts.getChildFile(kh?"Kilohearts-mac.sh":"PrivatePlugins-mac.sh");
    if(script.isSymbolicLink()||!script.existsAsFile())return false;
    StringArray args{"/bin/bash",script.getFullPathName()};
    if(!kh)args.addArray({"supermassive",privateFolder().getFullPathName()});
    return child.start(args,0);
}
int RequiredTask::poll(){return child.isRunning()?-1:(int)child.getExitCode();}
#endif

bool verifyRequiredSetup(){
    Summary example;
    example.missing.add("Delay");
    auto both=InstallPlan(example);
    if(!both.essentials||!both.supermassive)return false;
    example.supermassive=true;
    auto one=InstallPlan(example);
    if(!one.essentials||one.supermassive)return false;
    example.missing.clear();
    if(!InstallPlan(example).empty())return false;
    example.supermassive=false;
    auto other=InstallPlan(example);
    if(other.essentials||!other.supermassive)return false;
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
    return watch.poll(45000.+1200000.,"E")==Event::expired&&!watch.running();
}
}
