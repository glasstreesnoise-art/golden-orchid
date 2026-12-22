#include "instrument_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace GoldenOrchid {

//------------------------------------------------------------------------
InstrumentEngine::InstrumentEngine ()
{
    params_.fill (0.0);
    for (const auto& spec : kParamSpecs)
    {
        if (spec.id < kMaxParamId)
        {
            params_[spec.id] = spec.defaultNorm;
        }
    }
    loadFactoryPreset (0);
}

//------------------------------------------------------------------------
void InstrumentEngine::prepare (double sampleRate, int /*maxBlockSize*/) noexcept
{
    sampleRate_ = dsp::safeSampleRate (sampleRate);
    synth_.prepare (sampleRate_);
    bassSynth_.prepare (sampleRate_);
    drumSynth_.prepare (sampleRate_);
    tapeEcho_.prepare (sampleRate_);
    reverb_.prepare (sampleRate_);
    gainSm_.setSampleRate (sampleRate_, 8.0f);
    gainSm_.reset (static_cast<float> (params_[kGainId]));
    reset ();
}

//------------------------------------------------------------------------
void InstrumentEngine::reset () noexcept
{
    perf_.reset ();
    bassEngine_.reset ();
    drumSeq_.reset ();
    synth_.reset ();
    bassSynth_.reset ();
    drumSynth_.reset ();
    tapeEcho_.reset ();
    reverb_.reset ();
    heldRoot_ = -1;
    heldNoteCount_ = 0;
    chordHeld_.fill (0);
    directHeld_.fill (0);
    lastDirectBassPitch_ = -1;
    lastLoopTriggerRoot_ = -1;
    activeChord_ = ChordSnapshot {};
    telemetry_.peakL = 0.0f;
    telemetry_.peakR = 0.0f;
    telemetry_.echoActivity = 0.0f;
    telemetry_.activeVoices = 0;
    const uint32_t seq = telemetrySeq_.load (std::memory_order_relaxed);
    telemetrySeq_.store (seq + 1u, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    publishedTelemetry_ = telemetry_;
    telemetrySeq_.store (seq + 2u, std::memory_order_release);
}

//------------------------------------------------------------------------
void InstrumentEngine::setHostTempoContext (double hostBpm) noexcept
{
    if (std::isfinite (hostBpm) && hostBpm >= 40.0 && hostBpm <= 240.0)
    {
        hostBpm_ = hostBpm;
    }
}

//------------------------------------------------------------------------
double InstrumentEngine::effectiveBpm () const noexcept
{
    const bool useHostSync = params_[kHostSyncId] >= 0.5;
    const double internalBpm = 40.0 + params_[kBpmId] * 180.0;
    return (useHostSync && hostBpm_ >= 40.0 && hostBpm_ <= 240.0) ? hostBpm_ : internalBpm;
}

//------------------------------------------------------------------------
void InstrumentEngine::setPresetIndexSilently (int index) noexcept
{
    const int clamped = std::clamp (index, 0, kNumFactoryPresets - 1);
    params_[kPresetId] = stepToNorm (clamped, kNumFactoryPresets - 1);
}

//------------------------------------------------------------------------
void InstrumentEngine::setParameter (uint32_t paramId, double normValue) noexcept
{
    if (paramId >= kMaxParamId) return;
    if (!std::isfinite (normValue)) return;
    const double clamped = std::clamp (normValue, 0.0, 1.0);
    const double prev = params_[paramId];
    params_[paramId] = clamped;

    // Handle discrete triggers & immediate reactions
    if (paramId == kPresetId)
    {
        const int idx = normToStep (clamped, kNumFactoryPresets - 1);
        const int prevIdx = normToStep (prev, kNumFactoryPresets - 1);
        if (idx != prevIdx) loadFactoryPreset (idx);
    }
    else if (paramId == kPlayTierId)
    {
        const bool wasDirect = (static_cast<PlayTier> (normToStep (prev, 3)) == PlayTier::Direct);
        const bool isDirect = (static_cast<PlayTier> (normToStep (clamped, 3)) == PlayTier::Direct);
        if (wasDirect != isDirect && (heldNoteCount_ > 0 || lastDirectBassPitch_ >= 0))
        {
            panic ();
        }
    }
    else if (paramId == kBassModeId)
    {
        if (clamped < 0.125 && lastDirectBassPitch_ >= 0)
        {
            bassSynth_.noteOff (static_cast<int8_t> (lastDirectBassPitch_));
            lastDirectBassPitch_ = -1;
        }
    }
    else if (paramId == kLoopUndoId)
    {
        const bool nowOn = clamped >= 0.5;
        if (nowOn && !prevUndo_) looper_.undo ();
        prevUndo_ = nowOn;
    }
    else if (paramId == kLoopClearId)
    {
        const bool nowOn = clamped >= 0.5;
        if (nowOn && !prevClear_) looper_.clear ();
        prevClear_ = nowOn;
    }
    else if (paramId == kPanicId)
    {
        const bool nowOn = clamped >= 0.5;
        if (nowOn && !prevPanic_) panic ();
        prevPanic_ = nowOn;
    }
    else if (paramId == kLoopStateId)
    {
        const int st = normToStep (clamped, 3);
        looper_.setMode (static_cast<LooperMode> (st), readLooperParams (effectiveBpm ()));
    }
    else if (paramId == kLatchId)
    {
        const bool nowLatch = clamped >= 0.5;
        if (prevLatch_ && !nowLatch && heldNoteCount_ == 0)
        {
            MusicNoteEvent rel[32];
            int relCount = 0;
            perf_.forceReleaseAll (rel, relCount, 32);
            applyNoteEvents (rel, relCount, readSynthParams (), readBassSynthParams ());
            bassEngine_.noteOff ();
        }
        prevLatch_ = nowLatch;
    }
    else if (paramId == kVoicingDialId || paramId == kVoiceSpreadId ||
             paramId == kChordQualityId || paramId == kExt6Id ||
             paramId == kExt7Id || paramId == kExtMaj7Id || paramId == kExt9Id ||
             paramId == kKeyModeId || paramId == kKeyRootId || paramId == kScaleId ||
             paramId == kOctaveShiftId)
    {
        // Live re-voicing when a chord is held or latched!
        if (heldRoot_ >= 0 && (heldNoteCount_ > 0 || params_[kLatchId] >= 0.5))
        {
            const auto hp = readHarmonyParams ();
            if (hp.tier != PlayTier::Direct)
            {
                const int prevStep = static_cast<int> (prev * 12.0);
                const int curStep = static_cast<int> (clamped * 12.0);
                const bool discreteChange = (paramId != kVoicingDialId) || (prevStep != curStep);
                if (discreteChange)
                {
                    const auto nextChord = harmony_.buildChord (heldRoot_, hp);
                    if (nextChord.valid)
                    {
                        const double bpm = effectiveBpm ();
                        activeChord_ = nextChord;
                        MusicNoteEvent rel[32];
                        int relCount = 0;
                        perf_.forceReleaseAll (rel, relCount, 32);
                        applyNoteEvents (rel, relCount, readSynthParams (), readBassSynthParams ());
                        perf_.triggerChord (activeChord_, 0.82f, readPerfParams (bpm), sampleRate_);
                        bassEngine_.setChord (activeChord_, 0.82f, true, readBassParams (bpm));
                    }
                }
            }
        }
    }
}

//------------------------------------------------------------------------
double InstrumentEngine::getParameter (uint32_t paramId) const noexcept
{
    if (paramId >= kMaxParamId) return 0.0;
    return params_[paramId];
}

//------------------------------------------------------------------------
void InstrumentEngine::loadFactoryPreset (int index) noexcept
{
    const auto& p = getFactoryPreset (index);
    const bool perfLock = params_[kPerfLockId] >= 0.5;
    const bool fxLock = params_[kEchoLockId] >= 0.5;

    params_[kKeyRootId]     = stepToNorm (p.keyRoot, 11);
    params_[kScaleId]       = stepToNorm (p.scale, 9);
    params_[kVoiceSpreadId] = stepToNorm (p.voiceSpread, 3);
    params_[kVoicingDialId] = p.voicingDial;

    if (!perfLock)
    {
        params_[kPerfModeId]    = stepToNorm (p.perfMode, 5);
        params_[kPerfRateId]    = stepToNorm (p.perfRate, 7);
        params_[kPerfAmountId]  = p.perfAmount;
        params_[kPerfPatternId] = stepToNorm (p.perfPattern, 11);
    }

    params_[kSynthEngineId]    = stepToNorm (p.engine, 3);
    params_[kSynthCutoffId]    = p.cutoff;
    params_[kSynthResoId]      = p.reso;
    params_[kSynthAttackId]    = p.attack;
    params_[kSynthDecayId]     = p.decay;
    params_[kSynthSustainId]   = p.sustain;
    params_[kSynthReleaseId]   = p.release;
    params_[kSynthFilterEnvId] = p.filterEnv;
    params_[kSynthDetuneId]    = p.detune;
    params_[kSynthDriveId]     = p.drive;
    params_[kSynthChorusId]    = p.chorus;
    params_[kSynthToneId]      = p.tone;

    params_[kBassModeId]    = stepToNorm (p.bassMode, 4);
    params_[kBassPresetId]  = stepToNorm (p.bassPreset, 11);
    params_[kBassPatternId] = stepToNorm (p.bassPattern, 7);
    params_[kBassLevelId]   = p.bassLevel;

    params_[kDrumEnableId]  = p.drumOn ? 1.0 : 0.0;
    params_[kDrumPatternId] = stepToNorm (p.drumPattern, 19);
    params_[kDrumLevelId]   = p.drumLevel;

    if (!fxLock)
    {
        params_[kEchoEnableId]   = p.echoOn ? 1.0 : 0.0;
        params_[kEchoModeId]     = stepToNorm (p.echoMode, 3);
        params_[kEchoHeadModeId] = stepToNorm (p.echoHead, 10);
        params_[kEchoTimeId]     = p.echoTime;
        params_[kEchoFeedbackId] = p.echoFb;
        params_[kEchoSatId]      = p.echoSat;
        params_[kEchoWearId]     = p.echoWear;
        params_[kEchoWowId]      = p.echoWow;
        params_[kEchoFlutterId]  = p.echoFlutter;
        params_[kEchoMixId]      = p.echoMix;
        params_[kReverbMixId]    = p.revMix;
        params_[kReverbDecayId]  = p.revDecay;
    }
}

//------------------------------------------------------------------------
float InstrumentEngine::applyVelocityCurve (float vel) const noexcept
{
    const float v = dsp::clampf (vel, 0.05f, 1.0f);
    const int curve = normToStep (params_[kMidiVelCurveId], 3);
    switch (curve)
    {
        case 0: return std::sqrt (v);        // Soft
        case 1: return v;                    // Linear
        case 2: return v * v;                // Hard
        case 3: return 0.85f;                // Fixed
        default: return v;
    }
}

//------------------------------------------------------------------------
HarmonyParams InstrumentEngine::readHarmonyParams () const noexcept
{
    HarmonyParams h;
    h.keyMode     = params_[kKeyModeId] >= 0.5;
    h.keyRoot     = normToStep (params_[kKeyRootId], 11);
    h.scale       = static_cast<ScaleType> (normToStep (params_[kScaleId], 9));
    h.quality     = static_cast<ChordQuality> (normToStep (params_[kChordQualityId], 6));
    h.ext6        = params_[kExt6Id] >= 0.5;
    h.ext7        = params_[kExt7Id] >= 0.5;
    h.extMaj7     = params_[kExtMaj7Id] >= 0.5;
    h.ext9        = params_[kExt9Id] >= 0.5;
    h.tier        = static_cast<PlayTier> (normToStep (params_[kPlayTierId], 3));
    h.voicingDial = static_cast<float> (params_[kVoicingDialId]);
    h.spread      = static_cast<VoiceSpread> (normToStep (params_[kVoiceSpreadId], 3));
    h.octaveShift = normToStep (params_[kOctaveShiftId], 4) - 2;
    return h;
}

PerfParams InstrumentEngine::readPerfParams (double effectiveBpm) const noexcept
{
    PerfParams p;
    p.mode         = static_cast<PerfMode> (normToStep (params_[kPerfModeId], 5));
    p.rateIndex    = normToStep (params_[kPerfRateId], 7);
    p.amount       = static_cast<float> (params_[kPerfAmountId]);
    p.twoOctaves   = params_[kPerfOctavesId] >= 0.5;
    p.direction    = static_cast<PerfDirection> (normToStep (params_[kPerfDirectionId], 3));
    p.patternIndex = normToStep (params_[kPerfPatternId], 11);
    p.swing        = static_cast<float> (params_[kPerfSwingId]);
    p.densitySync  = params_[kPerfDensitySyncId] >= 0.5;
    p.latch        = params_[kLatchId] >= 0.5;
    p.bpm          = effectiveBpm;
    return p;
}

SynthParams InstrumentEngine::readSynthParams () const noexcept
{
    SynthParams s;
    s.engine    = static_cast<SynthEngineType> (normToStep (params_[kSynthEngineId], 3));
    s.cutoff    = static_cast<float> (params_[kSynthCutoffId]);
    s.reso      = static_cast<float> (params_[kSynthResoId]);
    s.attack    = static_cast<float> (params_[kSynthAttackId]);
    s.decay     = static_cast<float> (params_[kSynthDecayId]);
    s.sustain   = static_cast<float> (params_[kSynthSustainId]);
    s.release   = static_cast<float> (params_[kSynthReleaseId]);
    s.filterEnv = static_cast<float> (params_[kSynthFilterEnvId]);
    s.detune    = static_cast<float> (params_[kSynthDetuneId]);
    s.drive     = static_cast<float> (params_[kSynthDriveId]);
    s.chorus    = static_cast<float> (params_[kSynthChorusId]);
    s.level     = static_cast<float> (params_[kSynthLevelId]);
    s.tone      = static_cast<float> (params_[kSynthToneId]);
    return s;
}

BassParams InstrumentEngine::readBassParams (double effectiveBpm) const noexcept
{
    BassParams b;
    b.mode         = static_cast<BassMode> (normToStep (params_[kBassModeId], 4));
    b.pattern      = normToStep (params_[kBassPatternId], 7);
    b.octaveOffset = normToStep (params_[kBassOctaveId], 2) - 2; // -2, -1, 0
    b.swing        = static_cast<float> (params_[kPerfSwingId]);
    b.bpm          = effectiveBpm;
    return b;
}

BassSynthParams InstrumentEngine::readBassSynthParams () const noexcept
{
    BassSynthParams b;
    b.preset = normToStep (params_[kBassPresetId], 11);
    b.glide  = static_cast<float> (params_[kBassGlideId]);
    b.cutoff = static_cast<float> (params_[kBassCutoffId]);
    b.level  = static_cast<float> (params_[kBassLevelId]);
    return b;
}

LooperParams InstrumentEngine::readLooperParams (double effectiveBpm) const noexcept
{
    static constexpr int kBarMap[4] = {1, 2, 4, 8};
    LooperParams l;
    l.mode       = static_cast<LooperMode> (normToStep (params_[kLoopStateId], 3));
    l.lengthBars = kBarMap[normToStep (params_[kLoopLengthId], 3)];
    l.quantize   = normToStep (params_[kLoopQuantizeId], 2);
    l.bpm        = effectiveBpm;
    l.level      = static_cast<float> (params_[kLoopLevelId]);
    return l;
}

DrumSynthParams InstrumentEngine::readDrumSynthParams () const noexcept
{
    DrumSynthParams d;
    d.drive  = static_cast<float> (params_[kDrumDriveId]);
    d.reverb = static_cast<float> (params_[kDrumReverbId]);
    d.level  = static_cast<float> (params_[kDrumLevelId]);
    return d;
}

TapeEchoParams InstrumentEngine::readTapeEchoParams (double effectiveBpm) const noexcept
{
    TapeEchoParams e;
    e.enabled      = params_[kEchoEnableId] >= 0.5;
    e.mode         = static_cast<TapeEchoMode> (normToStep (params_[kEchoModeId], 3));
    e.headCombo    = normToStep (params_[kEchoHeadModeId], 10);
    e.tempoSync    = params_[kEchoSyncId] >= 0.5;
    e.timeNorm     = static_cast<float> (params_[kEchoTimeId]);
    e.feedback     = static_cast<float> (params_[kEchoFeedbackId]);
    e.saturation   = static_cast<float> (params_[kEchoSatId]);
    e.wear         = static_cast<float> (params_[kEchoWearId]);
    e.wow          = static_cast<float> (params_[kEchoWowId]);
    e.flutter      = static_cast<float> (params_[kEchoFlutterId]);
    e.stereoSpread = static_cast<float> (params_[kEchoSpreadId]);
    e.hiss         = static_cast<float> (params_[kEchoHissId]);
    e.mix          = static_cast<float> (params_[kEchoMixId]);
    e.bpm          = effectiveBpm;
    return e;
}

ReverbParams InstrumentEngine::readReverbParams () const noexcept
{
    ReverbParams r;
    r.mix   = static_cast<float> (params_[kReverbMixId]);
    r.decay = static_cast<float> (params_[kReverbDecayId]);
    r.damp  = static_cast<float> (params_[kReverbDampId]);
    return r;
}

//------------------------------------------------------------------------
void InstrumentEngine::applyNoteEvents (const MusicNoteEvent* events, int count,
                                        const SynthParams& sp, const BassSynthParams& bp) noexcept
{
    for (int i = 0; i < count; ++i)
    {
        const auto& ev = events[i];
        if (ev.isBass)
        {
            if (ev.isNoteOn) bassSynth_.noteOn (ev.pitch, ev.velocity, bp);
            else             bassSynth_.noteOff (ev.pitch);
        }
        else
        {
            if (ev.isNoteOn) synth_.noteOn (ev.pitch, ev.velocity, sp);
            else             synth_.noteOff (ev.pitch);
        }
    }
}

//------------------------------------------------------------------------
void InstrumentEngine::updateDirectChordSnapshot (int lastPitch) noexcept
{
    int count = 0;
    int lowest = -1;
    for (int p = 0; p < 128; ++p)
    {
        if (directHeld_[p])
        {
            if (lowest < 0) lowest = p;
            if (count < kMaxChordNotes)
            {
                activeChord_.notes[count] = static_cast<int8_t> (p);
                activeChord_.isExtension[count] = 0;
                ++count;
            }
        }
    }
    if (count > 0)
    {
        activeChord_.rootMidi = static_cast<int8_t> (lowest);
        activeChord_.bassMidi = static_cast<int8_t> (std::clamp (lowest - 12, 24, 60));
        activeChord_.noteCount = static_cast<uint8_t> (count);
        if (count == 1)
            std::snprintf (activeChord_.name, sizeof (activeChord_.name), "Direct %s", noteName (lastPitch));
        else
            std::snprintf (activeChord_.name, sizeof (activeChord_.name), "Direct (%d)", count);
        activeChord_.valid = true;
    }
}

//------------------------------------------------------------------------
void InstrumentEngine::handleNoteOn (int pitch, float velocity, int32_t /*sampleOffset*/) noexcept
{
    if (pitch < 0 || pitch > 127) return;
    if (!std::isfinite (velocity)) return;
    const float vel = applyVelocityCurve (velocity);
    const auto hp = readHarmonyParams ();
    const double bpm = effectiveBpm ();

    // Direct mode bypasses chord engine so players can play raw custom polyphonic chords!
    if (hp.tier == PlayTier::Direct)
    {
        const bool wasHeld = (directHeld_[pitch] != 0);
        directHeld_[pitch] = 1;
        synth_.noteOn (static_cast<int8_t> (pitch), vel, readSynthParams ());
        if (!wasHeld) ++heldNoteCount_;
        updateDirectChordSnapshot (pitch);

        if (params_[kBassModeId] >= 0.125)
        {
            const int targetBass = std::clamp (activeChord_.rootMidi - 12, 24, 60);
            if (targetBass != lastDirectBassPitch_)
            {
                bassSynth_.noteOn (static_cast<int8_t> (targetBass), vel * 0.85f, readBassSynthParams ());
                lastDirectBassPitch_ = targetBass;
            }
        }
        heldRoot_ = activeChord_.rootMidi;
        return;
    }

    // Standard Orchid / Golden Orchid harmonic chord trigger
    if (heldRoot_ != pitch || heldNoteCount_ == 0)
    {
        MusicNoteEvent rel[32];
        int relCount = 0;
        perf_.forceReleaseAll (rel, relCount, 32);
        applyNoteEvents (rel, relCount, readSynthParams (), readBassSynthParams ());
    }

    heldRoot_ = pitch;
    if (!chordHeld_[pitch])
    {
        chordHeld_[pitch] = 1;
        ++heldNoteCount_;
    }

    const auto chord = harmony_.buildChord (pitch, hp);
    if (!chord.valid) return;

    activeChord_ = chord;
    perf_.triggerChord (chord, vel, readPerfParams (bpm), sampleRate_);
    bassEngine_.setChord (chord, vel, true, readBassParams (bpm));

    // Record into MIDI Chord Looper if Rec/Overdub active
    uint8_t extMask = 0;
    if (hp.ext6)    extMask |= 1u;
    if (hp.ext7)    extMask |= 2u;
    if (hp.extMaj7) extMask |= 4u;
    if (hp.ext9)    extMask |= 8u;
    looper_.recordChordOn (static_cast<int8_t> (pitch), vel,
                           static_cast<uint8_t> (hp.quality), extMask,
                           readLooperParams (bpm));
}

//------------------------------------------------------------------------
void InstrumentEngine::handleNoteOff (int pitch, int32_t /*sampleOffset*/) noexcept
{
    if (pitch < 0 || pitch > 127) return;
    const auto hp = readHarmonyParams ();
    const double bpm = effectiveBpm ();

    if (hp.tier == PlayTier::Direct)
    {
        const bool wasHeld = (directHeld_[pitch] != 0);
        directHeld_[pitch] = 0;
        synth_.noteOff (static_cast<int8_t> (pitch));
        if (wasHeld && heldNoteCount_ > 0) --heldNoteCount_;

        int lowest = -1;
        for (int p = 0; p < 128; ++p)
        {
            if (directHeld_[p]) { lowest = p; break; }
        }
        if (lowest < 0)
        {
            if (lastDirectBassPitch_ >= 0)
            {
                bassSynth_.noteOff (static_cast<int8_t> (lastDirectBassPitch_));
                lastDirectBassPitch_ = -1;
            }
            heldRoot_ = -1;
            heldNoteCount_ = 0;
        }
        else
        {
            updateDirectChordSnapshot (lowest);
            heldRoot_ = lowest;
            const int targetBass = std::clamp (lowest - 12, 24, 60);
            if (params_[kBassModeId] >= 0.125 && targetBass != lastDirectBassPitch_)
            {
                bassSynth_.noteOn (static_cast<int8_t> (targetBass), 0.78f, readBassSynthParams ());
                lastDirectBassPitch_ = targetBass;
            }
        }
        return;
    }

    looper_.recordChordOff (static_cast<int8_t> (pitch), readLooperParams (bpm));

    const bool wasHeld = (chordHeld_[pitch] != 0);
    chordHeld_[pitch] = 0;
    if (wasHeld && heldNoteCount_ > 0) --heldNoteCount_;
    if (heldNoteCount_ == 0)
    {
        const bool latch = params_[kLatchId] >= 0.5;
        MusicNoteEvent rel[32];
        int relCount = 0;
        perf_.releaseChord (latch, rel, relCount, 32);
        applyNoteEvents (rel, relCount, readSynthParams (), readBassSynthParams ());
        if (!latch) bassEngine_.noteOff ();
    }
}

//------------------------------------------------------------------------
void InstrumentEngine::panic () noexcept
{
    MusicNoteEvent rel[32];
    int relCount = 0;
    perf_.forceReleaseAll (rel, relCount, 32);
    synth_.allNotesOff ();
    bassSynth_.allNotesOff ();
    bassEngine_.noteOff ();
    heldNoteCount_ = 0;
    heldRoot_ = -1;
    chordHeld_.fill (0);
    directHeld_.fill (0);
    lastDirectBassPitch_ = -1;
    lastLoopTriggerRoot_ = -1;
}

//------------------------------------------------------------------------
void InstrumentEngine::renderSubBlock (float* outL, float* outR, int n,
                                       double effBpm, bool hostPlaying,
                                       float& blockPeakL, float& blockPeakR) noexcept
{
    std::memset (outL, 0, static_cast<size_t> (n) * sizeof (float));
    std::memset (outR, 0, static_cast<size_t> (n) * sizeof (float));
    std::memset (drumSendL_.data (), 0, static_cast<size_t> (n) * sizeof (float));
    std::memset (drumSendR_.data (), 0, static_cast<size_t> (n) * sizeof (float));

    const auto sp = readSynthParams ();
    const auto bp = readBassSynthParams ();
    const auto hp = readHarmonyParams ();
    const auto perfP = readPerfParams (effBpm);
    const auto bassP = readBassParams (effBpm);
    const auto loopP = readLooperParams (effBpm);

    // 1. Advance MIDI Chord Looper (drives Harmony -> Performance -> Bass live!)
    ChordLooper::PlaybackEvent loopEvs[16];
    const int loopEvCount = looper_.process (sampleRate_, n, loopP, loopEvs, 16);
    for (int i = 0; i < loopEvCount; ++i)
    {
        const auto& lev = loopEvs[i];
        if (lev.isNoteOn)
        {
            HarmonyParams lhp = hp;
            lhp.quality = static_cast<ChordQuality> (std::clamp<int> (lev.quality, 0, 6));
            lhp.ext6    = (lev.extMask & 1u) != 0;
            lhp.ext7    = (lev.extMask & 2u) != 0;
            lhp.extMaj7 = (lev.extMask & 4u) != 0;
            lhp.ext9    = (lev.extMask & 8u) != 0;
            lhp.tier    = (lhp.tier == PlayTier::Direct) ? PlayTier::Advanced : lhp.tier;

            const auto chord = harmony_.buildChord (lev.rootMidi, lhp);
            if (chord.valid)
            {
                activeChord_ = chord;
                lastLoopTriggerRoot_ = lev.rootMidi;
                MusicNoteEvent rel[32];
                int relCount = 0;
                perf_.forceReleaseAll (rel, relCount, 32);
                applyNoteEvents (rel, relCount, sp, bp);
                perf_.triggerChord (chord, lev.velocity, perfP, sampleRate_);
                bassEngine_.setChord (chord, lev.velocity, true, bassP);
            }
        }
        else if (heldNoteCount_ == 0 && lev.rootMidi == lastLoopTriggerRoot_)
        {
            MusicNoteEvent rel[32];
            int relCount = 0;
            perf_.releaseChord (false, rel, relCount, 32);
            applyNoteEvents (rel, relCount, sp, bp);
            bassEngine_.noteOff ();
            lastLoopTriggerRoot_ = -1;
        }
    }

    // Keep parameter synchronized if looper auto-wrapped Recording -> Playing
    params_[kLoopStateId] = stepToNorm (static_cast<int> (looper_.mode ()), 3);

    // 2. Generate Performance Engine chord articulation events
    MusicNoteEvent perfEvs[64];
    const int perfCount = perf_.process (sampleRate_, n, perfP, perfEvs, 64);
    applyNoteEvents (perfEvs, perfCount, sp, bp);

    // 3. Generate Independent Bass Engine events
    MusicNoteEvent bassEvs[32];
    const int bassCount = bassEngine_.process (sampleRate_, n, hostPlaying, bassP, bassEvs, 32);
    applyNoteEvents (bassEvs, bassCount, sp, bp);

    // 4. Render Polyphonic Chord Synth + Dedicated Bass Synth
    synth_.processBlock (outL, outR, n, sp);
    bassSynth_.processBlock (outL, outR, n, bp);

    // 5. Render Drum Sequencer + 6-Voice Drum Synth (dry kept separate so only drumSend feeds TapeEcho)
    std::memset (drumDryL_.data (), 0, static_cast<size_t> (n) * sizeof (float));
    std::memset (drumDryR_.data (), 0, static_cast<size_t> (n) * sizeof (float));
    const bool drumOn = params_[kDrumEnableId] >= 0.5;
    DrumTrigger drumTrigs[16];
    const int drumCount = drumSeq_.process (
        sampleRate_, n, drumOn,
        normToStep (params_[kDrumPatternId], kNumDrumPatterns - 1),
        normToStep (params_[kDrumVariationId], 2),
        static_cast<float> (params_[kDrumSwingId]),
        effBpm, drumTrigs, 16);
    for (int i = 0; i < drumCount; ++i)
    {
        drumSynth_.trigger (drumTrigs[i].voice, drumTrigs[i].velocity);
    }
    drumSynth_.processBlock (drumDryL_.data (), drumDryR_.data (), drumSendL_.data (), drumSendR_.data (),
                             n, static_cast<float> (params_[kDrumSendEchoId]), readDrumSynthParams ());

    // 6. Signature Golden Tape Echo (inserts on harmonic bus + receives optional drum echo send only!)
    tapeEcho_.processBlock (outL, outR, drumSendL_.data (), drumSendR_.data (),
                            n, readTapeEchoParams (effBpm));

    // Mix dry drum output back after TapeEcho and before PlateReverb
    for (int i = 0; i < n; ++i)
    {
        outL[i] += drumDryL_[i];
        outR[i] += drumDryR_[i];
    }

    // 7. Stereo Plate/Spring Reverb
    reverb_.processBlock (outL, outR, n, readReverbParams ());

    // 8. Master Gain + Safety Soft Limiter + Peak Metering
    const float targetGain = static_cast<float> (params_[kGainId]) * 1.15f;
    for (int i = 0; i < n; ++i)
    {
        const float g = gainSm_.process (targetGain);
        const float l = dsp::softLimit (dsp::sanitizeSample (outL[i] * g));
        const float r = dsp::softLimit (dsp::sanitizeSample (outR[i] * g));
        outL[i] = l;
        outR[i] = r;
        const float al = std::fabs (l);
        const float ar = std::fabs (r);
        if (al > blockPeakL) blockPeakL = al;
        if (ar > blockPeakR) blockPeakR = ar;
    }
}

//------------------------------------------------------------------------
void InstrumentEngine::processBlock (float* outL, float* outR, int numSamples,
                                     double hostBpm, bool hostPlaying) noexcept
{
    if (!outL || !outR || numSamples <= 0) return;

    setHostTempoContext (hostBpm);
    const double effBpm = effectiveBpm ();

    float pL = 0.0f;
    float pR = 0.0f;
    int offset = 0;
    while (offset < numSamples)
    {
        const int chunk = std::min (std::min (numSamples - offset, kSubBlockSize), kScratchSize);
        renderSubBlock (outL + offset, outR + offset, chunk, effBpm, hostPlaying, pL, pR);
        offset += chunk;
    }

    // Update UI telemetry
    const bool drumOn = params_[kDrumEnableId] >= 0.5;
    const auto loopP = readLooperParams (effBpm);
    telemetry_.peakL = std::max (pL, telemetry_.peakL * 0.85f);
    telemetry_.peakR = std::max (pR, telemetry_.peakR * 0.85f);
    telemetry_.echoActivity = tapeEcho_.activityLevel ();
    telemetry_.bpm = static_cast<float> (effBpm);
    telemetry_.rootMidi = activeChord_.rootMidi;
    telemetry_.bassMidi = bassEngine_.currentBassNote () >= 0 ? bassEngine_.currentBassNote () : activeChord_.bassMidi;
    telemetry_.chordNoteCount = activeChord_.noteCount;
    telemetry_.chordNotes = activeChord_.notes;
    std::memcpy (telemetry_.chordName, activeChord_.name, sizeof (telemetry_.chordName));
    telemetry_.chordName[sizeof (telemetry_.chordName) - 1] = '\0';
    telemetry_.activeDrumStep = drumSeq_.currentStep ();
    telemetry_.drumRunning = drumOn ? 1 : 0;
    telemetry_.loopState = static_cast<uint8_t> (looper_.mode ());
    telemetry_.loopProgress = looper_.progress () / static_cast<float> (loopP.lengthBars * 4);
    telemetry_.loopEventCount = looper_.eventCount ();
    telemetry_.loopUndoDepth = looper_.undoDepth ();
    telemetry_.activeVoices = static_cast<uint8_t> (synth_.activeVoiceCount ());
    telemetry_.chordMatrixQuality = static_cast<uint8_t> (normToStep (params_[kChordQualityId], 6));
    uint8_t extMask = 0;
    if (params_[kExt6Id] >= 0.5)    extMask |= 1u;
    if (params_[kExt7Id] >= 0.5)    extMask |= 2u;
    if (params_[kExtMaj7Id] >= 0.5) extMask |= 4u;
    if (params_[kExt9Id] >= 0.5)    extMask |= 8u;
    telemetry_.chordMatrixExtMask = extMask;

    // Publish telemetry snapshot atomically (lock-free seqlock)
    const uint32_t seq = telemetrySeq_.load (std::memory_order_relaxed);
    telemetrySeq_.store (seq + 1u, std::memory_order_relaxed);
    std::atomic_thread_fence (std::memory_order_release);
    publishedTelemetry_ = telemetry_;
    telemetrySeq_.store (seq + 2u, std::memory_order_release);
}

//------------------------------------------------------------------------
void InstrumentEngine::copyTelemetry (UiTelemetry& out) const noexcept
{
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const uint32_t s1 = telemetrySeq_.load (std::memory_order_acquire);
        if ((s1 & 1u) != 0u) continue;
        const UiTelemetry snap = publishedTelemetry_;
        std::atomic_thread_fence (std::memory_order_acquire);
        const uint32_t s2 = telemetrySeq_.load (std::memory_order_acquire);
        if (s1 == s2)
        {
            out = snap;
            return;
        }
    }
    // Fallback if heavily contended (never blocks)
    out = publishedTelemetry_;
    out.chordNoteCount = static_cast<uint8_t> (std::min<int> (out.chordNoteCount, kMaxChordNotes));
    out.chordName[sizeof (out.chordName) - 1] = '\0';
}

} // namespace GoldenOrchid
