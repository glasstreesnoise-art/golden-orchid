#pragma once

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"

namespace GoldenOrchid {

// Unique 128-bit VST3 class IDs for Golden Orchid (generated once; never reuse or change).
static const Steinberg::FUID kProcessorUID (0xCBD33EE8, 0x37F149D4, 0x9917619B, 0x31B803EA);
static const Steinberg::FUID kControllerUID (0x22DCB757, 0x586C4A46, 0x835CC97B, 0x80DDEF92);

#define kGoldenOrchidVST3Category Steinberg::Vst::PlugType::kInstrumentSynth

} // namespace GoldenOrchid
