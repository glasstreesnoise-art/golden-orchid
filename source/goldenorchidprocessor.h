#pragma once

#include "dsp/instrument_engine.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <atomic>

namespace GoldenOrchid {

class Processor final : public Steinberg::Vst::AudioEffect
{
public:
    Processor ();
    ~Processor () override = default;

    static Steinberg::FUnknown* createInstance (void* /*context*/)
    {
        return static_cast<Steinberg::Vst::IAudioProcessor*> (new Processor ());
    }

    Steinberg::tresult PLUGIN_API initialize (Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate () override;
    Steinberg::tresult PLUGIN_API setActive (Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API canProcessSampleSize (Steinberg::int32 symbolicSampleSize) override;
    Steinberg::tresult PLUGIN_API setupProcessing (Steinberg::Vst::ProcessSetup& newSetup) override;
    Steinberg::tresult PLUGIN_API setBusArrangements (Steinberg::Vst::SpeakerArrangement* inputs,
                                                      Steinberg::int32 numIns,
                                                      Steinberg::Vst::SpeakerArrangement* outputs,
                                                      Steinberg::int32 numOuts) override;
    Steinberg::uint32 PLUGIN_API getTailSamples () override;
    Steinberg::tresult PLUGIN_API process (Steinberg::Vst::ProcessData& data) override;
    Steinberg::tresult PLUGIN_API setState (Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState (Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API notify (Steinberg::Vst::IMessage* message) override;

private:
    void sendTelemetryIfDue () noexcept;

    InstrumentEngine engine_ {};
    double sampleRate_ {44100.0};
    double lastHostBpm_ {110.0};
    int32_t samplesSinceTelemetry_ {0};

    // Pending triggers from GUI (atomic, real-time safe, immune to parameter coalescing)
    std::atomic<int32_t> pendingGuiNoteOn_ {-1};
    std::atomic<int32_t> pendingGuiNoteOff_ {-1};
    std::atomic<bool> pendingGuiPanic_ {false};
    std::atomic<bool> pendingGuiLoopUndo_ {false};
    std::atomic<bool> pendingGuiLoopClear_ {false};
};

} // namespace GoldenOrchid
