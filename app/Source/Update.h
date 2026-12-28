#pragma once
#include <JuceHeader.h>
#include <optional>

namespace hw {
class Studio;
}
namespace hw::update {
// "1.0.0" or "1.0.0-rc.5", with an optional leading v. rc 0 is the finished release.
struct Version {
    std::array<int,3> number{};
    int rc=0;
    static std::optional<Version> parse(juce::String);
    bool newerThan(const Version&)const;
};
struct Download {juce::String name,url,sha256;juce::int64 size=0;};
struct Release {
    juce::String version,page;
    std::optional<Download> app; // Empty when there is no verifiable file for this platform.
    bool newer()const;
};
// GitHub's "latest release" answer. Downloads outside this repository are ignored.
std::optional<Release> readRelease(const juce::String& json,const juce::String& source,const juce::String& fileSuffix);

struct State {
    enum class Task {none,check,app,samples} task=Task::none;
    juce::String line,sampleLine;
    bool problem=false,sampleProblem=false,appReady=false,samplesReady=false,unpacking=false;
    juce::int64 done=0,total=0;
    std::optional<Release> release;
    bool busy()const{return task!=Task::none;}
    bool newer()const{return release&&release->newer();}
};

// One background job at a time. Closing the window does not stop a download.
class Service final:public juce::ChangeBroadcaster,private juce::Thread {
public:
    Service();
    ~Service()override;
    State state()const;
    void startup();              // Removes leftovers, then checks once a day if allowed.
    void check(),fetchApp(),fetchSamples(),cancel();
    bool automatic()const;
    bool setAutomatic(bool);
private:
    void run()override;
    bool begin(State::Task);
    void set(std::function<void(State&)>);
    juce::Result checkNow(),appNow(),samplesNow();
    juce::Result fetch(const Download&,const juce::File&);
    void tidy();
    mutable juce::CriticalSection lock;
    State current;
    bool first=false;
    juce::CriticalSection streamLock;
    juce::WebInputStream* stream=nullptr;
};
Service& service();
void shutdown();

// Accepts a loopback server only in explicitly enabled HWADDORU_UPDATE_TESTS builds.
bool setTestSource(const juce::String&);

// Why this copy cannot replace itself, or an empty string.
juce::String cannotInstall();
juce::String takeResult();       // What the last installation left to say, once.
bool samplesMissing();
void requestRestart(Studio&);    // Offers to save, quits, applies what is ready and reopens.
void handoff();                  // Called once the single-instance lock is released.

struct Swap {juce::File from,to;};
bool replaceItems(const std::vector<Swap>&,const juce::File& backup);
juce::Result inspectArchive(const juce::File& zip,const juce::String& root,juce::int64 limit);
juce::Result unpack(const juce::File& zip,const juce::File& folder,const std::function<bool()>& stop);

juce::Component* makePanel(Studio&);
bool verify();
}
