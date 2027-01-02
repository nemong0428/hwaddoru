#pragma once
#include <string>
#include <vector>

namespace hw {
// Windows mixes everything a shared output plays into one format. JUCE asks which formats
// Windows accepts, and Windows also accepts more channels than there are: it folds them
// into the first two. Such a channel is no output of its own.
struct SharedOutput12 {std::wstring name;int channels=0;};
std::vector<SharedOutput12> sharedOutputs12(); // Empty except on Windows.
}
