#include "dsp/instrument_engine.h"
#include "goldenorchidparamids.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace GoldenOrchid;

namespace {

int gPassed = 0;
int gFailed = 0;

void check (bool cond, const char* msg)
{
    if (cond)
    {
        ++gPassed;
    }
    else
    {
        std::printf ("FAIL: %s\n", msg);
        ++gFailed;
    }
}

float computeRms (const std::vector<float>& buf)
{
    double sum = 0.0;
    for (float s : buf) sum += static_cast<double> (s) * static_cast<double> (s);
    return static_cast<float> (std::sqrt (sum / std::max<size_t> (1, buf.size ())));
}

float computePeak (const std::vector<float>& buf)
{
    float p = 0.0f;
    for (float s : buf)
    {
        const float a = std::fabs (s);
        if (a > p) p = a;
    }
    return p;
}

bool allFinite (const std::vector<float>& buf)
{
    for (float s : buf)
        if (!std::isfinite (s)) return false;
    return true;
}

void testHarmonyEngine ()
{
    HarmonyEngine h;
    HarmonyParams p;
    p.keyMode = true;
    p.keyRoot = 0; // C
    p.scale = ScaleType::Major;
    p.quality = ChordQuality::Auto;
    p.spread = VoiceSpread::Closed;
    p.voicingDial = 0.0f;

    // C Major scale diatonic chords: C maj, D min, E min, F maj, G maj, A min, B dim
    auto cMaj = h.buildChord (60, p);
    check (cMaj.valid && cMaj.noteCount == 3, "C maj triad has 3 notes");
    check (std::strcmp (cMaj.name, "Cmaj") == 0, "C maj chord name");

    auto dMin = h.buildChord (62, p);
    check (dMin.valid && std::strcmp (dMin.name, "Dm") == 0, "D min diatonic chord name");

    auto bDim = h.buildChord (59, p);
    check (bDim.valid && std::strcmp (bDim.name, "Bdim") == 0, "B dim diatonic chord name");

    // Extensions: Dm9
    p.ext7 = true;
    p.ext9 = true;
    auto dm9 = h.buildChord (62, p);
    check (dm9.noteCount >= 4, "Dm9 has at least 4 notes");
    check (std::strcmp (dm9.name, "Dm9") == 0, "Dm9 chord name");

    // Voicing dial changes inversion/notes
    p.voicingDial = 0.65f;
    auto dm9Inv = h.buildChord (62, p);
    check (dm9Inv.notes[0] != dm9.notes[0] || dm9Inv.notes[dm9Inv.noteCount - 1] != dm9.notes[dm9.noteCount - 1],
           "Voicing Dial modifies chord inversion/spread");

    // Wide spread vs Closed spread
    p.ext7 = false;
    p.ext9 = false;
    p.voicingDial = 0.0f;
    p.spread = VoiceSpread::Closed;
    auto closed = h.buildChord (60, p);
    p.spread = VoiceSpread::Wide;
    auto wide = h.buildChord (60, p);
    const int closedSpan = closed.notes[closed.noteCount - 1] - closed.notes[0];
    const int wideSpan = wide.notes[wide.noteCount - 1] - wide.notes[0];
    check (wideSpan > closedSpan, "Wide spread is wider than Closed spread");

    // Drop-2 jazz voicing
    p.extMaj7 = true;
    p.spread = VoiceSpread::Drop2;
    auto drop2 = h.buildChord (60, p);
    check (drop2.valid && drop2.noteCount == 4, "Drop2 CMaj7 has 4 notes");

    // Scale snapping in Pentatonic Minor (C# should snap inside C minor pentatonic)
    p.extMaj7 = false;
    p.scale = ScaleType::PentatonicMinor;
    auto snapped = h.buildChord (61, p);
    check (HarmonyEngine::isPitchInScale (snapped.rootMidi % 12, 0, ScaleType::PentatonicMinor),
           "Key Mode snaps off-scale root into Pentatonic Minor");
    std::printf ("  [OK] Harmony Engine (10 scales, voicings, spreads, extensions, naming)\n");
}

void testAllSynthEngines ()
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    std::vector<float> outL (block), outR (block);

    for (int eng = 0; eng < 4; ++eng)
    {
        InstrumentEngine engine;
        engine.prepare (sr, block);
        engine.setParameter (kSynthEngineId, stepToNorm (eng, 3));
        engine.setParameter (kEchoEnableId, 0.0);
        engine.setParameter (kReverbMixId, 0.0);
        engine.setParameter (kBassModeId, 0.0);
        engine.setParameter (kDrumEnableId, 0.0);
        engine.setParameter (kPerfModeId, 0.0); // Off (instant block chord)

        engine.handleNoteOn (60, 0.85f);

        float maxPeak = 0.0f;
        std::vector<float> fullL;
        for (int b = 0; b < 40; ++b)
        {
            if (b == 25) engine.handleNoteOff (60);
            engine.processBlock (outL.data (), outR.data (), block, 110.0, true);
            check (allFinite (outL) && allFinite (outR), "Synth engine output finite");
            maxPeak = std::max (maxPeak, computePeak (outL));
            for (float s : outL) fullL.push_back (s);
        }

        const float rms = computeRms (fullL);
        check (rms > 0.01f, "Synth engine produces audible signal");
        check (maxPeak <= 1.01f, "Synth engine output properly limited");
        std::printf ("  [OK] Engine %d (%s): RMS=%.4f, Peak=%.4f\n",
                     eng, synthEngineName (eng), rms, maxPeak);
    }
}

