#include "performance_engine.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

namespace {

// 12 expressive rhythmic chord patterns (16 steps each):
// 0 = rest, 1 = soft hit, 2 = accent hit, 3 = hold/tie
static constexpr uint8_t kChordPatterns[12][16] = {
    // 0: Neo-Soul Pulse
    {2, 3, 0, 1, 3, 0, 2, 0, 1, 3, 0, 1, 0, 2, 3, 0},
    // 1: Quarter Chops
    {2, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0},
    // 2: Dream Tremolo 8ths
    {2, 0, 1, 0, 2, 0, 1, 0, 2, 0, 1, 0, 2, 0, 1, 0},
    // 3: Lo-Fi Syncopation
    {2, 3, 3, 1, 0, 0, 2, 3, 0, 1, 0, 0, 2, 0, 1, 0},
    // 4: Indie Strum Feel
    {2, 0, 1, 1, 0, 1, 2, 0, 1, 0, 1, 1, 0, 1, 2, 0},
    // 5: House Stabs
    {0, 0, 2, 0, 0, 0, 2, 0, 0, 1, 0, 0, 2, 0, 1, 0},
    // 6: Bossa Comp
    {2, 3, 0, 1, 3, 0, 1, 0, 0, 0, 2, 0, 0, 1, 3, 0},
    // 7: Dotted 8th Tape
    {2, 0, 0, 2, 0, 0, 1, 0, 0, 2, 0, 0, 1, 0, 2, 0},
    // 8: Half-Time Swell
    {2, 3, 3, 3, 3, 3, 0, 0, 1, 3, 3, 3, 2, 0, 0, 0},
    // 9: Driving 16ths
    {2, 1, 1, 1, 2, 1, 1, 1, 2, 1, 1, 1, 2, 1, 2, 1},
    // 10: Broken Ballad
    {2, 3, 3, 0, 1, 3, 0, 0, 2, 3, 3, 0, 1, 0, 1, 0},
    // 11: Golden Psych
    {2, 0, 1, 2, 0, 1, 0, 2, 1, 0, 2, 0, 1, 2, 0, 1},
};

} // namespace

//------------------------------------------------------------------------
void PerformanceEngine::reset () noexcept
{
    active_ = false;
    pending_ = {};
    soundingCount_ = 0;
    stepPhase_ = 0.0;
    stepIndex_ = 0;
    arpPos_ = 0;
    arpDir_ = 1;
    lastArpPitch_ = -1;
    arpGateOpen_ = false;
    patternGateOpen_ = false;
}

//------------------------------------------------------------------------
void PerformanceEngine::trackNoteOn (int8_t pitch) noexcept
{
    for (int i = 0; i < soundingCount_; ++i)
    {
        if (sounding_[i] == pitch) return;
    }
    if (soundingCount_ < kMaxSounding)
    {
        sounding_[soundingCount_++] = pitch;
    }
}

//------------------------------------------------------------------------
void PerformanceEngine::trackNoteOff (int8_t pitch) noexcept
{
    for (int i = 0; i < soundingCount_; ++i)
    {
        if (sounding_[i] == pitch)
        {
            sounding_[i] = sounding_[--soundingCount_];
            return;
        }
    }
}

//------------------------------------------------------------------------
void PerformanceEngine::clearSounding (MusicNoteEvent* outEvents, int& outCount, int maxEvents) noexcept
{
    pending_ = {};
    for (int i = 0; i < soundingCount_; ++i)
    {
        if (outCount < maxEvents)
        {
            outEvents[outCount++] = {0, sounding_[i], 0.0f, false, false, 0xC40D0u};
        }
    }
    soundingCount_ = 0;
    lastArpPitch_ = -1;
    arpGateOpen_ = false;
    patternGateOpen_ = false;
}

//------------------------------------------------------------------------
void PerformanceEngine::scheduleNote (int32_t delaySamples, int8_t pitch, float vel, bool isOn) noexcept
{
    for (auto& s : pending_)
    {
        if (!s.active)
        {
            s.samplesRemaining = std::max (0, delaySamples);
            s.pitch = pitch;
            s.velocity = vel;
            s.isNoteOn = isOn;
            s.active = true;
            return;
        }
    }
}

