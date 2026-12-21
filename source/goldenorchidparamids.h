#pragma once

#include "pluginterfaces/vst/vsttypes.h"

namespace GoldenOrchid {

enum ParamIds : Steinberg::Vst::ParamID
{
    kGainId = 0
};

constexpr double kDefaultGain = 0.7;

} // namespace GoldenOrchid
