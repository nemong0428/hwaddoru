#pragma once
#include "Studio.h"

namespace hw::transfer {
struct Source {
    juce::File file;
    bool dirty = false;
};
struct Item {
    juce::String kind, name, detail;
    bool attention = false;
};
struct Report {
    juce::String projectName, mediaName;
    int mediaCount = 0, missingCount = 0, externalCount = 0;
    juce::int64 bytes = 0, documentBytes = 0, folderBytes = 0;
    bool needsSave = false, checkFilename = false, embedded = false;
    std::vector<Item> items;
    juce::String action() const;
    juce::String summary() const;
    juce::String copyText() const;
};
Report inspect(const Project&, const Source&);
juce::Component* makePanel(Studio&, std::function<Source()> state, std::function<void()> relink);
bool verify(const juce::File& dir);
}

namespace hw::project25 {
juce::Component* makeCleanupPreview(const juce::File& file,const juce::File& root);
juce::Component* makeStart(const juce::File& data,std::function<void(int,juce::File)> launch);
}
