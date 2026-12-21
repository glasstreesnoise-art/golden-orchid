#pragma once

#include "music/music_types.h"
#include "public.sdk/source/vst/vsteditcontroller.h"

#include <atomic>
#include <mutex>

namespace GoldenOrchid {

class GoldenOrchidView;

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
    Steinberg::tresult PLUGIN_API setParamNormalized (Steinberg::Vst::ParamID tag,
                                                      Steinberg::Vst::ParamValue value) override;
    Steinberg::tresult PLUGIN_API notify (Steinberg::Vst::IMessage* message) override;
    Steinberg::IPlugView* PLUGIN_API createView (Steinberg::FIDString name) override;

    // Helpers invoked by our custom GUI
    void setParamFromGui (Steinberg::Vst::ParamID tag, double normValue);
    void applyPresetFromGui (int presetIndex);
    void sendGuiNote (int pitch, bool isOn);
    void sendGuiPanic ();
    void sendGuiLoopUndo ();
    void sendGuiLoopClear ();
    void copyTelemetry (UiTelemetry& out) const noexcept;
    void unregisterView (GoldenOrchidView* view) noexcept;

private:
    void registerAllParameters ();

    mutable std::mutex telemetryMutex_ {};
    UiTelemetry telemetry_ {};
    GoldenOrchidView* activeView_ {nullptr};
    bool applyingPreset_ {false};
};

} // namespace GoldenOrchid
