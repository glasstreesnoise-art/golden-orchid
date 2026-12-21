#include "goldenorchidcontroller.h"
#include "goldenorchidparamids.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"

#include <algorithm>

namespace GoldenOrchid {

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::initialize (Steinberg::FUnknown* context)
{
    const auto result = EditController::initialize (context);
    if (result != Steinberg::kResultOk)
    {
        return result;
    }

    auto* gainParam = new Steinberg::Vst::RangeParameter (
        STR16 ("Gain"), kGainId, STR16 ("%"), 0.0, 100.0, kDefaultGain * 100.0, 0,
        Steinberg::Vst::ParameterInfo::kCanAutomate);
    parameters.addParameter (gainParam);

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::terminate ()
{
    return EditController::terminate ();
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::setComponentState (Steinberg::IBStream* state)
{
    if (state == nullptr)
    {
        return Steinberg::kResultFalse;
    }

    Steinberg::IBStreamer streamer (state, kLittleEndian);
    Steinberg::int32 version = 0;
    if (!streamer.readInt32 (version))
    {
        return Steinberg::kResultFalse;
    }

    if (version >= 1)
    {
        double savedGain = kDefaultGain;
        if (!streamer.readDouble (savedGain))
        {
            return Steinberg::kResultFalse;
        }
        setParamNormalized (kGainId, std::clamp (savedGain, 0.0, 1.0));
    }

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::IPlugView* PLUGIN_API Controller::createView (Steinberg::FIDString /*name*/)
{
    // Milestone 1 uses the host's built-in generic editor (supported in Cubase 12 and Cubase 15).
    return nullptr;
}

} // namespace GoldenOrchid
