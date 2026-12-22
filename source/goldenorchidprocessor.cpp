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

double sanitizeNorm (double v, double fallback = 0.0) noexcept
{
    if (!std::isfinite (v)) return fallback;
    return std::clamp (v, 0.0, 1.0);
}
} // namespace

//------------------------------------------------------------------------
Processor::Processor ()
{
    setControllerClass (kControllerUID);
    for (int i = 0; i < kMaxParamId; ++i)
    {
        shadowParams_[i].store (0.0, std::memory_order_relaxed);
        pendingParams_[i] = 0.0;
        pendingParamMask_[i] = 0;
    }
    for (const auto& spec : kParamSpecs)
    {
        if (spec.id < kMaxParamId)
        {
            shadowParams_[spec.id].store (engine_.getParameter (spec.id), std::memory_order_relaxed);
        }
    }
    for (auto& slot : guiNoteQueue_) slot.store (0, std::memory_order_relaxed);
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

    isInitialized_.store (true, std::memory_order_release);
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::terminate ()
{
    isInitialized_.store (false, std::memory_order_release);
    isProcessing_.store (false, std::memory_order_release);
    isActive_.store (false, std::memory_order_release);
    clearPendingGuiActions ();
    return AudioEffect::terminate ();
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setActive (Steinberg::TBool state)
{
    if (state)
    {
        std::lock_guard<std::mutex> lock (stateMutex_);
        applyPendingStateIfAny ();
        clearPendingGuiActions ();
        isActive_.store (true, std::memory_order_release);
    }
    else
    {
        isProcessing_.store (false, std::memory_order_release);
        isActive_.store (false, std::memory_order_release);
        clearPendingGuiActions ();
        std::lock_guard<std::mutex> lock (stateMutex_);
        engine_.reset ();
    }
    return AudioEffect::setActive (state);
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setProcessing (Steinberg::TBool state)
{
    isProcessing_.store (state != 0, std::memory_order_release);
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::canProcessSampleSize (Steinberg::int32 symbolicSampleSize)
{
    return (symbolicSampleSize == Steinberg::Vst::kSample32 ||
            symbolicSampleSize == Steinberg::Vst::kSample64)
               ? Steinberg::kResultTrue
               : Steinberg::kResultFalse;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::setupProcessing (Steinberg::Vst::ProcessSetup& newSetup)
{
    std::lock_guard<std::mutex> lock (stateMutex_);
    sampleRate_ = (std::isfinite (newSetup.sampleRate) &&
                   newSetup.sampleRate > 8000.0 && newSetup.sampleRate <= 768000.0)
                      ? newSetup.sampleRate
                      : 44100.0;
    const int maxBlock = (newSetup.maxSamplesPerBlock > 0) ? newSetup.maxSamplesPerBlock : 1024;
    engine_.prepare (sampleRate_, maxBlock);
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
    const double sr = (std::isfinite (sampleRate_) && sampleRate_ > 8000.0) ? sampleRate_ : 44100.0;
    return static_cast<Steinberg::uint32> (std::ceil (sr * kTailMarginSeconds));
}

//------------------------------------------------------------------------
void Processor::pushGuiNote (int32_t pitch, bool isOn) noexcept
{
    if (pitch < 0 || pitch > 127) return;
    const uint32_t w = guiNoteWrite_.load (std::memory_order_relaxed);
    const uint32_t r = guiNoteRead_.load (std::memory_order_acquire);
    if ((w - r) >= kGuiNoteQueueSize) return; // queue full, avoid overwriting unread events
    const uint16_t packed = static_cast<uint16_t> ((pitch & 0x7F) | (isOn ? 0x100u : 0u));
    guiNoteQueue_[w & (kGuiNoteQueueSize - 1u)].store (packed, std::memory_order_relaxed);
    guiNoteWrite_.store (w + 1u, std::memory_order_release);
}

//------------------------------------------------------------------------
void Processor::clearPendingGuiActions () noexcept
{
    pendingGuiPanic_.store (false, std::memory_order_relaxed);
    pendingGuiLoopUndo_.store (false, std::memory_order_relaxed);
    pendingGuiLoopClear_.store (false, std::memory_order_relaxed);
    const uint32_t w = guiNoteWrite_.load (std::memory_order_relaxed);
    guiNoteRead_.store (w, std::memory_order_release);
}

//------------------------------------------------------------------------
void Processor::flushGuiActions () noexcept
{
    if (pendingGuiPanic_.exchange (false, std::memory_order_acq_rel))
    {
        engine_.panic ();
    }
    if (pendingGuiLoopUndo_.exchange (false, std::memory_order_acq_rel))
    {
        engine_.triggerLoopUndo ();
    }
    if (pendingGuiLoopClear_.exchange (false, std::memory_order_acq_rel))
    {
        engine_.triggerLoopClear ();
    }

    uint32_t r = guiNoteRead_.load (std::memory_order_relaxed);
    const uint32_t w = guiNoteWrite_.load (std::memory_order_acquire);
    while (r != w)
    {
        const uint16_t packed = guiNoteQueue_[r & (kGuiNoteQueueSize - 1u)].load (std::memory_order_relaxed);
        const int32_t pitch = static_cast<int32_t> (packed & 0x7Fu);
        const bool isOn = (packed & 0x100u) != 0u;
        if (isOn) engine_.handleNoteOn (pitch, 0.85f, 0);
        else      engine_.handleNoteOff (pitch, 0);
        ++r;
    }
    guiNoteRead_.store (r, std::memory_order_release);
}

//------------------------------------------------------------------------
void Processor::applyPendingStateIfAny () noexcept
{
    const uint32_t seq = pendingStateSeq_.load (std::memory_order_acquire);
    if (seq == appliedStateSeq_.load (std::memory_order_acquire)) return;

    std::unique_lock<std::mutex> lock (stateMutex_, std::try_to_lock);
    if (!lock.owns_lock ()) return; // retry next audio block without blocking

    // Restore loop events BEFORE kLoopStateId so saved Rec/Overdub never clears restored phrases.
    if (hasPendingLoop_)
    {
        engine_.setLoopEvents (pendingLoopEvents_.data (), pendingLoopCount_);
        shadowLoopCount_ = std::clamp<int32_t> (pendingLoopCount_, 0, kMaxLoopEvents);
        for (int32_t i = 0; i < shadowLoopCount_; ++i)
            shadowLoopEvents_[i] = pendingLoopEvents_[i];
        hasPendingLoop_ = false;
    }

    for (const auto& spec : kParamSpecs)
    {
        if (spec.id < kMaxParamId && pendingParamMask_[spec.id])
        {
            if (spec.id == kLoopStateId)
            {
                int32_t st = normToStep (pendingParams_[spec.id], 3);
                if (st == 2 || st == 3)
                    st = (engine_.getLoopEventCount () > 0) ? 1 : 0;
                const double safeLoopNorm = stepToNorm (st, 3);
                engine_.setParameter (spec.id, safeLoopNorm);
                shadowParams_[kLoopStateId].store (safeLoopNorm, std::memory_order_relaxed);
            }
            else if (spec.id != kPresetId && spec.id != kLoopUndoId &&
                     spec.id != kLoopClearId && spec.id != kPanicId)
            {
                engine_.setParameter (spec.id, pendingParams_[spec.id]);
            }
            pendingParamMask_[spec.id] = 0;
        }
    }
    if (pendingPresetIndex_ >= 0)
    {
        engine_.setPresetIndexSilently (pendingPresetIndex_);
        pendingPresetIndex_ = -1;
    }

    appliedStateSeq_.store (pendingStateSeq_.load (std::memory_order_relaxed), std::memory_order_release);
}

//------------------------------------------------------------------------
void Processor::syncShadowStateAfterProcess () noexcept
{
    // If a newer setState() is queued, do not overwrite shadow state with older engine state.
    if (pendingStateSeq_.load (std::memory_order_acquire) != appliedStateSeq_.load (std::memory_order_acquire))
        return;

    for (const auto& spec : kParamSpecs)
    {
        if (spec.id < kMaxParamId)
        {
            shadowParams_[spec.id].store (engine_.getParameter (spec.id), std::memory_order_relaxed);
        }
    }

    std::unique_lock<std::mutex> lock (stateMutex_, std::try_to_lock);
    if (lock.owns_lock () &&
        pendingStateSeq_.load (std::memory_order_relaxed) == appliedStateSeq_.load (std::memory_order_relaxed))
    {
        const int32_t lc = std::clamp<int32_t> (engine_.getLoopEventCount (), 0, kMaxLoopEvents);
        shadowLoopCount_ = lc;
        const auto* evs = engine_.getLoopEvents ();
        if (evs && lc > 0)
        {
            for (int32_t i = 0; i < lc; ++i) shadowLoopEvents_[i] = evs[i];
        }
    }
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::notify (Steinberg::Vst::IMessage* message)
{
    if (!message) return AudioEffect::notify (message);

    const char* msgId = message->getMessageID ();
    if (!msgId) return AudioEffect::notify (message);

    if (std::strcmp (msgId, "GuiNote") == 0)
    {
        if (auto* attrs = message->getAttributes ())
        {
            Steinberg::int64 pitch = -1;
            Steinberg::int64 isOn = 0;
            if (attrs->getInt ("pitch", pitch) == Steinberg::kResultOk &&
                attrs->getInt ("isOn", isOn) == Steinberg::kResultOk)
            {
                if (pitch >= 0 && pitch <= 127)
                {
                    pushGuiNote (static_cast<int32_t> (pitch), isOn != 0);
                }
            }
        }
        return Steinberg::kResultOk;
    }
    if (std::strcmp (msgId, "GuiPanic") == 0)
    {
        pendingGuiPanic_.store (true, std::memory_order_release);
        return Steinberg::kResultOk;
    }
    if (std::strcmp (msgId, "GuiLoopUndo") == 0)
    {
        pendingGuiLoopUndo_.store (true, std::memory_order_release);
        return Steinberg::kResultOk;
    }
    if (std::strcmp (msgId, "GuiLoopClear") == 0)
    {
        pendingGuiLoopClear_.store (true, std::memory_order_release);
        return Steinberg::kResultOk;
    }
    if (std::strcmp (msgId, "PollTelemetry") == 0)
    {
        if (!isInitialized_.load (std::memory_order_acquire))
            return Steinberg::kResultOk;
        // Delivered on UI/message thread (NEVER called from audio thread).
        // Reads lock-free seqlock telemetry snapshot without touching DSP state.
        bool expected = false;
        if (replyingTelemetry_.compare_exchange_strong (expected, true, std::memory_order_acq_rel))
        {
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
            replyingTelemetry_.store (false, std::memory_order_release);
        }
        return Steinberg::kResultOk;
    }

    return AudioEffect::notify (message);
}

//------------------------------------------------------------------------
void Processor::dispatchMidiEventsNoAudio (Steinberg::Vst::IEventList* events) noexcept
{
    if (!events) return;
    const Steinberg::int32 eventCount = events->getEventCount ();
    for (Steinberg::int32 i = 0; i < eventCount; ++i)
    {
        Steinberg::Vst::Event event {};
        if (events->getEvent (i, event) != Steinberg::kResultOk) continue;

        if (event.type == Steinberg::Vst::Event::kNoteOnEvent)
        {
            if (event.noteOn.pitch < 0 || event.noteOn.pitch > 127) continue;
            if (std::isfinite (event.noteOn.velocity) && event.noteOn.velocity > 0.0f)
                engine_.handleNoteOn (event.noteOn.pitch, event.noteOn.velocity, event.sampleOffset);
            else
                engine_.handleNoteOff (event.noteOn.pitch, event.sampleOffset);
        }
        else if (event.type == Steinberg::Vst::Event::kNoteOffEvent)
        {
            if (event.noteOff.pitch < 0 || event.noteOff.pitch > 127) continue;
            engine_.handleNoteOff (event.noteOff.pitch, event.sampleOffset);
        }
    }
}

//------------------------------------------------------------------------
void Processor::renderAudioSlice (float* outL, float* outR, Steinberg::int32 numFrames,
                                  Steinberg::Vst::IEventList* events, Steinberg::int32& eventCursor,
                                  Steinberg::int32 blockOffset, double hostBpm, bool hostPlaying) noexcept
{
    Steinberg::int32 rendered = 0;
    const Steinberg::int32 eventCount = events ? events->getEventCount () : 0;

    while (eventCursor < eventCount)
    {
        Steinberg::Vst::Event event {};
        if (events->getEvent (eventCursor, event) != Steinberg::kResultOk)
        {
            ++eventCursor;
            continue;
        }

        const Steinberg::int32 relOff = event.sampleOffset - blockOffset;
        if (relOff >= numFrames)
        {
            // Belongs to a later chunk
            break;
        }

        const Steinberg::int32 evOff = std::clamp<Steinberg::int32> (relOff, rendered, numFrames);
        if (evOff > rendered)
        {
            engine_.processBlock (outL + rendered, outR + rendered, evOff - rendered, hostBpm, hostPlaying);
            rendered = evOff;
        }

        if (event.type == Steinberg::Vst::Event::kNoteOnEvent)
        {
            if (event.noteOn.pitch >= 0 && event.noteOn.pitch <= 127)
            {
                if (std::isfinite (event.noteOn.velocity) && event.noteOn.velocity > 0.0f)
                    engine_.handleNoteOn (event.noteOn.pitch, event.noteOn.velocity, event.sampleOffset);
                else
                    engine_.handleNoteOff (event.noteOn.pitch, event.sampleOffset);
            }
        }
        else if (event.type == Steinberg::Vst::Event::kNoteOffEvent)
        {
            if (event.noteOff.pitch >= 0 && event.noteOff.pitch <= 127)
                engine_.handleNoteOff (event.noteOff.pitch, event.sampleOffset);
        }

        ++eventCursor;
    }

    if (rendered < numFrames)
    {
        engine_.processBlock (outL + rendered, outR + rendered, numFrames - rendered, hostBpm, hostPlaying);
    }
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Processor::process (Steinberg::Vst::ProcessData& data)
{
    // 0. Apply any thread-safe setState() update queued while active (never blocks audio thread)
    applyPendingStateIfAny ();

    // 1. Read host tempo & transport state BEFORE applying params/MIDI so BPM-synced engines match immediately
    double hostBpm = lastHostBpm_;
    bool hostPlaying = false;
    if (data.processContext != nullptr)
    {
        if ((data.processContext->state & Steinberg::Vst::ProcessContext::kTempoValid) != 0 &&
            std::isfinite (data.processContext->tempo) &&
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
                    if (queue->getPoint (p, sampleOffset, val) == Steinberg::kResultTrue &&
                        std::isfinite (val))
                    {
                        engine_.setParameter (pid, static_cast<double> (val));
                    }
                }
            }
            else
            {
                Steinberg::int32 sampleOffset = 0;
                Steinberg::Vst::ParamValue val = 0.0;
                if (queue->getPoint (numPoints - 1, sampleOffset, val) == Steinberg::kResultTrue &&
                    std::isfinite (val))
                {
                    engine_.setParameter (pid, static_cast<double> (val));
                }
            }
        }
    }

    // 3. Apply pending interactive GUI actions (lock-free SPSC queue, never drops NoteOff)
    flushGuiActions ();

    const bool isDouble = (data.symbolicSampleSize == Steinberg::Vst::kSample64);
    const bool isFloat = (data.symbolicSampleSize == Steinberg::Vst::kSample32);

    if (data.numSamples <= 0 || data.numOutputs <= 0 || data.outputs == nullptr ||
        (!isFloat && !isDouble))
    {
        // Parameter/event-only flush (e.g. Cubase / FL Studio)
        dispatchMidiEventsNoAudio (data.inputEvents);
        syncShadowStateAfterProcess ();
        return Steinberg::kResultOk;
    }

    auto& outputBus = data.outputs[0];
    bool anyNonZero = false;
    Steinberg::int32 eventCursor = 0;

    if (isFloat)
    {
        if (outputBus.numChannels >= 2 && outputBus.channelBuffers32 != nullptr &&
            outputBus.channelBuffers32[0] != nullptr && outputBus.channelBuffers32[1] != nullptr)
        {
            float* outL = outputBus.channelBuffers32[0];
            float* outR = outputBus.channelBuffers32[1];
            renderAudioSlice (outL, outR, data.numSamples, data.inputEvents, eventCursor, 0, hostBpm, hostPlaying);
            for (Steinberg::int32 i = 0; i < data.numSamples; ++i)
            {
                if (!std::isfinite (outL[i]) || !std::isfinite (outR[i]) ||
                    std::fabs (outL[i]) > 1.0e-7f || std::fabs (outR[i]) > 1.0e-7f)
                {
                    anyNonZero = true;
                    break;
                }
            }
            for (Steinberg::int32 ch = 2; ch < outputBus.numChannels; ++ch)
            {
                if (outputBus.channelBuffers32[ch] != nullptr)
                    std::memset (outputBus.channelBuffers32[ch], 0,
                                 static_cast<size_t> (data.numSamples) * sizeof (float));
            }
            outputBus.silenceFlags = anyNonZero ? 0ULL : 0x3ULL;
        }
        else if (outputBus.numChannels == 1 && outputBus.channelBuffers32 != nullptr &&
                 outputBus.channelBuffers32[0] != nullptr)
        {
            float* outM = outputBus.channelBuffers32[0];
            Steinberg::int32 offset = 0;
            while (offset < data.numSamples)
            {
                const Steinberg::int32 chunk = std::min<Steinberg::int32> (data.numSamples - offset, kScratchFrames);
                renderAudioSlice (scratchL_.data (), scratchR_.data (), chunk, data.inputEvents,
                                  eventCursor, offset, hostBpm, hostPlaying);
                for (Steinberg::int32 i = 0; i < chunk; ++i)
                {
                    const float m = 0.5f * (scratchL_[i] + scratchR_[i]);
                    outM[offset + i] = m;
                    if (!anyNonZero && (!std::isfinite (m) || std::fabs (m) > 1.0e-7f)) anyNonZero = true;
                }
                offset += chunk;
            }
            outputBus.silenceFlags = anyNonZero ? 0ULL : 0x1ULL;
        }
        else
        {
            dispatchMidiEventsNoAudio (data.inputEvents);
        }
    }
    else // isDouble (64-bit audio processing)
    {
        if (outputBus.numChannels >= 2 && outputBus.channelBuffers64 != nullptr &&
            outputBus.channelBuffers64[0] != nullptr && outputBus.channelBuffers64[1] != nullptr)
        {
            double* outL = outputBus.channelBuffers64[0];
            double* outR = outputBus.channelBuffers64[1];
            Steinberg::int32 offset = 0;
            while (offset < data.numSamples)
            {
                const Steinberg::int32 chunk = std::min<Steinberg::int32> (data.numSamples - offset, kScratchFrames);
                renderAudioSlice (scratchL_.data (), scratchR_.data (), chunk, data.inputEvents,
                                  eventCursor, offset, hostBpm, hostPlaying);
                for (Steinberg::int32 i = 0; i < chunk; ++i)
                {
                    const float l = scratchL_[i];
                    const float r = scratchR_[i];
                    outL[offset + i] = static_cast<double> (l);
                    outR[offset + i] = static_cast<double> (r);
                    if (!anyNonZero && (!std::isfinite (l) || !std::isfinite (r) ||
                                        std::fabs (l) > 1.0e-7f || std::fabs (r) > 1.0e-7f))
                        anyNonZero = true;
                }
                offset += chunk;
            }
            for (Steinberg::int32 ch = 2; ch < outputBus.numChannels; ++ch)
            {
                if (outputBus.channelBuffers64[ch] != nullptr)
                    std::memset (outputBus.channelBuffers64[ch], 0,
                                 static_cast<size_t> (data.numSamples) * sizeof (double));
            }
            outputBus.silenceFlags = anyNonZero ? 0ULL : 0x3ULL;
        }
        else if (outputBus.numChannels == 1 && outputBus.channelBuffers64 != nullptr &&
                 outputBus.channelBuffers64[0] != nullptr)
        {
            double* outM = outputBus.channelBuffers64[0];
            Steinberg::int32 offset = 0;
            while (offset < data.numSamples)
            {
                const Steinberg::int32 chunk = std::min<Steinberg::int32> (data.numSamples - offset, kScratchFrames);
                renderAudioSlice (scratchL_.data (), scratchR_.data (), chunk, data.inputEvents,
                                  eventCursor, offset, hostBpm, hostPlaying);
                for (Steinberg::int32 i = 0; i < chunk; ++i)
                {
                    const float m = 0.5f * (scratchL_[i] + scratchR_[i]);
                    outM[offset + i] = static_cast<double> (m);
                    if (!anyNonZero && (!std::isfinite (m) || std::fabs (m) > 1.0e-7f)) anyNonZero = true;
                }
                offset += chunk;
            }
            outputBus.silenceFlags = anyNonZero ? 0ULL : 0x1ULL;
        }
        else
        {
            dispatchMidiEventsNoAudio (data.inputEvents);
        }
    }

    // 4. Mirror parameters/loop snapshot for lock-free getState() without touching host messaging
    // NOTE: No allocateMessage()/sendMessage() on the audio thread (critical for FL Studio 21 & all hosts).
    syncShadowStateAfterProcess ();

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
        const double safeGain = sanitizeNorm (savedGain, kDefaultGain);

        std::lock_guard<std::mutex> lock (stateMutex_);
        pendingParams_[kGainId] = safeGain;
        pendingParamMask_[kGainId] = 1;
        shadowParams_[kGainId].store (safeGain, std::memory_order_relaxed);
        pendingStateSeq_.fetch_add (1u, std::memory_order_release);
        if (!isActive_.load (std::memory_order_acquire))
        {
            engine_.setParameter (kGainId, safeGain);
            pendingParamMask_[kGainId] = 0;
            appliedStateSeq_.store (pendingStateSeq_.load (std::memory_order_relaxed), std::memory_order_release);
        }
        return Steinberg::kResultOk;
    }

    if (version >= 2)
    {
        Steinberg::int32 paramCount = 0;
        if (!streamer.readInt32 (paramCount)) return Steinberg::kResultFalse;
        paramCount = std::clamp (paramCount, 0, 256);

        std::array<double, kMaxParamId> parsedParams {};
        std::array<uint8_t, kMaxParamId> parsedMask {};
        int32_t parsedPreset = -1;

        for (Steinberg::int32 i = 0; i < paramCount; ++i)
        {
            Steinberg::int32 pidRaw = 0;
            double val = 0.0;
            if (!streamer.readInt32 (pidRaw) || !streamer.readDouble (val))
                return Steinberg::kResultFalse;
            const auto pid = static_cast<Steinberg::uint32> (pidRaw);
            if (pid >= kMaxParamId) continue;
            const double safeVal = sanitizeNorm (val, 0.0);
            if (pid == kPresetId)
            {
                parsedPreset = normToStep (safeVal, kNumFactoryPresets - 1);
                parsedParams[kPresetId] = stepToNorm (parsedPreset, kNumFactoryPresets - 1);
                parsedMask[kPresetId] = 1;
            }
            else if (pid != kLoopUndoId && pid != kLoopClearId && pid != kPanicId)
            {
                parsedParams[pid] = safeVal;
                parsedMask[pid] = 1;
            }
        }

        // Optional saved MIDI Chord Looper phrase (including empty 0-event phrase to clear previous loop)
        bool hasLoop = false;
        Steinberg::int32 loopCount = 0;
        std::array<LoopChordEvent, kMaxLoopEvents> parsedLoop {};
        if (streamer.readInt32 (loopCount) && loopCount >= 0)
        {
            hasLoop = true;
            loopCount = std::clamp (loopCount, 0, kMaxLoopEvents);
            for (Steinberg::int32 i = 0; i < loopCount; ++i)
            {
                double beatOffset = 0.0, durationBeats = 1.0;
                Steinberg::int32 root = 60, q = 0, ext = 0, active = 0;
                float vel = 0.8f;
                if (!streamer.readDouble (beatOffset) || !streamer.readDouble (durationBeats) ||
                    !streamer.readInt32 (root) || !streamer.readFloat (vel) ||
                    !streamer.readInt32 (q) || !streamer.readInt32 (ext) || !streamer.readInt32 (active))
                {
                    loopCount = i;
                    break;
                }
                LoopChordEvent ev {};
                ev.beatOffset    = std::isfinite (beatOffset) ? std::clamp (beatOffset, 0.0, 32.0) : 0.0;
                ev.durationBeats = std::isfinite (durationBeats) ? std::clamp (durationBeats, 0.15, 32.0) : 1.0;
                ev.rootMidi      = static_cast<int8_t> (std::clamp<int> (root, 0, 127));
                ev.velocity      = std::isfinite (vel) ? std::clamp (vel, 0.05f, 1.0f) : 0.8f;
                ev.chordQuality  = static_cast<uint8_t> (std::clamp<int> (q, 0, 6));
                ev.extMask       = static_cast<uint8_t> (ext & 0x0F);
                ev.active        = active ? 1u : 0u;
                parsedLoop[i] = ev;
            }
        }

        std::lock_guard<std::mutex> lock (stateMutex_);
        for (uint32_t pid = 0; pid < kMaxParamId; ++pid)
        {
            if (parsedMask[pid])
            {
                pendingParams_[pid] = parsedParams[pid];
                pendingParamMask_[pid] = 1;
                shadowParams_[pid].store (parsedParams[pid], std::memory_order_relaxed);
            }
        }
        if (parsedPreset >= 0) pendingPresetIndex_ = parsedPreset;
        if (hasLoop)
        {
            pendingLoopEvents_ = parsedLoop;
            pendingLoopCount_ = loopCount;
            hasPendingLoop_ = true;
            shadowLoopEvents_ = parsedLoop;
            shadowLoopCount_ = loopCount;
        }
        pendingStateSeq_.fetch_add (1u, std::memory_order_release);

        if (!isActive_.load (std::memory_order_acquire))
        {
            if (hasPendingLoop_)
            {
                engine_.setLoopEvents (pendingLoopEvents_.data (), pendingLoopCount_);
                hasPendingLoop_ = false;
            }
            for (const auto& spec : kParamSpecs)
            {
                if (spec.id < kMaxParamId && pendingParamMask_[spec.id])
                {
                    if (spec.id == kLoopStateId)
                    {
                        int32_t st = normToStep (pendingParams_[spec.id], 3);
                        if (st == 2 || st == 3)
                            st = (engine_.getLoopEventCount () > 0) ? 1 : 0;
                        const double safeLoopNorm = stepToNorm (st, 3);
                        engine_.setParameter (spec.id, safeLoopNorm);
                        shadowParams_[kLoopStateId].store (safeLoopNorm, std::memory_order_relaxed);
                    }
                    else if (spec.id != kPresetId && spec.id != kLoopUndoId &&
                             spec.id != kLoopClearId && spec.id != kPanicId)
                    {
                        engine_.setParameter (spec.id, pendingParams_[spec.id]);
                    }
                    pendingParamMask_[spec.id] = 0;
                }
            }
            if (pendingPresetIndex_ >= 0)
            {
                engine_.setPresetIndexSilently (pendingPresetIndex_);
                pendingPresetIndex_ = -1;
            }
            appliedStateSeq_.store (pendingStateSeq_.load (std::memory_order_relaxed), std::memory_order_release);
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

    std::lock_guard<std::mutex> lock (stateMutex_);
    for (const auto& spec : kParamSpecs)
    {
        if (!streamer.writeInt32 (static_cast<Steinberg::int32> (spec.id))) return Steinberg::kResultFalse;
        const double val = (spec.id < kMaxParamId)
                               ? sanitizeNorm (shadowParams_[spec.id].load (std::memory_order_relaxed), spec.defaultNorm)
                               : spec.defaultNorm;
        if (!streamer.writeDouble (val)) return Steinberg::kResultFalse;
    }

    // Save MIDI Chord Looper phrase from race-free shadow copy
    const Steinberg::int32 loopCount = std::clamp<Steinberg::int32> (shadowLoopCount_, 0, kMaxLoopEvents);
    if (!streamer.writeInt32 (loopCount)) return Steinberg::kResultFalse;
    for (Steinberg::int32 i = 0; i < loopCount; ++i)
    {
        const auto& ev = shadowLoopEvents_[i];
        if (!streamer.writeDouble (ev.beatOffset) ||
            !streamer.writeDouble (ev.durationBeats) ||
            !streamer.writeInt32 (static_cast<Steinberg::int32> (ev.rootMidi)) ||
            !streamer.writeFloat (ev.velocity) ||
            !streamer.writeInt32 (static_cast<Steinberg::int32> (ev.chordQuality)) ||
            !streamer.writeInt32 (static_cast<Steinberg::int32> (ev.extMask)) ||
            !streamer.writeInt32 (static_cast<Steinberg::int32> (ev.active)))
        {
            return Steinberg::kResultFalse;
        }
    }

    return Steinberg::kResultOk;
}

} // namespace GoldenOrchid
