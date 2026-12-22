#include "chord_looper.h"

#include <algorithm>
#include <cmath>

namespace GoldenOrchid {

//------------------------------------------------------------------------
void ChordLooper::reset () noexcept
{
    mode_ = LooperMode::Stopped;
    waitingForFirstNote_ = false;
    playheadBeats_ = 0.0;
    openRecIndex_ = -1;
    openRecRoot_ = -1;
    playingEventIdx_ = -1;
    playingRemainingBeats_ = 0.0;
    playingRoot_ = -1;
}

//------------------------------------------------------------------------
void ChordLooper::clear () noexcept
{
    if (count_ > 0) pushUndoSnapshot ();
    events_ = {};
    count_ = 0;
    playheadBeats_ = 0.0;
    openRecIndex_ = -1;
    openRecRoot_ = -1;
    playingEventIdx_ = -1;
    playingRemainingBeats_ = 0.0;
    playingRoot_ = -1;
    if (mode_ == LooperMode::Recording) waitingForFirstNote_ = true;
}

//------------------------------------------------------------------------
void ChordLooper::pushUndoSnapshot () noexcept
{
    if (undoDepth_ >= kMaxUndoLevels)
    {
        for (int i = 1; i < kMaxUndoLevels; ++i)
        {
            undoStack_[i - 1] = undoStack_[i];
        }
        undoDepth_ = kMaxUndoLevels - 1;
    }
    undoStack_[undoDepth_].events = events_;
    undoStack_[undoDepth_].count = count_;
    ++undoDepth_;
}

//------------------------------------------------------------------------
void ChordLooper::undo () noexcept
{
    if (undoDepth_ <= 0) return;
    --undoDepth_;
    events_ = undoStack_[undoDepth_].events;
    count_ = undoStack_[undoDepth_].count;
    openRecIndex_ = -1;
    openRecRoot_ = -1;
    playingEventIdx_ = -1;
    playingRemainingBeats_ = 0.0;
}

//------------------------------------------------------------------------
double ChordLooper::loopBeats (const LooperParams& params) const noexcept
{
    int bars = params.lengthBars;
    if (bars != 1 && bars != 2 && bars != 4 && bars != 8) bars = 2;
    return static_cast<double> (bars * 4);
}

//------------------------------------------------------------------------
double ChordLooper::quantizeBeat (double beat, int quantizeMode, double maxBeats) const noexcept
{
    if (!std::isfinite (maxBeats) || maxBeats <= 0.0) return 0.0;
    const double safeBeat = std::isfinite (beat) ? std::max (0.0, beat) : 0.0;
    if (quantizeMode == 0) return std::fmod (safeBeat, maxBeats);
    const double grid = (quantizeMode == 1) ? 0.5 : 0.25; // 1/8 or 1/16 note
    double q = std::round (safeBeat / grid) * grid;
    q = std::fmod (q, maxBeats);
    if (q < 0.0) q += maxBeats;
    return q;
}

//------------------------------------------------------------------------
float ChordLooper::progress () const noexcept
{
    // Normalized [0..1] across current loop; caller tracks length
    return static_cast<float> (std::fmod (std::max (0.0, playheadBeats_), 32.0));
}

//------------------------------------------------------------------------
void ChordLooper::setMode (LooperMode newMode, const LooperParams& params) noexcept
{
    if (newMode == mode_) return;

    const double maxB = loopBeats (params);

    // Close any open recording chord duration cleanly
    if (openRecIndex_ >= 0 && openRecIndex_ < count_)
    {
        double dur = playheadBeats_ - events_[openRecIndex_].beatOffset;
        if (dur < 0.0) dur += maxB;
        events_[openRecIndex_].durationBeats = std::clamp (dur, 0.25, maxB);
        openRecIndex_ = -1;
        openRecRoot_ = -1;
    }

    if (newMode == LooperMode::Recording)
    {
        pushUndoSnapshot ();
        events_ = {};
        count_ = 0;
        playheadBeats_ = 0.0;
        waitingForFirstNote_ = true;
        playingEventIdx_ = -1;
        playingRemainingBeats_ = 0.0;
    }
    else if (newMode == LooperMode::Overdubbing)
    {
        pushUndoSnapshot ();
        waitingForFirstNote_ = false;
    }
    else if (newMode == LooperMode::Playing)
    {
        waitingForFirstNote_ = false;
        if (mode_ == LooperMode::Stopped)
        {
            playheadBeats_ = 0.0;
        }
    }
    else // Stopped
    {
        waitingForFirstNote_ = false;
        playingEventIdx_ = -1;
        playingRemainingBeats_ = 0.0;
    }

    mode_ = newMode;
}

//------------------------------------------------------------------------
void ChordLooper::recordChordOn (int8_t rootMidi, float velocity, uint8_t quality, uint8_t extMask,
                                 const LooperParams& params) noexcept
{
    if (mode_ != LooperMode::Recording && mode_ != LooperMode::Overdubbing) return;
    if (count_ >= kMaxLoopEvents) return;

    const double maxB = loopBeats (params);

    if (waitingForFirstNote_)
    {
        waitingForFirstNote_ = false;
        playheadBeats_ = 0.0;
    }

    // Close previous open note if legato
    if (openRecIndex_ >= 0 && openRecIndex_ < count_)
    {
        double dur = playheadBeats_ - events_[openRecIndex_].beatOffset;
        if (dur < 0.0) dur += maxB;
        events_[openRecIndex_].durationBeats = std::clamp (dur, 0.25, maxB);
    }

    const double beatPos = quantizeBeat (playheadBeats_, params.quantize, maxB);
    LoopChordEvent ev {};
    ev.beatOffset = beatPos;
    ev.durationBeats = 1.0; // updated on release
    ev.rootMidi = rootMidi;
    ev.velocity = std::clamp (velocity, 0.1f, 1.0f);
    ev.chordQuality = quality;
    ev.extMask = extMask;
    ev.active = 1;

    events_[count_] = ev;
    openRecIndex_ = count_;
    openRecRoot_ = rootMidi;
    ++count_;
}

//------------------------------------------------------------------------
void ChordLooper::recordChordOff (int8_t rootMidi, const LooperParams& params) noexcept
{
    if (openRecIndex_ < 0 || openRecIndex_ >= count_) return;
    if (openRecRoot_ != rootMidi) return;

    const double maxB = loopBeats (params);
    double dur = playheadBeats_ - events_[openRecIndex_].beatOffset;
    if (dur < 0.0) dur += maxB;
    events_[openRecIndex_].durationBeats = std::clamp (dur, 0.25, maxB);
    openRecIndex_ = -1;
    openRecRoot_ = -1;
}

//------------------------------------------------------------------------
int ChordLooper::process (double sampleRate, int numSamples, const LooperParams& params,
                          PlaybackEvent* outEvents, int maxEvents) noexcept
{
    int written = 0;

    if (mode_ == LooperMode::Stopped)
    {
        if (playingEventIdx_ >= 0 && written < maxEvents)
        {
            outEvents[written++] = {0, false, playingRoot_, 0.0f, 0, 0};
            playingEventIdx_ = -1;
            playingRemainingBeats_ = 0.0;
        }
        return written;
    }

    if (waitingForFirstNote_) return 0;

    const double sr = (sampleRate > 8000.0) ? sampleRate : 44100.0;
    const double bpm = std::clamp (params.bpm, 40.0, 240.0);
    const double maxB = loopBeats (params);
    const double beatsPerSample = (bpm / 60.0) / sr;

    const bool canPlayback = (mode_ == LooperMode::Playing || mode_ == LooperMode::Overdubbing);

    for (int i = 0; i < numSamples; ++i)
    {
        const double prevBeat = playheadBeats_;
        playheadBeats_ += beatsPerSample;
        const bool wrapped = (playheadBeats_ >= maxB);
        if (wrapped)
        {
            playheadBeats_ = std::fmod (playheadBeats_, maxB);
            // After recording one full loop cycle, automatically transition to Playing!
            if (mode_ == LooperMode::Recording && count_ > 0)
            {
                if (openRecIndex_ >= 0 && openRecIndex_ < count_)
                {
                    double dur = maxB - events_[openRecIndex_].beatOffset;
                    events_[openRecIndex_].durationBeats = std::clamp (dur, 0.25, maxB);
                    openRecIndex_ = -1;
                    openRecRoot_ = -1;
                }
                mode_ = LooperMode::Playing;
            }
        }

        if (!canPlayback || count_ <= 0) continue;

        // Release active playback event when duration expires
        if (playingEventIdx_ >= 0)
        {
            playingRemainingBeats_ -= beatsPerSample;
            if (playingRemainingBeats_ <= 0.0 && written < maxEvents)
            {
                outEvents[written++] = {i, false, playingRoot_, 0.0f, 0, 0};
                playingEventIdx_ = -1;
                playingRemainingBeats_ = 0.0;
            }
        }

        // Check if playhead crossed any event start
        for (int e = 0; e < count_; ++e)
        {
            const auto& ev = events_[e];
            if (!ev.active) continue;
            const double t = std::fmod (std::max (0.0, ev.beatOffset), maxB);
            const bool crossed = wrapped
                                     ? (t >= prevBeat || t <= playheadBeats_)
                                     : (prevBeat <= t && playheadBeats_ > t);
            if (crossed)
            {
                if (playingEventIdx_ >= 0 && written < maxEvents)
                {
                    outEvents[written++] = {i, false, playingRoot_, 0.0f, 0, 0};
                }
                if (written < maxEvents)
                {
                    outEvents[written++] = {
                        i, true, ev.rootMidi,
                        std::clamp (ev.velocity * params.level, 0.1f, 1.0f),
                        ev.chordQuality, ev.extMask
                    };
                }
                playingEventIdx_ = e;
                playingRoot_ = ev.rootMidi;
                playingRemainingBeats_ = std::max (0.15, ev.durationBeats);
                break;
            }
        }
    }

    return written;
}

//------------------------------------------------------------------------
void ChordLooper::loadEvents (const LoopChordEvent* data, int count) noexcept
{
    events_ = {};
    undoStack_ = {};
    undoDepth_ = 0;
    count_ = 0;
    openRecIndex_ = -1;
    openRecRoot_ = -1;
    playingEventIdx_ = -1;
    playingRemainingBeats_ = 0.0;
    playingRoot_ = -1;
    waitingForFirstNote_ = false;
    if (!data || count <= 0)
    {
        if (mode_ == LooperMode::Recording || mode_ == LooperMode::Overdubbing)
            mode_ = LooperMode::Stopped;
        return;
    }

    const int n = std::min (count, kMaxLoopEvents);
    for (int i = 0; i < n; ++i)
    {
        LoopChordEvent ev = data[i];
        ev.beatOffset    = std::isfinite (ev.beatOffset) ? std::clamp (ev.beatOffset, 0.0, 32.0) : 0.0;
        ev.durationBeats = std::isfinite (ev.durationBeats) ? std::clamp (ev.durationBeats, 0.15, 32.0) : 1.0;
        ev.rootMidi      = static_cast<int8_t> (std::clamp<int> (ev.rootMidi, 0, 127));
        ev.velocity      = std::isfinite (ev.velocity) ? std::clamp (ev.velocity, 0.05f, 1.0f) : 0.8f;
        ev.chordQuality  = static_cast<uint8_t> (std::clamp<int> (ev.chordQuality, 0, 6));
        ev.extMask       = static_cast<uint8_t> (ev.extMask & 0x0Fu);
        ev.active        = ev.active ? 1u : 0u;
        events_[i] = ev;
    }
    count_ = n;
    if (mode_ == LooperMode::Recording || mode_ == LooperMode::Overdubbing)
        mode_ = LooperMode::Playing;
}

} // namespace GoldenOrchid