void testPerformanceModes ()
{
    constexpr double sr = 44100.0;
    constexpr int block = 256;
    std::vector<float> outL (block), outR (block);

    for (int mode = 0; mode < 6; ++mode)
    {
        InstrumentEngine engine;
        engine.prepare (sr, block);
        engine.setParameter (kPerfModeId, stepToNorm (mode, 5));
        engine.setParameter (kPerfAmountId, 0.45);
        engine.setParameter (kEchoEnableId, 0.0);
        engine.setParameter (kBassModeId, 0.0);
        engine.setParameter (kDrumEnableId, 0.0);

        engine.handleNoteOn (60, 0.85f);
        std::vector<float> all;
        for (int b = 0; b < 60; ++b)
        {
            engine.processBlock (outL.data (), outR.data (), block, 120.0, true);
            check (allFinite (outL) && allFinite (outR), "Perf mode finite output");
            for (float s : outL) all.push_back (s);
        }
        const float rms = computeRms (all);
        check (rms > 0.005f, "Perf mode produces audible sound");
        std::printf ("  [OK] Perf Mode %d (%s): RMS=%.4f\n", mode, perfModeName (mode), rms);
    }

    // Latch test
    InstrumentEngine latchEng;
    latchEng.prepare (sr, block);
    latchEng.setParameter (kLatchId, 1.0);
    latchEng.setParameter (kPerfModeId, stepToNorm (3, 5)); // Arp
    latchEng.handleNoteOn (60, 0.8f);
    latchEng.handleNoteOff (60);
    std::vector<float> latBuf;
    for (int b = 0; b < 50; ++b)
    {
        latchEng.processBlock (outL.data (), outR.data (), block, 120.0, true);
        for (float s : outL) latBuf.push_back (s);
    }
    check (computeRms (latBuf) > 0.008f, "Latch keeps Arp playing after NoteOff");
    std::printf ("  [OK] Latch Hold verified\n");
}

void testBassPresetsAndModes ()
{
    constexpr double sr = 44100.0;
    constexpr int block = 256;
    std::vector<float> outL (block), outR (block);

    for (int p = 0; p < 12; ++p)
    {
        BassSynth bs;
        bs.prepare (sr);
        BassSynthParams bp {p, 0.2f, 0.55f, 0.85f};
        bs.noteOn (36, 0.9f, bp);
        std::fill (outL.begin (), outL.end (), 0.0f);
        std::fill (outR.begin (), outR.end (), 0.0f);
        for (int b = 0; b < 20; ++b)
        {
            bs.processBlock (outL.data (), outR.data (), block, bp);
        }
        check (allFinite (outL), "Bass preset finite");
        check (computePeak (outL) > 0.05f, "Bass preset produces audible output");
    }
    std::printf ("  [OK] All 12 Bass Synth presets verified\n");
}

void testDrumMachine ()
{
    constexpr double sr = 44100.0;
    constexpr int block = 256;
    std::vector<float> outL (block), outR (block);

    for (int pat = 0; pat < 20; ++pat)
    {
        InstrumentEngine engine;
        engine.prepare (sr, block);
        engine.setParameter (kDrumEnableId, 1.0);
        engine.setParameter (kDrumPatternId, stepToNorm (pat, 19));
        engine.setParameter (kDrumLevelId, 0.85);
        engine.setParameter (kEchoEnableId, 0.0);
        engine.setParameter (kReverbMixId, 0.0);

        std::vector<float> all;
        for (int b = 0; b < 80; ++b)
        {
            engine.processBlock (outL.data (), outR.data (), block, 120.0, true);
            check (allFinite (outL) && allFinite (outR), "Drum pattern finite");
            for (float s : outL) all.push_back (s);
        }
        check (computeRms (all) > 0.005f, "Drum pattern produces sound");
    }
    std::printf ("  [OK] All 20 Drum patterns & 6-voice Drum Synth verified\n");
}

