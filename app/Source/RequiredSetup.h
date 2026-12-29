#pragma once
#include "SetupScan.h"
#include <functional>

namespace hw::setup {
// The missing products one consent covers: everything, one row or what a project needs.
struct InstallPlan {
    bool essentials=false,supermassive=false,ott=false,famisynth=false;
    static InstallPlan recommended(const Summary& s,bool hasFami){
        return {!s.missing.isEmpty(),!s.supermassive,!s.ott,!hasFami};
    }
    static InstallPlan focused(const Summary& s,bool hasFami,const Selection& allowed){
        auto plan=recommended(s,hasFami);
        plan.essentials&=allowed.contains(AddOn::essentials);
        plan.supermassive&=allowed.contains(AddOn::supermassive);
        plan.ott&=allowed.contains(AddOn::ott);
        plan.famisynth&=allowed.contains(AddOn::famisynth);
        return plan;
    }
    bool empty() const {return !essentials&&!supermassive&&!ott&&!famisynth;}
    std::vector<AddOn> localJobs() const {
        std::vector<AddOn> items;
        if(supermassive)items.push_back(AddOn::supermassive);
        if(ott)items.push_back(AddOn::ott);
        if(famisynth)items.push_back(AddOn::famisynth);
        return items;
    }
};

// Wait for two matching snapshots so the scanner doesn't open a half-written bundle.
// A second check covers installers which publish the VST3 before its shared resources.
struct InstallWatch {
    enum class Event { wait, scan, expired };
    void start(double now) {
        active=true; started=now; settledSince=now;
        last.clear(); checked=false; retried=false;
    }
    void stop() {active=false;}
    bool running() const {return active;}
    Event poll(double now,const juce::String& stamp) {
        if(!active)return Event::wait;
        if(now-started>=20*60*1000.){stop();return Event::expired;}
        if(stamp!=last){
            last=stamp;settledSince=now;checked=false;retried=false;
            return Event::wait;
        }
        if(!checked && now-settledSince>=2000.){
            checked=true;return Event::scan;
        }
        if(!retried && now-settledSince>=15000.){
            retried=true;return Event::scan;
        }
        return Event::wait;
    }
private:
    juce::String last;
    bool active=false,checked=false,retried=false;
    double started=0,settledSince=0;
};

// Polling covers the vendor's standard VST3 paths. Discovery and validation still
// run in the isolated scanner before a result can be saved.
juce::String effectsStamp();
// The folder that holds FAMISYNTH-II: the copy Hwaddoru unpacked for its user, or the
// standard plug-in folders the maker's instructions name.
juce::File famisynthFolder();
juce::File famisynthFolder(const std::vector<juce::File>& places);
// The maker's presets. They may be missing, the instrument works without them.
juce::Array<juce::File> famisynthPresets();
// Puts the vendor's verified Windows ZIP into a new folder. Same result codes as RequiredTask.
int unpackFamisynth(const juce::File& zip,const juce::File& target,const std::function<bool()>& cancelled);
// Removes installer copies older than a day. A newer one may still be running.
void tidyInstallers();
void tidyInstallers(const juce::File& parent,const juce::String& pattern,juce::Time before);
bool verifyRequiredSetup();

// Essentials, Supermassive and OTT open the official installer. FAMISYNTH-II has none, so its
// ZIP is unpacked. 2 download failed, 3 to 5 unexpected file, 6 existing files in the way, 8 cleanup failed.
class AddOnTask {
public:
    bool start(AddOn);
    int poll(); // -1 busy, 0 installer opened or files ready, positive error
    // The download is done and Windows may be asking the user to allow the installer.
    bool opening()const;
    ~AddOnTask();
private:
   #if JUCE_WINDOWS
    struct Job;
    std::shared_ptr<Job> job;
   #else
    juce::ChildProcess child;
    // Closing the view releases this token. A helper can finish cleaning up
    // its image and staging folder, but cannot then install or launch.
    std::unique_ptr<juce::TemporaryFile> session;
   #endif
};
}
