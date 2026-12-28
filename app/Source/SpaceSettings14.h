#pragma once

namespace hw {
struct SpaceSettings {
    float roomSize=.78f, damping=.48f, width=.85f;
    float preDelayMs=0.f, lowCutHz=0.f;
    bool operator==(const SpaceSettings&) const = default;
};
}
