#pragma once

#include "public.sdk/source/vst/vstaudioeffect.h"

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

private:
    void resetVoice ();
    void updateEnvelopeIncrements ();
    void handleNoteOn (Steinberg::int16 pitch, Steinberg::int32 noteId, float velocity);
    void handleNoteOff (Steinberg::int16 pitch, Steinberg::int32 noteId);
    void renderFrames (float* outL, float* outR, Steinberg::int32 startFrame, Steinberg::int32 endFrame,
                       bool& anyNonZero);

    double sampleRate_ {44100.0};
    double gain_ {0.7};

    // Minimal single-voice state for verifying MIDI-to-audio instrument behavior.
    bool noteHeld_ {false};
    bool voiceActive_ {false};
    Steinberg::int16 activePitch_ {-1};
    Steinberg::int32 activeNoteId_ {-1};
    double phase_ {0.0};
    double phaseIncrement_ {0.0};
    double velocity_ {0.0};
    double envelope_ {0.0};
    double attackIncrement_ {0.0};
    double releaseIncrement_ {0.0};
};

} // namespace GoldenOrchid
