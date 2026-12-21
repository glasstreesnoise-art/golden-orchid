#include "goldenorchidprocessor.h"
#include "goldenorchidcids.h"
#include "goldenorchidparamids.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

namespace {

constexpr Steinberg::int32 kStateVersion = 1;
constexpr double kTwoPi = 6.28318530717958647692;
constexpr double kAttackSeconds = 0.005;
constexpr double kReleaseSeconds = 0.015;
constexpr double kTailMarginSeconds = 0.020;

double midiNoteToFrequency (Steinberg::int16 pitch)
{
    return 440.0 * std::pow (2.0, (static_cast<double> (pitch) - 69.0) / 12.0);
}

} // namespace

//------------------------------------------------------------------------
Processor::Processor ()
{
    setControllerClass (kControllerUID);
    gain_ = kDefaultGain;
    updateEnvelopeIncrements ();
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::initialize (Steinberg::FUnknown* context)
{
    const auto result = AudioEffect::initialize (context);
    if (result != Steinberg::kResultOk)
    {
        return result;
    }

    addEventInput (STR16 ("Event In"), 1, Steinberg::Vst::BusTypes::kMain);
    addAudioOutput (STR16 ("Stereo Out"), Steinberg::Vst::SpeakerArr::kStereo,
                    Steinberg::Vst::BusTypes::kMain);

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::terminate ()
{
    return AudioEffect::terminate ();
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setActive (Steinberg::TBool state)
{
    if (!state)
    {
        resetVoice ();
    }
    return AudioEffect::setActive (state);
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::canProcessSampleSize (Steinberg::int32 symbolicSampleSize)
{
    if (symbolicSampleSize == Steinberg::Vst::kSample32)
    {
        return Steinberg::kResultTrue;
    }
    return Steinberg::kResultFalse;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setupProcessing (Steinberg::Vst::ProcessSetup& newSetup)
{
    sampleRate_ = (newSetup.sampleRate > 0.0) ? newSetup.sampleRate : 44100.0;
    updateEnvelopeIncrements ();
    if (activePitch_ >= 0)
    {
        phaseIncrement_ = (kTwoPi * midiNoteToFrequency (activePitch_)) / sampleRate_;
    }
    return AudioEffect::setupProcessing (newSetup);
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setBusArrangements (
    Steinberg::Vst::SpeakerArrangement* inputs, Steinberg::int32 numIns,
    Steinberg::Vst::SpeakerArrangement* outputs, Steinberg::int32 numOuts)
{
    if (numIns == 0 && numOuts == 1 && outputs != nullptr &&
        outputs[0] == Steinberg::Vst::SpeakerArr::kStereo)
    {
        return AudioEffect::setBusArrangements (inputs, numIns, outputs, numOuts);
    }
    return Steinberg::kResultFalse;
}

//------------------------------------------------------------------------
Steinberg::uint32 PLUGIN_API Processor::getTailSamples ()
{
    return static_cast<Steinberg::uint32> (std::ceil (sampleRate_ * kTailMarginSeconds));
}

//------------------------------------------------------------------------
void Processor::resetVoice ()
{
    noteHeld_ = false;
    voiceActive_ = false;
    activePitch_ = -1;
    activeNoteId_ = -1;
    phase_ = 0.0;
    phaseIncrement_ = 0.0;
    velocity_ = 0.0;
    envelope_ = 0.0;
}

//------------------------------------------------------------------------
void Processor::updateEnvelopeIncrements ()
{
    attackIncrement_ = 1.0 / std::max (1.0, sampleRate_ * kAttackSeconds);
    releaseIncrement_ = 1.0 / std::max (1.0, sampleRate_ * kReleaseSeconds);
}

//------------------------------------------------------------------------
void Processor::handleNoteOn (Steinberg::int16 pitch, Steinberg::int32 noteId, float velocity)
{
    if (velocity <= 0.0f)
    {
        handleNoteOff (pitch, noteId);
        return;
    }

    activePitch_ = pitch;
    activeNoteId_ = noteId;
    velocity_ = std::clamp (static_cast<double> (velocity), 0.0, 1.0);
    phaseIncrement_ = (kTwoPi * midiNoteToFrequency (pitch)) / sampleRate_;
    noteHeld_ = true;
    voiceActive_ = true;
}

//------------------------------------------------------------------------
void Processor::handleNoteOff (Steinberg::int16 pitch, Steinberg::int32 noteId)
{
    if (!noteHeld_)
    {
        return;
    }

    const bool matchesNoteId = (noteId >= 0 && activeNoteId_ >= 0 && noteId == activeNoteId_);
    const bool matchesPitch = (pitch == activePitch_);
    if (matchesNoteId || matchesPitch)
    {
        noteHeld_ = false;
    }
}

//------------------------------------------------------------------------
void Processor::renderFrames (float* outL, float* outR, Steinberg::int32 startFrame,
                              Steinberg::int32 endFrame, bool& anyNonZero)
{
    for (Steinberg::int32 i = startFrame; i < endFrame; ++i)
    {
        float sample = 0.0f;
        if (voiceActive_)
        {
            if (noteHeld_)
            {
                envelope_ = std::min (1.0, envelope_ + attackIncrement_);
            }
            else
            {
                envelope_ -= releaseIncrement_;
                if (envelope_ <= 1e-6)
                {
                    envelope_ = 0.0;
                    voiceActive_ = false;
                    activePitch_ = -1;
                    activeNoteId_ = -1;
                    phase_ = 0.0;
                }
            }

            if (voiceActive_)
            {
                // Scale slightly below full scale to keep headroom comfortable when testing in a DAW.
                const double s = std::sin (phase_) * velocity_ * envelope_ * gain_ * 0.5;
                sample = static_cast<float> (s);
                phase_ += phaseIncrement_;
                if (phase_ >= kTwoPi)
                {
                    phase_ -= kTwoPi;
                }
                if (sample != 0.0f)
                {
                    anyNonZero = true;
                }
            }
        }

        outL[i] = sample;
        outR[i] = sample;
    }
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::process (Steinberg::Vst::ProcessData& data)
{
    // Read parameter automation changes (also handles flush-only calls where numSamples == 0).
    if (data.inputParameterChanges != nullptr)
    {
        const Steinberg::int32 numParamsChanged = data.inputParameterChanges->getParameterCount ();
        for (Steinberg::int32 i = 0; i < numParamsChanged; ++i)
        {
            auto* paramQueue = data.inputParameterChanges->getParameterData (i);
            if (paramQueue != nullptr && paramQueue->getParameterId () == kGainId)
            {
                const Steinberg::int32 numPoints = paramQueue->getPointCount ();
                if (numPoints > 0)
                {
                    Steinberg::int32 sampleOffset = 0;
                    Steinberg::Vst::ParamValue value = gain_;
                    if (paramQueue->getPoint (numPoints - 1, sampleOffset, value) ==
                        Steinberg::kResultTrue)
                    {
                        gain_ = std::clamp (static_cast<double> (value), 0.0, 1.0);
                    }
                }
            }
        }
    }

    if (data.numSamples <= 0 || data.numOutputs <= 0 || data.outputs == nullptr)
    {
        return Steinberg::kResultOk;
    }

    auto& outputBus = data.outputs[0];
    if (outputBus.numChannels < 2 || outputBus.channelBuffers32 == nullptr ||
        outputBus.channelBuffers32[0] == nullptr || outputBus.channelBuffers32[1] == nullptr)
    {
        return Steinberg::kResultOk;
    }

    float* outL = outputBus.channelBuffers32[0];
    float* outR = outputBus.channelBuffers32[1];
    bool anyNonZero = false;
    Steinberg::int32 currentFrame = 0;

    if (data.inputEvents != nullptr)
    {
        const Steinberg::int32 eventCount = data.inputEvents->getEventCount ();
        for (Steinberg::int32 i = 0; i < eventCount; ++i)
        {
            Steinberg::Vst::Event event {};
            if (data.inputEvents->getEvent (i, event) != Steinberg::kResultOk)
            {
                continue;
            }

            const Steinberg::int32 eventFrame =
                std::clamp (event.sampleOffset, currentFrame, data.numSamples);
            if (eventFrame > currentFrame)
            {
                renderFrames (outL, outR, currentFrame, eventFrame, anyNonZero);
                currentFrame = eventFrame;
            }

            if (event.type == Steinberg::Vst::Event::kNoteOnEvent)
            {
                handleNoteOn (event.noteOn.pitch, event.noteOn.noteId, event.noteOn.velocity);
            }
            else if (event.type == Steinberg::Vst::Event::kNoteOffEvent)
            {
                handleNoteOff (event.noteOff.pitch, event.noteOff.noteId);
            }
        }
    }

    if (currentFrame < data.numSamples)
    {
        renderFrames (outL, outR, currentFrame, data.numSamples, anyNonZero);
    }

    outputBus.silenceFlags = anyNonZero ? 0ULL : 0x3ULL;
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setState (Steinberg::IBStream* state)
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
        gain_ = std::clamp (savedGain, 0.0, 1.0);
    }

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::getState (Steinberg::IBStream* state)
{
    if (state == nullptr)
    {
        return Steinberg::kResultFalse;
    }

    Steinberg::IBStreamer streamer (state, kLittleEndian);
    if (!streamer.writeInt32 (kStateVersion))
    {
        return Steinberg::kResultFalse;
    }
    if (!streamer.writeDouble (gain_))
    {
        return Steinberg::kResultFalse;
    }

    return Steinberg::kResultOk;
}

} // namespace GoldenOrchid
