#pragma once
#include <JuceHeader.h>

namespace hw {
// Translate display text only. Project keys, parameter IDs and saved values stay stable.
inline juce::String tr(const char* text) { return juce::translate(juce::String::fromUTF8(text)); }
// macOS file names may use decomposed Hangul; compose display text for the embedded font.
// Show a file or stored time. A damaged date can lie outside the range the
// Windows CRT converts, and formatting it there would end the process.
inline juce::String dateText(juce::Time time, const char* format) {
    const auto ms = time.toMilliseconds();
    if (ms < 0 || ms >= 32503593600000LL) return juce::String::fromUTF8("날짜 미상"); // 1970 to 2999
    return time.formatted(format);
}
inline juce::String displayText(const juce::String& text) {
#if JUCE_MAC || JUCE_IOS
    return text.convertToPrecomposedUnicode();
#else
    return text;
#endif
}
// Text holding halves of an emoji is not valid UTF-8. JUCE then reads the whole file
// as Windows-1252, which garbles every Korean character in it. Join matching halves
// and replace single ones. Valid text is returned unchanged.
juce::String repairText(const juce::String& text);
// Loads a file written by the app, repairing such text before it is decoded.
juce::String readText(const juce::File& file);
bool verifyTextRepair(const juce::File& folder);
void installKoreanTranslations();
}
