#pragma once

#include "public.sdk/source/vst/vsteditcontroller.h"

namespace GoldenOrchid {

class Controller final : public Steinberg::Vst::EditController
{
public:
    Controller () = default;
    ~Controller () override = default;

    static Steinberg::FUnknown* createInstance (void* /*context*/)
    {
        return static_cast<Steinberg::Vst::IEditController*> (new Controller ());
    }

    Steinberg::tresult PLUGIN_API initialize (Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate () override;
    Steinberg::tresult PLUGIN_API setComponentState (Steinberg::IBStream* state) override;
    Steinberg::IPlugView* PLUGIN_API createView (Steinberg::FIDString name) override;
};

} // namespace GoldenOrchid