//------------------------------------------------------------------------
int PerformanceEngine::buildSequenceNotes (int8_t* outSeq, int maxOut, const PerfParams& params) const noexcept
{
    int n = 0;
    const int octaves = params.twoOctaves ? 2 : 1;
    for (int oct = 0; oct < octaves; ++oct)
    {
        for (int i = 0; i < chord_.noteCount; ++i)
        {
            if (n >= maxOut) return n;
            const int p = std::clamp (static_cast<int> (chord_.notes[i]) + oct * 12, 24, 108);
            outSeq[n++] = static_cast<int8_t> (p);
        }
    }
    return n;
}

//------------------------------------------------------------------------
void PerformanceEngine::triggerChord (const ChordSnapshot& chord, float velocity,
                                      const PerfParams& params, double sampleRate) noexcept
{
    chord_ = chord;
    velocity_ = dsp::clampf (velocity, 0.08f, 1.0f);
    active_ = chord.valid && (chord.noteCount > 0);
    activeMode_ = params.mode;

    pending_ = {};
    if (!active_) return;

    const double sr = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    int8_t seq[kMaxChordNotes * 2];
    const int seqLen = buildSequenceNotes (seq, kMaxChordNotes * 2, params);

    switch (params.mode)
    {
        case PerfMode::Off:
            for (int i = 0; i < chord_.noteCount; ++i)
            {
                scheduleNote (0, chord_.notes[i], velocity_, true);
            }
            break;

        case PerfMode::Strum:
        {
            // Guitar/autoharp spread: 8ms to 160ms between notes
            const float perNoteMs = 8.0f + params.amount * 145.0f;
            const int32_t perNoteSamples = static_cast<int32_t> (sr * perNoteMs * 0.001);
            const bool reverse = (params.direction == PerfDirection::Down);
            for (int i = 0; i < seqLen; ++i)
            {
                const int idx = reverse ? (seqLen - 1 - i) : i;
                const float vCurve = velocity_ * (0.94f + 0.06f * (1.0f - static_cast<float> (i) / std::max (1, seqLen)));
                scheduleNote (i * perNoteSamples, seq[idx], vCurve, true);
            }
            break;
        }

        case PerfMode::Slop:
        {
            // Humanized timing & velocity variation unique to every keypress!
            const float maxJitterMs = 12.0f + params.amount * 95.0f;
            for (int i = 0; i < chord_.noteCount; ++i)
            {
                const float delayMs = rng_.nextUnipolar () * maxJitterMs;
                const int32_t delaySamples = static_cast<int32_t> (sr * delayMs * 0.001);
                const float vJitter = 1.0f + rng_.nextBipolar () * (0.06f + params.amount * 0.28f);
                scheduleNote (delaySamples, chord_.notes[i], dsp::clampf (velocity_ * vJitter, 0.15f, 1.0f), true);
            }
            break;
        }

        case PerfMode::Harp:
        {
            // Cascading multi-octave harp flourish (always sweeps upward at least 2 octaves)
            const float stepMs = 28.0f + (1.0f - params.amount) * 90.0f;
            const int32_t stepSamples = static_cast<int32_t> (sr * stepMs * 0.001);
            int harpLen = 0;
            int8_t harpSeq[16];
            for (int oct = 0; oct < 2 && harpLen < 16; ++oct)
            {
                for (int i = 0; i < chord_.noteCount && harpLen < 16; ++i)
                {
                    harpSeq[harpLen++] = static_cast<int8_t> (
                        std::clamp (static_cast<int> (chord_.notes[i]) + oct * 12, 36, 108));
                }
            }
            const bool rev = (params.direction == PerfDirection::Down);
            for (int i = 0; i < harpLen; ++i)
            {
                const int idx = rev ? (harpLen - 1 - i) : i;
                const float decayVel = velocity_ * (0.72f + 0.28f * std::exp (-static_cast<float> (i) * 0.16f));
                const int32_t onSample = i * stepSamples;
                scheduleNote (onSample, harpSeq[idx], decayVel, true);
                // Natural ringing harp note off only if replaced or released; keep lush overlap!
            }
            break;
        }

        case PerfMode::Arpeggiator:
            stepPhase_ = 1.0; // trigger first note immediately
            arpPos_ = (params.direction == PerfDirection::Down) ? std::max (0, seqLen - 1) : 0;
            arpDir_ = (params.direction == PerfDirection::Down) ? -1 : 1;
            break;

        case PerfMode::Pattern:
            stepIndex_ = 15; // rolls directly into step 0 immediately
            stepPhase_ = 1.0;
            break;

        default:
            break;
    }
}

