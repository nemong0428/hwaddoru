#pragma once
#include <JuceHeader.h>

namespace hw {
// Run on the JUCE message thread in an isolated child process. The caller
// supplies a trusted single-class VST3 and a fresh JSON file in a private
// working directory, and enforces a timeout outside this process.
// Status: 0 passed, 1 failed (report written), 2 unable to write the report.
int runPluginCheck(const juce::File& output, const juce::File& plugin);
// Self-test for the report writer: exact bytes, and no overwriting.
bool verifyPluginReport();
}
