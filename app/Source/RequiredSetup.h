#pragma once
#include "SetupScan.h"

namespace hw::setup {
enum class Required { essentials, supermassive };

// One run never expands beyond the products named in the consent prompt.
struct InstallPlan {
    bool essentials, supermassive;
    explicit InstallPlan(const Summary& s): essentials(!s.missing.isEmpty()), supermassive(!s.supermassive) {}
    bool empty() const {return !essentials && !supermassive;}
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
juce::String essentialsStamp();
bool verifyRequiredSetup();

class RequiredTask {
public:
    bool start(Required);
    int poll(); // -1 busy, 0 successful launch/installation, positive error
    ~RequiredTask();
private:
   #if JUCE_WINDOWS
    struct Job;
    std::shared_ptr<Job> job;
   #else
    juce::ChildProcess child;
   #endif
};
}
