#pragma once
#include <JuceHeader.h>
#include <memory>

namespace hw {
class Studio;
namespace diagnostics {
// The host never instantiates an instrument to check its file. Each worker
// owns a single VST3 and exits before the next test starts.
enum class Task { discover, process, inspect };
std::unique_ptr<juce::KnownPluginList::CustomScanner> isolatedScanner();
enum class Status { pending, running, passed, silent, failed, timeout, stopped };
struct Result {
    Status status=Status::pending;
    juce::String detail,version;
    juce::PluginDescription description;
    juce::Array<juce::PluginDescription> types;
    juce::var data;
    bool completed() const noexcept {return status==Status::passed || status==Status::silent;}
};
class Worker {
public:
    Worker() = default;
    ~Worker();
    void start(Task, const juce::File&);
    bool poll();
    void stop();
    Result result;
    int remaining() const;
private:
    void finish(Status,juce::String);
    void terminate();
    Task task=Task::discover;
    juce::File folder, report, inspected;
    juce::ChildProcess child;
    double deadline=0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Worker)
};
bool isCommand(const juce::StringArray&);
int execute(const juce::StringArray&);
bool verify();
juce::Component* makePluginPanel(const juce::KnownPluginList&, std::function<void()>);
}
}
