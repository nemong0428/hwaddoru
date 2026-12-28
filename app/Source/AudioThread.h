#pragma once
#include <JuceHeader.h>

namespace hw {
// The audio callback waits for the threads that render plug-ins and channels.
// Windows runs the callback in its "Pro Audio" class. Those threads have to be in it
// as well, or any busy program holds them back and the callback misses its deadline.
// Create it on the thread itself. Exports stay out, since they never have to be on time.
class AudioThreadClass {
  public:
    AudioThreadClass() = default;
    ~AudioThreadClass() { live(false); }
    void live(bool on) {
        if (on == wanted) return;
        wanted = on;
       #if JUCE_WINDOWS
        if (task != nullptr) {
            if (leave != nullptr) leave(task);
            task = nullptr;
        }
        unsigned long index = 0;
        if (on && enter != nullptr) task = enter(L"Pro Audio", &index);
       #endif
    }
    bool joined() const { return task != nullptr; }
    // The service can be turned off on a PC. The thread then keeps its normal priority.
    bool refused() const { return wanted && task == nullptr; }

  private:
    bool wanted = false;
    void* task = nullptr;
   #if JUCE_WINDOWS
    using Enter = void*(__stdcall*)(const wchar_t*, unsigned long*);
    using Leave = int(__stdcall*)(void*);
    juce::DynamicLibrary library{"avrt.dll"};
    Enter enter = (Enter)library.getFunction("AvSetMmThreadCharacteristicsW");
    Leave leave = (Leave)library.getFunction("AvRevertMmThreadCharacteristics");
   #endif
    JUCE_DECLARE_NON_COPYABLE(AudioThreadClass)
};
} // namespace hw
