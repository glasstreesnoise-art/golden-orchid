#include "goldenorchidprocessor.h"
#include "goldenorchidcids.h"
#include "goldenorchidparamids.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GoldenOrchid {

namespace {
constexpr Steinberg::int32 kStateVersion = 2;
constexpr double kTailMarginSeconds = 3.5; // Generous tail for Golden Tape Echo & Reverb
} // namespace

//------------------------------------------------------------------------
Processor::Processor ()
{
    setControllerClass (kControllerUID);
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
        engine_.reset ();
    }
    return AudioEffect::setActive (state);
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::canProcessSampleSize (Steinberg::int32 symbolicSampleSize)
{
    return (symbolicSampleSize == Steinberg::Vst::kSample32)
               ? Steinberg::kResultTrue
               : Steinberg::kResultFalse;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setupProcessing (Steinberg::Vst::ProcessSetup& newSetup)
{
    sampleRate_ = (newSetup.sampleRate > 0.0) ? newSetup.sampleRate : 44100.0;
    const int maxBlock = (newSetup.maxSamplesPerBlock > 0) ? newSetup.maxSamplesPerBlock : 1024;
    engine_.prepare (sampleRate_, maxBlock);
    samplesSinceTelemetry_ = 0;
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
Steinberg::tresult PLUGIN_API Processor::notify (Steinberg::Vst::IMessage* message)
{
    if (!message) return AudioEffect::notify (message);

    const char* msgId = message->getMessageID ();
    if (msgId && std::strcmp (msgId, "GuiNote") == 0)
    {
        auto* attrs = message->getAttributes ();
        if (attrs)
        {
            Steinberg::int64 pitch = -1;
            Steinberg::int64 isOn = 0;
            if (attrs->getInt ("pitch", pitch) == Steinberg::kResultOk &&
                attrs->getInt ("isOn", isOn) == Steinberg::kResultOk)
            {
                if (pitch >= 0 && pitch <= 127)
                {
                    if (isOn) pendingGuiNoteOn_.store (static_cast<int32_t> (pitch));
                    else      pendingGuiNoteOff_.store (static_cast<int32_t> (pitch));
                }
            }
        }
        return Steinberg::kResultOk;
    }
    if (msgId && std::strcmp (msgId, "GuiPanic") == 0)
    {
        pendingGuiPanic_.store (true);
        return Steinberg::kResultOk;
    }
    if (msgId && std::strcmp (msgId, "GuiLoopUndo") == 0)
    {
        pendingGuiLoopUndo_.store (true);
        return Steinberg::kResultOk;
    }
    if (msgId && std::strcmp (msgId, "GuiLoopClear") == 0)
    {
        pendingGuiLoopClear_.store (true);
        return Steinberg::kResultOk;
    }

    return AudioEffect::notify (message);
}

//------------------------------------------------------------------------
void Processor::sendTelemetryIfDue () noexcept
{
    const int32_t interval = static_cast<int32_t> (sampleRate_ / 30.0); // ~30 Hz
    if (samplesSinceTelemetry_ < interval) return;
    samplesSinceTelemetry_ = 0;

    if (auto* msg = allocateMessage ())
    {
        msg->setMessageID ("Telemetry");
        if (auto* attrs = msg->getAttributes ())
        {
            UiTelemetry t {};
            engine_.copyTelemetry (t);
            attrs->setBinary ("data", &t, sizeof (UiTelemetry));
            sendMessage (msg);
        }
        msg->release ();
    }
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::process (Steinberg::Vst::ProcessData& data)
{
    // 1. Read host tempo & transport state BEFORE applying params/MIDI so BPM-synced engines match immediately
    double hostBpm = lastHostBpm_;
    bool hostPlaying = false;
    if (data.processContext != nullptr)
    {
        if ((data.processContext->state & Steinberg::Vst::ProcessContext::kTempoValid) != 0 &&
            data.processContext->tempo >= 40.0 && data.processContext->tempo <= 240.0)
        {
            hostBpm = data.processContext->tempo;
            lastHostBpm_ = hostBpm;
        }
        hostPlaying = (data.processContext->state & Steinberg::Vst::ProcessContext::kPlaying) != 0;
    }
    engine_.setHostTempoContext (hostBpm);

    // 2. Apply incoming VST3 parameter automation queues
    if (data.inputParameterChanges != nullptr)
    {
        const Steinberg::int32 numParams = data.inputParameterChanges->getParameterCount ();
        for (Steinberg::int32 i = 0; i < numParams; ++i)
        {
            auto* queue = data.inputParameterChanges->getParameterData (i);
            if (!queue) continue;
            const Steinberg::int32 numPoints = queue->getPointCount ();
            if (numPoints <= 0) continue;

            const auto pid = queue->getParameterId ();
            if (pid == kLoopUndoId || pid == kLoopClearId || pid == kPanicId)
            {
                // Process every point so momentary automation pulses inside one block are never dropped
                for (Steinberg::int32 p = 0; p < numPoints; ++p)
                {
                    Steinberg::int32 sampleOffset = 0;
                    Steinberg::Vst::ParamValue val = 0.0;
                    if (queue->getPoint (p, sampleOffset, val) == Steinberg::kResultTrue)
                    {
                        engine_.setParameter (pid, static_cast<double> (val));
                    }
                }
            }
            else
            {
                Steinberg::int32 sampleOffset = 0;
                Steinberg::Vst::ParamValue val = 0.0;
                if (queue->getPoint (numPoints - 1, sampleOffset, val) == Steinberg::kResultTrue)
                {
                    engine_.setParameter (pid, static_cast<double> (val));
                }
            }
        }
    }

    // 3. Apply pending interactive GUI actions (immune to parameter coalescing)
    if (pendingGuiPanic_.exchange (false))
    {
        engine_.panic ();
    }
    if (pendingGuiLoopUndo_.exchange (false))
    {
        engine_.triggerLoopUndo ();
    }
    if (pendingGuiLoopClear_.exchange (false))
    {
        engine_.triggerLoopClear ();
    }
    const int32_t guiOn = pendingGuiNoteOn_.exchange (-1);
    if (guiOn >= 0)
    {
        engine_.handleNoteOn (guiOn, 0.85f, 0);
    }
    const int32_t guiOff = pendingGuiNoteOff_.exchange (-1);
    if (guiOff >= 0)
    {
        engine_.handleNoteOff (guiOff, 0);
    }

    const bool hasValidOutput =
        (data.numSamples > 0 && data.numOutputs > 0 && data.outputs != nullptr &&
         data.outputs[0].numChannels >= 2 && data.outputs[0].channelBuffers32 != nullptr &&
         data.outputs[0].channelBuffers32[0] != nullptr && data.outputs[0].channelBuffers32[1] != nullptr);

    if (!hasValidOutput)
    {
        // Still dispatch incoming MIDI events when host runs parameter/event-only flush
        if (data.inputEvents != nullptr)
        {
            const Steinberg::int32 eventCount = data.inputEvents->getEventCount ();
            for (Steinberg::int32 i = 0; i < eventCount; ++i)
            {
                Steinberg::Vst::Event event {};
                if (data.inputEvents->getEvent (i, event) != Steinberg::kResultOk)
                    continue;
                if (event.type == Steinberg::Vst::Event::kNoteOnEvent)
                {
                    if (event.noteOn.velocity > 0.0f)
                        engine_.handleNoteOn (event.noteOn.pitch, event.noteOn.velocity, event.sampleOffset);
                    else
                        engine_.handleNoteOff (event.noteOn.pitch, event.sampleOffset);
                }
                else if (event.type == Steinberg::Vst::Event::kNoteOffEvent)
                {
                    engine_.handleNoteOff (event.noteOff.pitch, event.sampleOffset);
                }
            }
        }
        return Steinberg::kResultOk;
    }

    auto& outputBus = data.outputs[0];
    float* outL = outputBus.channelBuffers32[0];
    float* outR = outputBus.channelBuffers32[1];

    // 4. Render Golden Orchid audio sliced at exact MIDI event sample offsets (sample-accurate NoteOn/NoteOff)
    Steinberg::int32 rendered = 0;
    if (data.inputEvents != nullptr)
    {
        const Steinberg::int32 eventCount = data.inputEvents->getEventCount ();
        for (Steinberg::int32 i = 0; i < eventCount; ++i)
        {
            Steinberg::Vst::Event event {};
            if (data.inputEvents->getEvent (i, event) != Steinberg::kResultOk)
                continue;

            const Steinberg::int32 evOff = std::clamp<Steinberg::int32> (event.sampleOffset, rendered, data.numSamples);
            if (evOff > rendered)
            {
                engine_.processBlock (outL + rendered, outR + rendered, evOff - rendered, hostBpm, hostPlaying);
                rendered = evOff;
            }

            if (event.type == Steinberg::Vst::Event::kNoteOnEvent)
            {
                if (event.noteOn.velocity > 0.0f)
                    engine_.handleNoteOn (event.noteOn.pitch, event.noteOn.velocity, event.sampleOffset);
                else
                    engine_.handleNoteOff (event.noteOn.pitch, event.sampleOffset);
            }
            else if (event.type == Steinberg::Vst::Event::kNoteOffEvent)
            {
                engine_.handleNoteOff (event.noteOff.pitch, event.sampleOffset);
            }
        }
    }

    if (rendered < data.numSamples)
    {
        engine_.processBlock (outL + rendered, outR + rendered, data.numSamples - rendered, hostBpm, hostPlaying);
    }

    // 5. Accurate silence flags for DAW CPU optimization
    bool anyNonZero = false;
    for (Steinberg::int32 i = 0; i < data.numSamples; ++i)
    {
        if (std::fabs (outL[i]) > 1.0e-7f || std::fabs (outR[i]) > 1.0e-7f)
        {
            anyNonZero = true;
            break;
        }
    }
    outputBus.silenceFlags = anyNonZero ? 0ULL : 0x3ULL;

    samplesSinceTelemetry_ += data.numSamples;
    sendTelemetryIfDue ();

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setState (Steinberg::IBStream* state)
{
    if (state == nullptr) return Steinberg::kResultFalse;

    Steinberg::IBStreamer streamer (state, kLittleEndian);
    Steinberg::int32 version = 0;
    if (!streamer.readInt32 (version)) return Steinberg::kResultFalse;

    if (version == 1)
    {
        // Milestone 1 backwards compatibility
        double savedGain = kDefaultGain;
        if (!streamer.readDouble (savedGain)) return Steinberg::kResultFalse;
        engine_.setParameter (kGainId, std::clamp (savedGain, 0.0, 1.0));
        return Steinberg::kResultOk;
    }

    if (version >= 2)
    {
        Steinberg::int32 paramCount = 0;
        if (!streamer.readInt32 (paramCount)) return Steinberg::kResultFalse;
        paramCount = std::clamp (paramCount, 0, 256);

        for (Steinberg::int32 i = 0; i < paramCount; ++i)
        {
            Steinberg::int32 pidRaw = 0;
            double val = 0.0;
            if (!streamer.readInt32 (pidRaw) || !streamer.readDouble (val))
                return Steinberg::kResultFalse;
            const auto pid = static_cast<Steinberg::uint32> (pidRaw);
            const double clamped = std::clamp (val, 0.0, 1.0);
            if (pid == kPresetId)
            {
                // Preserve displayed preset index without overwriting custom saved parameter tweaks
                engine_.setPresetIndexSilently (normToStep (clamped, kNumFactoryPresets - 1));
            }
            else if (pid != kLoopUndoId && pid != kLoopClearId && pid != kPanicId)
            {
                engine_.setParameter (pid, clamped);
            }
        }

        // Optional saved MIDI Chord Looper phrase
        Steinberg::int32 loopCount = 0;
        if (streamer.readInt32 (loopCount) && loopCount > 0)
        {
            loopCount = std::clamp (loopCount, 0, kMaxLoopEvents);
            LoopChordEvent evs[kMaxLoopEvents] {};
            for (Steinberg::int32 i = 0; i < loopCount; ++i)
            {
                double beatOffset = 0.0, durationBeats = 1.0;
                Steinberg::int32 root = 60, q = 0, ext = 0, active = 0;
                float vel = 0.8f;
                if (!streamer.readDouble (beatOffset) || !streamer.readDouble (durationBeats) ||
                    !streamer.readInt32 (root) || !streamer.readFloat (vel) ||
                    !streamer.readInt32 (q) || !streamer.readInt32 (ext) || !streamer.readInt32 (active))
                    break;
                evs[i] = {beatOffset, durationBeats, static_cast<int8_t> (root), vel,
                          static_cast<uint8_t> (q), static_cast<uint8_t> (ext),
                          static_cast<uint8_t> (active)};
            }
            engine_.setLoopEvents (evs, loopCount);
        }
    }

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::getState (Steinberg::IBStream* state)
{
    if (state == nullptr) return Steinberg::kResultFalse;

    Steinberg::IBStreamer streamer (state, kLittleEndian);
    if (!streamer.writeInt32 (kStateVersion)) return Steinberg::kResultFalse;

    const auto count = static_cast<Steinberg::int32> (kParamSpecs.size ());
    if (!streamer.writeInt32 (count)) return Steinberg::kResultFalse;

    for (const auto& spec : kParamSpecs)
    {
        if (!streamer.writeInt32 (static_cast<Steinberg::int32> (spec.id))) return Steinberg::kResultFalse;
        if (!streamer.writeDouble (engine_.getParameter (spec.id))) return Steinberg::kResultFalse;
    }

    // Save MIDI Chord Looper phrase
    const Steinberg::int32 loopCount = static_cast<Steinberg::int32> (engine_.getLoopEventCount ());
    if (!streamer.writeInt32 (loopCount)) return Steinberg::kResultFalse;
    const auto* evs = engine_.getLoopEvents ();
    for (Steinberg::int32 i = 0; i < loopCount; ++i)
    {
        const auto& ev = evs[i];
        streamer.writeDouble (ev.beatOffset);
        streamer.writeDouble (ev.durationBeats);
        streamer.writeInt32 (static_cast<Steinberg::int32> (ev.rootMidi));
        streamer.writeFloat (ev.velocity);
        streamer.writeInt32 (static_cast<Steinberg::int32> (ev.chordQuality));
        streamer.writeInt32 (static_cast<Steinberg::int32> (ev.extMask));
        streamer.writeInt32 (static_cast<Steinberg::int32> (ev.active));
    }

    return Steinberg::kResultOk;
}

} // namespace GoldenOrchid