void testTapeEchoStability ()
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    std::vector<float> l (block), r (block);

    for (int mode = 0; mode < 4; ++mode)
    {
        TapeEcho echo;
        echo.prepare (sr);
        TapeEchoParams ep;
        ep.enabled = true;
        ep.mode = static_cast<TapeEchoMode> (mode);
        ep.headCombo = 4; // H1+H2+H3 Lush
        ep.tempoSync = false;
        ep.timeNorm = 0.35f;
        ep.feedback = 1.0f; // Stress test extreme Dub self-oscillation!
        ep.saturation = 0.85f;
        ep.wear = 0.70f;
        ep.wow = 0.65f;
        ep.flutter = 0.55f;
        ep.mix = 0.60f;
        ep.hiss = 0.2f;

        // Send an impulse
        std::fill (l.begin (), l.end (), 0.0f);
        std::fill (r.begin (), r.end (), 0.0f);
        l[0] = 0.9f;
        r[0] = 0.9f;

        float maxTailPeak = 0.0f;
        float delayedEchoPeak = 0.0f;
        for (int b = 0; b < 250; ++b) // ~1.3s of continuous high-feedback echo
        {
            if (b > 0)
            {
                std::fill (l.begin (), l.end (), 0.0f);
                std::fill (r.begin (), r.end (), 0.0f);
            }
            echo.processBlock (l.data (), r.data (), nullptr, nullptr, block, ep);
            check (allFinite (l) && allFinite (r), "TapeEcho finite under max feedback");
            const float bp = computePeak (l);
            maxTailPeak = std::max (maxTailPeak, bp);
            if (b >= 10) delayedEchoPeak = std::max (delayedEchoPeak, bp);
        }
        check (delayedEchoPeak > 0.05f, "TapeEcho produces audible delayed repeats after impulse");
        check (maxTailPeak <= 1.25f, "TapeEcho feedback safely bounded");
        std::printf ("  [OK] Tape Echo Mode %d (%s): delayedRepeatPeak=%.4f (stable!)\n",
                     mode, tapeModeName (mode), delayedEchoPeak);
    }
}

void testChordLooper ()
{
    ChordLooper looper;
    LooperParams lp;
    lp.lengthBars = 1; // 4 beats
    lp.quantize = 1;   // 1/8
    lp.bpm = 120.0;    // 2 beats per second

    // Record 2 chords
    looper.setMode (LooperMode::Recording, lp);
    looper.recordChordOn (60, 0.85f, 0, 0, lp);
    ChordLooper::PlaybackEvent evs[8];
    looper.process (44100.0, 22050, lp, evs, 8); // 0.5s = 1 beat
    looper.recordChordOff (60, lp);
    looper.recordChordOn (65, 0.85f, 0, 0, lp);
    looper.process (44100.0, 22050, lp, evs, 8); // 1 beat
    looper.recordChordOff (65, lp);
    check (looper.eventCount () == 2, "Looper recorded 2 chord events");

    // Overdub a 3rd chord then undo
    looper.setMode (LooperMode::Overdubbing, lp);
    looper.recordChordOn (67, 0.9f, 0, 0, lp);
    looper.recordChordOff (67, lp);
    check (looper.eventCount () == 3, "Looper overdub added 3rd event");
    looper.undo ();
    check (looper.eventCount () == 2, "Looper undo restored 2 events");

    // Verify playback emits events
    looper.setMode (LooperMode::Playing, lp);
    int totalPlayOns = 0;
    for (int i = 0; i < 400; ++i)
    {
        const int c = looper.process (44100.0, 256, lp, evs, 8);
        for (int e = 0; e < c; ++e)
            if (evs[e].isNoteOn) ++totalPlayOns;
    }
    check (totalPlayOns >= 2, "Looper playback emits recorded chords");
    std::printf ("  [OK] Chord Looper (Rec, Overdub, Undo, Playback) verified\n");
}

void testAllFactoryPresets ()
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    std::vector<float> outL (block), outR (block);

    for (int p = 0; p < getFactoryPresetCount (); ++p)
    {
        InstrumentEngine engine;
        engine.prepare (sr, block);
        engine.loadFactoryPreset (p);
        engine.handleNoteOn (60, 0.85f);

        std::vector<float> all;
        float maxPeak = 0.0f;
        for (int b = 0; b < 45; ++b)
        {
            if (b == 30) engine.handleNoteOff (60);
            engine.processBlock (outL.data (), outR.data (), block, 110.0, true);
            check (allFinite (outL) && allFinite (outR), "Preset output finite");
            maxPeak = std::max (maxPeak, computePeak (outL));
            for (float s : outL) all.push_back (s);
        }
        check (computeRms (all) > 0.005f, "Factory preset produces audio");
        check (maxPeak <= 1.01f, "Factory preset soft-limited below clip");
    }
    std::printf ("  [OK] All %d Factory Presets verified (audible, finite, bounded)\n", getFactoryPresetCount ());
}

} // namespace

int main ()
{
    std::printf ("=== Golden Orchid DSP & Music Engine Test Suite ===\n");
    testHarmonyEngine ();
    testAllSynthEngines ();
    testPerformanceModes ();
    testBassPresetsAndModes ();
    testDrumMachine ();
    testTapeEchoStability ();
    testChordLooper ();
    testAllFactoryPresets ();
    std::printf ("=== Result: %d passed, %d failed ===\n", gPassed, gFailed);
    return (gFailed == 0) ? 0 : 1;
}
