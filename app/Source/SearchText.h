#pragma once
#include <JuceHeader.h>
#include <string_view>
namespace hw {
// JUCE 9.0.4 compares as many bytes as the word has characters. A Korean character takes
// three, so String::contains finds words that share only their first third.
inline bool holdsText(const juce::String& text,const juce::String& word) {
    return std::string_view(text.toRawUTF8()).find(word.toRawUTF8())!=std::string_view::npos;
}
inline bool startsWithText(const juce::String& text,const juce::String& word) {
    return std::string_view(text.toRawUTF8()).starts_with(word.toRawUTF8());
}
inline juce::String replaceText(const juce::String& text,const juce::String& from,const juce::String& to) {
    auto result=text.toStdString();
    const auto word=from.toStdString(),other=to.toStdString();
    if(word.empty())return text;
    for(size_t at=0;(at=result.find(word,at))!=std::string::npos;at+=other.size())result.replace(at,word.size(),other);
    return juce::String::fromUTF8(result.data(),(int)result.size());
}
}
