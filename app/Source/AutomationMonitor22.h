#pragma once
#include "Model.h"

namespace hw::automation {
// The Studio model stays untouched until commit. Read the gesture from the
// lane on the UI thread, without polling or locking the audio thread.
float monitor22(juce::Component* lane,const Track& track,int parameter,double beat);
}