//------------------------------------------------------------------------
void PerformanceEngine::releaseChord (bool latchActive, MusicNoteEvent* outEvents,
                                      int& outCount, int maxEvents) noexcept
{
    if (latchActive) return;
    active_ = false;
    clearSounding (outEvents, outCount, maxEvents);
}

//------------------------------------------------------------------------
void PerformanceEngine::forceReleaseAll (MusicNoteEvent* outEvents, int& outCount, int maxEvents) noexcept
{
    active_ = false;
    clearSounding (outEvents, outCount, maxEvents);
}

//------------------------------------------------------------------------
int PerformanceEngine::process (double sampleRate, int numSamples, const PerfParams& params,
                                MusicNoteEvent* outEvents, int maxEvents) noexcept
{
    int written = 0;
    const double sr = (sampleRate > 8000.0) ? sampleRate : 44100.0;

    // 1. Flush any scheduled note events (Strum / Slop / Harp / Off)
    for (auto& s : pending_)
    {
        if (!s.active) continue;
        if (s.samplesRemaining < numSamples)
        {
            if (written < maxEvents)
            {
                outEvents[written++] = {s.samplesRemaining, s.pitch, s.velocity, s.isNoteOn, false, 0xC40D0u};
                if (s.isNoteOn) trackNoteOn (s.pitch);
                else            trackNoteOff (s.pitch);
            }
            s.active = false;
        }
        else
        {
            s.samplesRemaining -= numSamples;
        }
    }

    if (!active_) return written;

    // 2. Arpeggiator clock
    if (activeMode_ == PerfMode::Arpeggiator && chord_.noteCount > 0)
    {
        int8_t seq[kMaxChordNotes * 2];
        const int seqLen = buildSequenceNotes (seq, kMaxChordNotes * 2, params);
        if (seqLen <= 0) return written;

        const double bpm = std::clamp (params.bpm, 40.0, 240.0);
        double beatDur = static_cast<double> (dsp::rateIndexToBeats (params.rateIndex));
        if (params.densitySync)
        {
            // Orchid-style signature feel: adding chord extensions adjusts arp density/timing!
            const double densityFactor = 4.0 / std::max (2.0, static_cast<double> (chord_.noteCount));
            beatDur *= std::clamp (densityFactor, 0.5, 1.5);
        }
        const double stepSec = (60.0 / bpm) * beatDur;
        const double inc = 1.0 / std::max (1.0, sr * stepSec);
        const double gateFrac = dsp::clampd (0.20 + params.amount * 0.72, 0.15, 0.94);

        for (int i = 0; i < numSamples; ++i)
        {
            stepPhase_ += inc;

            if (arpGateOpen_ && stepPhase_ >= gateFrac && lastArpPitch_ >= 0)
            {
                if (written < maxEvents)
                {
                    outEvents[written++] = {i, lastArpPitch_, 0.0f, false, false, 0xA290u};
                    trackNoteOff (lastArpPitch_);
                }
                arpGateOpen_ = false;
            }

            if (stepPhase_ >= 1.0)
            {
                stepPhase_ -= 1.0;
                if (arpGateOpen_ && lastArpPitch_ >= 0 && written < maxEvents)
                {
                    outEvents[written++] = {i, lastArpPitch_, 0.0f, false, false, 0xA290u};
                    trackNoteOff (lastArpPitch_);
                    arpGateOpen_ = false;
                }

                // Pick next index
                int idx = std::clamp (arpPos_, 0, seqLen - 1);
                const int8_t pitch = seq[idx];
                if (written < maxEvents)
                {
                    const float vel = velocity_ * (idx == 0 ? 1.0f : 0.88f);
                    outEvents[written++] = {i, pitch, vel, true, false, 0xA290u};
                    trackNoteOn (pitch);
                }
                lastArpPitch_ = pitch;
                arpGateOpen_ = true;

                switch (params.direction)
                {
                    case PerfDirection::Up:
                        arpPos_ = (arpPos_ + 1) % seqLen;
                        break;
                    case PerfDirection::Down:
                        arpPos_ = (arpPos_ - 1 + seqLen) % seqLen;
                        break;
                    case PerfDirection::UpDown:
                        if (seqLen > 1)
                        {
                            arpPos_ += arpDir_;
                            if (arpPos_ >= seqLen - 1) { arpPos_ = seqLen - 1; arpDir_ = -1; }
                            else if (arpPos_ <= 0)     { arpPos_ = 0; arpDir_ = 1; }
                        }
                        break;
                    case PerfDirection::Random:
                        arpPos_ = static_cast<int> (rng_.nextU32 () % static_cast<uint32_t> (seqLen));
                        break;
                    default:
                        arpPos_ = (arpPos_ + 1) % seqLen;
                        break;
                }
            }
        }
    }
    // 3. Pattern clock (12 rhythmic chord patterns)
    else if (activeMode_ == PerfMode::Pattern && chord_.noteCount > 0)
    {
        const int patIdx = std::clamp (params.patternIndex, 0, 11);
        const double bpm = std::clamp (params.bpm, 40.0, 240.0);
        const double inc = ((bpm / 60.0) * 4.0) / sr; // 16th-note grid

        const float safeSwing = std::isfinite (params.swing) ? std::clamp (params.swing, 0.0f, 1.0f) : 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const double swingMul = (stepIndex_ & 1)
                                        ? (1.0 / (1.0 - safeSwing * 0.30))
                                        : (1.0 / (1.0 + safeSwing * 0.30));
            stepPhase_ += inc * swingMul;

            if (stepPhase_ >= 1.0)
            {
                stepPhase_ -= 1.0;
                stepIndex_ = (stepIndex_ + 1) & 15;
                const uint8_t code = kChordPatterns[patIdx][stepIndex_];

                if (code == 0)
                {
                    if (patternGateOpen_)
                    {
                        for (int n = 0; n < soundingCount_ && written < maxEvents; ++n)
                        {
                            outEvents[written++] = {i, sounding_[n], 0.0f, false, false, 0x9A77u};
                        }
                        soundingCount_ = 0;
                        patternGateOpen_ = false;
                    }
                }
                else if (code == 3)
                {
                    // Tie: keep chord sounding
                    if (!patternGateOpen_)
                    {
                        for (int n = 0; n < chord_.noteCount && written < maxEvents; ++n)
                        {
                            outEvents[written++] = {i, chord_.notes[n], velocity_ * 0.85f, true, false, 0x9A77u};
                            trackNoteOn (chord_.notes[n]);
                        }
                        patternGateOpen_ = true;
                    }
                }
                else
                {
                    // Retrigger chord with accent
                    if (patternGateOpen_)
                    {
                        for (int n = 0; n < soundingCount_ && written < maxEvents; ++n)
                        {
                            outEvents[written++] = {i, sounding_[n], 0.0f, false, false, 0x9A77u};
                        }
                        soundingCount_ = 0;
                    }
                    const float accent = (code == 2) ? 1.0f : 0.72f;
                    for (int n = 0; n < chord_.noteCount && written < maxEvents; ++n)
                    {
                        outEvents[written++] = {i, chord_.notes[n], velocity_ * accent, true, false, 0x9A77u};
                        trackNoteOn (chord_.notes[n]);
                    }
                    patternGateOpen_ = true;
                }
            }
        }
    }

    return written;
}

} // namespace GoldenOrchid
