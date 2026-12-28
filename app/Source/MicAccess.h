#pragma once
#include <functional>

namespace hw {
// macOS delivers silence, not an error, until the user allows the microphone.
// JUCE's RuntimePermissions only asks on Android. Windows fails to open the input.
#if defined(__APPLE__)
bool microphoneAllowed();
void requestMicrophone(std::function<void(bool)> done); // Replies on the message thread.
#else
inline bool microphoneAllowed(){return true;}
inline void requestMicrophone(std::function<void(bool)> done){done(true);}
#endif
}
