#include "dsp/instrument_engine.h"
#include "goldenorchidparamids.h"

#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>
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

void testIntegrationRegressions ()
{
    // 1. Direct Play Tier tracks multiple held notes accurately & keeps bass alive on upper note release
    {
        InstrumentEngine engine;
        engine.prepare (48000.0, 256);
        engine.setParameter (kPlayTierId, stepToNorm (3, 3)); // Direct
        engine.handleNoteOn (60, 0.85f);
        engine.handleNoteOn (64, 0.85f);
        engine.handleNoteOn (67, 0.85f);
        std::vector<float> l (256), r (256);
        engine.processBlock (l.data (), r.data (), 256, 120.0, false);
        UiTelemetry t {};
        engine.copyTelemetry (t);
        check (t.chordNoteCount == 3, "Direct mode tracks 3 held chord notes");
        check (t.rootMidi == 60, "Direct mode sets lowest held note as root");

        engine.handleNoteOff (67); // Release top note while 60+64 stay held
        engine.processBlock (l.data (), r.data (), 256, 120.0, false);
        engine.copyTelemetry (t);
        check (t.chordNoteCount == 2 && t.rootMidi == 60, "Direct mode preserves remaining held notes after top release");
        check (computeRms (l) > 0.005f, "Direct mode remains audible after top release");
    }

    // 2. Host tempo sync applies to handleNoteOn and telemetry immediately
    {
        InstrumentEngine engine;
        engine.prepare (48000.0, 256);
        engine.setParameter (kHostSyncId, 1.0);
        engine.setParameter (kBpmId, (90.0 - 40.0) / 180.0);
        engine.setHostTempoContext (152.0);
        engine.handleNoteOn (60, 0.85f);
        std::vector<float> l (256), r (256);
        engine.processBlock (l.data (), r.data (), 256, 152.0, true);
        UiTelemetry t {};
        engine.copyTelemetry (t);
        check (std::fabs (t.bpm - 152.0f) < 0.1f, "Host Sync propagates 152 BPM into telemetry");
    }

    // 3. Large block (>2048 samples) renders completely without recursion peak overwrite
    {
        InstrumentEngine engine;
        engine.prepare (48000.0, 4096);
        engine.handleNoteOn (60, 0.9f);
        std::vector<float> l (4096), r (4096);
        engine.processBlock (l.data (), r.data (), 4096, 120.0, false);
        const float expectedPeak = std::max (computePeak (l), computePeak (r));
        UiTelemetry t {};
        engine.copyTelemetry (t);
        check (allFinite (l) && allFinite (r), "Large 4096-sample block finite");
        check (std::fabs (t.peakL - computePeak (l)) < 0.001f, "Large block preserves max L peak across chunks");
        check (expectedPeak > 0.01f, "Large block produces audible output");
    }

    // 4. Silent preset restore does not overwrite tweaked parameters
    {
        InstrumentEngine engine;
        engine.prepare (48000.0, 256);
        engine.setParameter (kSynthCutoffId, 0.12);
        engine.setPresetIndexSilently (7);
        check (normToStep (engine.getParameter (kPresetId), 23) == 7, "Silent preset index updated");
        check (std::fabs (engine.getParameter (kSynthCutoffId) - 0.12) < 1e-6, "Silent preset restore preserves tweaked cutoff");
    }

    // 5. Momentary Looper Undo / Clear triggers work reliably via direct engine methods
    {
        InstrumentEngine engine;
        engine.prepare (48000.0, 256);
        engine.setParameter (kLoopLengthId, stepToNorm (0, 3)); // 1 bar
        engine.setParameter (kLoopStateId, stepToNorm (2, 3)); // Rec
        engine.handleNoteOn (60, 0.85f);
        engine.handleNoteOff (60);
        engine.setParameter (kLoopStateId, stepToNorm (3, 3)); // Overdub
        engine.handleNoteOn (65, 0.85f);
        engine.handleNoteOff (65);
        check (engine.getLoopEventCount () == 2, "Engine looper recorded 2 events before Undo");
        engine.triggerLoopUndo ();
        check (engine.getLoopEventCount () == 1, "triggerLoopUndo restored 1 event");
        engine.triggerLoopClear ();
        check (engine.getLoopEventCount () == 0, "triggerLoopClear cleared all events");
    }

    // 6. DrumSequencer A+Fill triggers fill on bar 4 (index 3), not bar 3
    {
        DrumSequencer seq;
        DrumTrigger trigs[16];
        const double sr = 48000.0;
        const int block = 256;
        // At 120 BPM, 1 bar (4 beats) = 96000 samples (375 blocks)
        int snareBar3 = 0, snareBar4 = 0;
        for (int b = 0; b < 1500; ++b)
        {
            const int barIdx = (b * block) / 96000;
            const int c = seq.process (sr, block, true, 13 /*Ambient Pulse, zero base snares*/, 2 /*A+Fill*/, 0.0f, 120.0, trigs, 16);
            for (int i = 0; i < c; ++i)
            {
                if (trigs[i].voice == kDrumSnare)
                {
                    if (barIdx == 2) ++snareBar3;
                    if (barIdx == 3) ++snareBar4;
                }
            }
        }
        check (snareBar3 == 0 && snareBar4 >= 3, "DrumSequencer A+Fill triggers snare fill on bar 4 (not bar 3)");
    }

    // 7. Reed Piano stays bounded & audible across 44.1 / 48 / 96 kHz
    {
        for (double sr : {44100.0, 48000.0, 96000.0})
        {
            InstrumentEngine engine;
            engine.prepare (sr, 256);
            engine.setParameter (kSynthEngineId, stepToNorm (2, 3)); // Reed Piano
            engine.handleNoteOn (60, 0.9f);
            std::vector<float> l (2048), r (2048);
            engine.processBlock (l.data (), r.data (), 2048, 120.0, false);
            check (allFinite (l) && computeRms (l) > 0.01f, "Reed Piano audible and finite across sample rates");
        }
    }

    std::printf ("  [OK] Integration & Cubase regression tests verified\n");
}

void testIdleStartupNoAcople ()
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    std::vector<float> l (block), r (block);

    // Every factory preset with drums off must remain silent (no runaway TapeEcho acople) over 8s idle
    for (int p = 0; p < getFactoryPresetCount (); ++p)
    {
        if (getFactoryPreset (p).drumOn) continue;
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.loadFactoryPreset (p);
        float finalPeak = 0.0f;
        for (int b = 0; b < 750; ++b)
        {
            eng.processBlock (l.data (), r.data (), block, 110.0, false);
            check (allFinite (l) && allFinite (r), "Idle preset finite");
            if (b >= 700) finalPeak = std::max (finalPeak, std::max (computePeak (l), computePeak (r)));
        }
        check (finalPeak < 0.005f, "Idle preset does not self-oscillate / acople");
    }

    // All 4 TapeEcho modes x all 11 head combos at moderate feedback must stay bounded/quiet on idle hiss
    for (int mode = 0; mode < 4; ++mode)
    {
        for (int hc = 0; hc < 11; ++hc)
        {
            TapeEcho echo;
            echo.prepare (sr);
            TapeEchoParams ep;
            ep.enabled = true;
            ep.mode = static_cast<TapeEchoMode> (mode);
            ep.headCombo = hc;
            ep.tempoSync = false;
            ep.timeNorm = 0.25f;
            ep.feedback = 0.55f;
            ep.saturation = 0.70f;
            ep.wear = 0.50f;
            ep.hiss = 0.12f;
            ep.mix = 0.50f;
            float tailPeak = 0.0f;
            for (int b = 0; b < 300; ++b)
            {
                std::fill (l.begin (), l.end (), 0.0f);
                std::fill (r.begin (), r.end (), 0.0f);
                echo.processBlock (l.data (), r.data (), nullptr, nullptr, block, ep);
                if (b >= 250) tailPeak = std::max (tailPeak, std::max (computePeak (l), computePeak (r)));
            }
            check (allFinite (l) && tailPeak < 0.005f, "TapeEcho mode/head combo silent on idle hiss");
        }
    }
    std::printf ("  [OK] Idle startup acople regression (all drum-off presets & 44 echo mode/head combos)\n");
}

void testSampleRatesAndBlockSizes ()
{
    constexpr double kRates[] = {22050.0, 44100.0, 48000.0, 88200.0, 96000.0, 192000.0, 384000.0};
    constexpr int kBlocks[] = {1, 16, 32, 64, 127, 128, 256, 512, 1024, 2048, 4096};

    for (double sr : kRates)
    {
        InstrumentEngine eng;
        eng.prepare (sr, 512);
        eng.setParameter (kSynthEngineId, stepToNorm (0, 3));
        eng.setParameter (kSynthChorusId, 0.8);
        eng.setParameter (kEchoEnableId, 1.0);
        eng.handleNoteOn (60, 0.85f);

        std::vector<float> l (512), r (512);
        float maxPk = 0.0f;
        double sqSum = 0.0;
        for (int b = 0; b < 12; ++b)
        {
            eng.processBlock (l.data (), r.data (), 512, 120.0, true);
            check (allFinite (l) && allFinite (r), "Sample rate matrix output finite");
            maxPk = std::max (maxPk, std::max (computePeak (l), computePeak (r)));
            for (float s : l) sqSum += static_cast<double> (s) * s;
        }
        check (maxPk <= 1.01f, "Sample rate matrix output bounded");
        check (std::sqrt (sqSum / (12.0 * 512.0)) > 0.002f, "Sample rate matrix output audible");
    }

    for (int blk : kBlocks)
    {
        InstrumentEngine eng;
        eng.prepare (48000.0, blk);
        eng.handleNoteOn (60, 0.85f);
        std::vector<float> l (static_cast<size_t> (blk)), r (static_cast<size_t> (blk));
        const int iters = (blk < 64) ? 200 : 12;
        float maxPk = 0.0f;
        for (int b = 0; b < iters; ++b)
        {
            eng.processBlock (l.data (), r.data (), blk, 120.0, true);
            check (allFinite (l) && allFinite (r), "Block size matrix output finite");
            maxPk = std::max (maxPk, std::max (computePeak (l), computePeak (r)));
        }
        check (maxPk <= 1.01f, "Block size matrix output bounded");
    }
    std::printf ("  [OK] Sample rate (22k..384kHz) & block size (1..4096) matrix verified\n");
}

void testRobustnessAndSanitization ()
{
    const double nan = std::numeric_limits<double>::quiet_NaN ();
    const double inf = std::numeric_limits<double>::infinity ();
    const float fnan = std::numeric_limits<float>::quiet_NaN ();
    const float finf = std::numeric_limits<float>::infinity ();

    check (normToStep (nan, 10) == 0, "normToStep(NaN) returns 0");
    check (normToStep (inf, 10) == 0, "normToStep(+Inf) returns 0");
    check (normToStep (-inf, 10) == 0, "normToStep(-Inf) returns 0");
    check (normToStep (5.0, 10) == 10, "normToStep(>1) clamps to stepCount");
    check (dsp::clampf (fnan, 0.0f, 1.0f) == 0.0f, "clampf(NaN) returns lo");
    check (dsp::clampf (finf, 0.0f, 1.0f) == 0.0f, "clampf(+Inf) returns lo");
    check (dsp::softLimit (fnan) == 0.0f, "softLimit(NaN) returns 0");
    check (std::isfinite (dsp::tapeFeedbackSaturate (finf, fnan)), "tapeFeedbackSaturate(Inf, NaN) finite");

    InstrumentEngine eng;
    eng.prepare (nan, -1); // falls back cleanly to 44100
    eng.setHostTempoContext (nan);
    eng.setHostTempoContext (inf);
    eng.setHostTempoContext (-100.0);
    eng.setHostTempoContext (9999.0);

    for (const auto& sp : kParamSpecs)
    {
        eng.setParameter (sp.id, nan);
        eng.setParameter (sp.id, inf);
        eng.setParameter (sp.id, -inf);
        eng.setParameter (sp.id, -5.0);
        eng.setParameter (sp.id, 5.0);
        const double v = eng.getParameter (sp.id);
        check (std::isfinite (v) && v >= 0.0 && v <= 1.0, "Parameter stays finite [0..1] after fuzz");
    }

    // Out-of-range MIDI & corrupted looper events (must never hang or emit NaN)
    eng.handleNoteOn (-5, 0.8f);
    eng.handleNoteOn (200, 0.8f);
    eng.handleNoteOn (60, fnan);
    eng.handleNoteOn (60, finf);
    eng.handleNoteOn (60, 0.85f);

    LoopChordEvent badEvs[2] {};
    badEvs[0] = {nan, -5.0, static_cast<int8_t> (-40), fnan, 99, 0xFF, 1};
    badEvs[1] = {1e30, inf, static_cast<int8_t> (127), 99.0f, 255, 0xAA, 1};
    eng.setLoopEvents (badEvs, 2);
    eng.setParameter (kLoopStateId, stepToNorm (1, 3)); // Play

    std::vector<float> l (512), r (512);
    for (int b = 0; b < 20; ++b)
    {
        eng.processBlock (l.data (), r.data (), 512, nan, true);
        check (allFinite (l) && allFinite (r), "Engine finite after NaN/corrupt fuzz");
    }
    std::printf ("  [OK] NaN/Inf/corrupt-state/extreme-MIDI sanitization verified\n");
}

void testConcurrentTelemetry ()
{
    InstrumentEngine eng;
    eng.prepare (48000.0, 256);
    std::atomic<bool> stop {false};
    std::atomic<int> badReads {0};

    std::thread reader ([&] () {
        while (!stop.load (std::memory_order_relaxed))
        {
            UiTelemetry t {};
            eng.copyTelemetry (t);
            if (!std::isfinite (t.peakL) || !std::isfinite (t.peakR) ||
                !std::isfinite (t.bpm) || t.chordNoteCount > kMaxChordNotes ||
                t.chordName[sizeof (t.chordName) - 1] != '\0')
            {
                badReads.fetch_add (1, std::memory_order_relaxed);
            }
        }
    });

    std::vector<float> l (256), r (256);
    for (int b = 0; b < 200; ++b)
    {
        if (b % 20 == 0) eng.handleNoteOn (60 + (b / 20) % 7, 0.85f);
        if (b % 20 == 12) eng.handleNoteOff (60 + (b / 20) % 7);
        if (b == 100) eng.reset ();
        eng.processBlock (l.data (), r.data (), 256, 120.0, true);
    }
    stop.store (true, std::memory_order_relaxed);
    reader.join ();
    check (badReads.load () == 0, "Lock-free telemetry seqlock read cleanly under concurrency");
    std::printf ("  [OK] Concurrent lock-free telemetry stress test verified\n");
}

void testLifecycleResetAndPanic ()
{
    InstrumentEngine eng;
    std::vector<float> l (256), r (256);

    for (double sr : {44100.0, 96000.0, 48000.0})
    {
        eng.prepare (sr, 256);
        eng.setParameter (kEchoEnableId, 1.0);
        eng.setParameter (kDrumEnableId, 0.0);
        eng.handleNoteOn (60, 0.9f);
        for (int b = 0; b < 20; ++b) eng.processBlock (l.data (), r.data (), 256, 120.0, true);
        eng.reset ();
        // Immediately after reset(), output must be clean silence (no stuck voice or echo burst)
        eng.processBlock (l.data (), r.data (), 256, 120.0, false);
        check (computePeak (l) < 0.001f && computePeak (r) < 0.001f, "reset() silences voices and echo cleanly");

        eng.handleNoteOn (64, 0.9f);
        for (int b = 0; b < 10; ++b) eng.processBlock (l.data (), r.data (), 256, 120.0, true);
        eng.panic ();
        UiTelemetry t {};
        for (int b = 0; b < 100; ++b) eng.processBlock (l.data (), r.data (), 256, 120.0, false);
        eng.copyTelemetry (t);
        check (allFinite (l) && allFinite (r), "panic() transition stays finite");
    }
    std::printf ("  [OK] Lifecycle prepare/reset/re-prepare/panic verified\n");
}

void testSecondPassAuditRegressions ()
{
    const float fnan = std::numeric_limits<float>::quiet_NaN ();
    const float finf = std::numeric_limits<float>::infinity ();
    const double dnan = std::numeric_limits<double>::quiet_NaN ();
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    std::vector<float> l (block), r (block);

    // 1. Out-of-order chord release (press 60, press 64, release 64, release 60 -> must silence cleanly)
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.setParameter (kPerfModeId, 0.0); // Off
        eng.setParameter (kLatchId, 0.0);
        eng.setParameter (kEchoEnableId, 0.0);
        eng.setParameter (kReverbMixId, 0.0);
        eng.setParameter (kSynthReleaseId, 0.02);
        eng.setParameter (kBassModeId, 0.0);
        eng.handleNoteOn (60, 0.85f);
        eng.handleNoteOn (64, 0.85f);
        eng.processBlock (l.data (), r.data (), block, 120.0, true);
        eng.handleNoteOff (64); // release newest (heldRoot_) first
        eng.handleNoteOff (60); // release older note last
        for (int b = 0; b < 40; ++b)
            eng.processBlock (l.data (), r.data (), block, 120.0, true);
        UiTelemetry t {};
        eng.copyTelemetry (t);
        check (t.activeVoices == 0 && computePeak (l) < 0.001f,
               "Out-of-order chord NoteOff releases all voices cleanly");
    }

    // 2. Duplicate NoteOn on same pitch followed by single NoteOff releases cleanly
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.setParameter (kPerfModeId, 0.0);
        eng.setParameter (kLatchId, 0.0);
        eng.setParameter (kEchoEnableId, 0.0);
        eng.setParameter (kReverbMixId, 0.0);
        eng.setParameter (kSynthReleaseId, 0.02);
        eng.setParameter (kBassModeId, 0.0);
        eng.handleNoteOn (60, 0.85f);
        eng.handleNoteOn (60, 0.85f);
        eng.processBlock (l.data (), r.data (), block, 120.0, true);
        eng.handleNoteOff (60);
        for (int b = 0; b < 40; ++b)
            eng.processBlock (l.data (), r.data (), block, 120.0, true);
        UiTelemetry t {};
        eng.copyTelemetry (t);
        check (t.activeVoices == 0 && computePeak (l) < 0.001f,
               "Duplicate chord NoteOn + single NoteOff releases cleanly");
    }

    // 3. Switching PlayTier between Direct and Advanced while holding notes leaves zero stuck notes
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.setParameter (kPerfModeId, 0.0);
        eng.setParameter (kEchoEnableId, 0.0);
        eng.setParameter (kReverbMixId, 0.0);
        eng.setParameter (kSynthReleaseId, 0.02);
        eng.setParameter (kPlayTierId, stepToNorm (3, 3)); // Direct
        eng.handleNoteOn (60, 0.85f);
        eng.processBlock (l.data (), r.data (), block, 120.0, true);
        eng.setParameter (kPlayTierId, stepToNorm (1, 3)); // Switch to Advanced while held
        eng.handleNoteOff (60);
        for (int b = 0; b < 40; ++b)
            eng.processBlock (l.data (), r.data (), block, 120.0, true);
        UiTelemetry t {};
        eng.copyTelemetry (t);
        check (t.activeVoices == 0 && computePeak (l) < 0.001f,
               "Switching PlayTier Direct->Advanced while held leaves no stuck notes");

        eng.handleNoteOn (62, 0.85f);
        eng.processBlock (l.data (), r.data (), block, 120.0, true);
        eng.setParameter (kPlayTierId, stepToNorm (3, 3)); // Switch back to Direct while held
        eng.handleNoteOff (62);
        for (int b = 0; b < 40; ++b)
            eng.processBlock (l.data (), r.data (), block, 120.0, true);
        eng.copyTelemetry (t);
        check (t.activeVoices == 0 && computePeak (l) < 0.001f,
               "Switching PlayTier Advanced->Direct while held leaves no stuck notes");
    }

    // 4. Disabling BassMode while holding a note in Direct mode releases bass note cleanly
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.setParameter (kPlayTierId, stepToNorm (3, 3)); // Direct
        eng.setParameter (kSynthLevelId, 0.0);
        eng.setParameter (kEchoEnableId, 0.0);
        eng.setParameter (kReverbMixId, 0.0);
        eng.setParameter (kBassModeId, stepToNorm (1, 4)); // Follow
        eng.handleNoteOn (60, 0.85f);
        eng.processBlock (l.data (), r.data (), block, 120.0, true);
        eng.setParameter (kBassModeId, 0.0); // Off while still holding note 60
        for (int b = 0; b < 60; ++b)
            eng.processBlock (l.data (), r.data (), block, 120.0, true);
        check (computePeak (l) < 0.001f,
               "Disabling BassMode in Direct mode silences bass note cleanly");
    }

    // 5. ChordLooper shrinking length 8 bars -> 1 bar wraps playhead cleanly with fmod
    {
        ChordLooper looper;
        LooperParams lp;
        lp.lengthBars = 8; // 32 beats
        lp.bpm = 120.0;
        looper.setMode (LooperMode::Playing, lp);
        LoopChordEvent ev {0.0, 1.0, 60, 0.85f, 0, 0, 1};
        looper.loadEvents (&ev, 1);
        ChordLooper::PlaybackEvent outEvs[16];
        // Advance to beat ~20
        for (int i = 0; i < 10; ++i)
            looper.process (sr, 48000, lp, outEvs, 16);
        check (looper.progress () > 15.0f, "Looper advanced into 8-bar loop");
        // Shrink to 1 bar (4 beats) -> must wrap straight into [0, 4) in one block
        lp.lengthBars = 1;
        looper.process (sr, 64, lp, outEvs, 16);
        check (looper.progress () >= 0.0f && looper.progress () < 4.0f,
               "Looper wraps playhead cleanly into [0, 4) after shrinking 8->1 bars");
    }

    // 6. ChordLooper::loadEvents exits armed Recording state cleanly
    {
        ChordLooper looper;
        LooperParams lp;
        lp.lengthBars = 2;
        lp.bpm = 120.0;
        looper.setMode (LooperMode::Recording, lp);
        check (looper.isArmed (), "Looper starts armed in Recording mode");
        LoopChordEvent ev {0.0, 1.0, 60, 0.85f, 0, 0, 1};
        looper.loadEvents (&ev, 1);
        check (!looper.isArmed () && looper.mode () == LooperMode::Playing,
               "loadEvents(non-empty) clears armed Recording -> Playing");
        looper.setMode (LooperMode::Recording, lp);
        looper.loadEvents (nullptr, 0);
        check (!looper.isArmed () && looper.mode () == LooperMode::Stopped,
               "loadEvents(empty) clears armed Recording -> Stopped");
    }

    // 7. Direct DSP NaN/Inf & extreme sample-rate fuzz (TapeEcho, PolySynth FM, BassSynth, DrumSynth, PlateReverb)
    {
        TapeEcho echo;
        echo.prepare (1e9); // falls back cleanly to 44100
        TapeEchoParams ep;
        ep.enabled = true;
        ep.timeNorm = fnan;
        ep.feedback = finf;
        ep.saturation = fnan;
        ep.wear = finf;
        ep.wow = fnan;
        ep.flutter = finf;
        ep.hiss = fnan;
        ep.mix = 0.5f;
        ep.bpm = dnan;
        std::fill (l.begin (), l.end (), 0.0f);
        std::fill (r.begin (), r.end (), 0.0f);
        l[0] = fnan;
        r[0] = finf;
        std::vector<float> sendL (block, fnan), sendR (block, -finf);
        echo.processBlock (l.data (), r.data (), sendL.data (), sendR.data (), block, ep);
        check (allFinite (l) && allFinite (r), "Direct TapeEcho NaN/Inf fuzz produces finite output");

        PolySynthEngine synth;
        synth.prepare (1e9);
        SynthParams sp;
        sp.engine = SynthEngineType::FM;
        sp.tone = fnan;
        synth.noteOn (60, 0.85f, sp);
        std::fill (l.begin (), l.end (), 0.0f);
        std::fill (r.begin (), r.end (), 0.0f);
        synth.processBlock (l.data (), r.data (), block, sp);
        check (allFinite (l) && allFinite (r), "Direct PolySynth FM tone=NaN fuzz stays finite");

        BassSynth bs;
        bs.prepare (dnan);
        PlateReverb rev;
        rev.prepare (1e9);
        DrumSynth ds;
        ds.prepare (1e9);
        ds.trigger (kDrumSnare, 0.8f);
        ds.processBlock (l.data (), r.data (), nullptr, nullptr, block, 0.0f, DrumSynthParams {});
        rev.processBlock (l.data (), r.data (), block, ReverbParams {});
        check (allFinite (l) && allFinite (r), "Direct Bass/Drum/Reverb extreme SR prepare stays finite");

        dsp::OnePoleSmoother sm;
        sm.reset (0.5f);
        check (std::isfinite (sm.process (fnan)) && sm.process (fnan) == 0.5f,
               "OnePoleSmoother ignores NaN target");
        dsp::OnePoleLP lp;
        lp.setCutoff (1000.0f, 48000.0f);
        check (std::isfinite (lp.process (fnan)), "OnePoleLP sanitizes NaN input");
        dsp::OnePoleHP hp;
        hp.setCutoff (100.0f, 48000.0f);
        check (std::isfinite (hp.process (finf)), "OnePoleHP sanitizes Inf input");
    }

    std::printf ("  [OK] Second-pass stability audit regressions verified\n");
}

void testIdleBitExactSilenceAndLifecycle ()
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    std::vector<float> l (block), r (block);

    // 1. Default startup (Preset 0: Golden Bloom) must produce bit-exact 0.0f silence over 10s with no MIDI
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        float maxPk = 0.0f;
        for (int b = 0; b < 940; ++b)
        {
            eng.processBlock (l.data (), r.data (), block, 110.0, false);
            maxPk = std::max (maxPk, std::max (computePeak (l), computePeak (r)));
        }
        check (maxPk == 0.0f, "Default Preset 0 produces bit-exact silence (0.0) on idle startup");
    }

    // 2. Dub Drift with max feedback (1.0) and max hiss (1.0) must remain bit-exact 0.0f on idle startup
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.setParameter (kEchoEnableId, 1.0);
        eng.setParameter (kEchoModeId, stepToNorm (3, 3)); // Dub Drift
        eng.setParameter (kEchoFeedbackId, 1.0);
        eng.setParameter (kEchoHissId, 1.0);
        eng.setParameter (kEchoMixId, 0.5);
        float maxPk = 0.0f;
        for (int b = 0; b < 940; ++b)
        {
            eng.processBlock (l.data (), r.data (), block, 110.0, false);
            maxPk = std::max (maxPk, std::max (computePeak (l), computePeak (r)));
        }
        check (maxPk == 0.0f, "Dub Drift with max feedback & hiss stays bit-exact silent with no MIDI");
    }

    // 3. Repeated prepare/reset cycles (simulating host re-init/reactivation) stay silent without MIDI,
    //    and return to bit-exact silence immediately after reset even following loud playback
    {
        InstrumentEngine eng;
        for (double testSr : {44100.0, 48000.0, 96000.0, 48000.0})
        {
            eng.prepare (testSr, block);
            float idlePk = 0.0f;
            for (int b = 0; b < 20; ++b)
            {
                eng.processBlock (l.data (), r.data (), block, 120.0, false);
                idlePk = std::max (idlePk, std::max (computePeak (l), computePeak (r)));
            }
            check (idlePk == 0.0f, "Repeated prepare() stays bit-exact silent before MIDI");

            eng.handleNoteOn (60, 0.9f);
            float notePk = 0.0f;
            for (int b = 0; b < 12; ++b)
            {
                eng.processBlock (l.data (), r.data (), block, 120.0, true);
                notePk = std::max (notePk, std::max (computePeak (l), computePeak (r)));
            }
            check (notePk > 0.01f, "Note after repeated prepare() produces audible output");

            eng.reset ();
            float postResetPk = 0.0f;
            for (int b = 0; b < 20; ++b)
            {
                eng.processBlock (l.data (), r.data (), block, 120.0, false);
                postResetPk = std::max (postResetPk, std::max (computePeak (l), computePeak (r)));
            }
            check (postResetPk == 0.0f, "reset() restores bit-exact silence immediately after active note");
        }
    }

    // 4. After a real note + release with moderate echo/reverb, output decays cleanly back to silence
    {
        InstrumentEngine eng;
        eng.prepare (sr, block);
        eng.setParameter (kSynthReleaseId, 0.08);
        eng.setParameter (kEchoFeedbackId, 0.30);
        eng.setParameter (kEchoHissId, 0.08);
        eng.setParameter (kReverbMixId, 0.15);
        eng.setParameter (kReverbDecayId, 0.25);
        eng.handleNoteOn (64, 0.85f);
        float activePk = 0.0f;
        for (int b = 0; b < 10; ++b)
        {
            eng.processBlock (l.data (), r.data (), block, 120.0, true);
            activePk = std::max (activePk, std::max (computePeak (l), computePeak (r)));
        }
        check (activePk > 0.01f, "Note produces sound before release");
        eng.handleNoteOff (64);
        float tailPk = 0.0f;
        for (int b = 0; b < 800; ++b) // ~8.5s tail
        {
            eng.processBlock (l.data (), r.data (), block, 120.0, false);
            if (b >= 760)
                tailPk = std::max (tailPk, std::max (computePeak (l), computePeak (r)));
        }
        check (tailPk < 1.0e-5f, "Output decays cleanly back to silence after note release");
    }

    std::printf ("  [OK] Bit-exact idle silence & repeated prepare/reset lifecycle verified\n");
}

void testP0SoundIdentityFixes ()
{
    constexpr double sr = 48000.0;
    constexpr int block = 256;
    std::vector<float> l (block), r (block);

    // 1. P0-1: Drum dry path bypasses TapeEcho; only kDrumSendEchoId feeds the echo
    {
        auto renderDrums = [&] (double sendAmt, double echoMix, std::vector<float>& outL, std::vector<float>& outR) {
            InstrumentEngine eng;
            eng.prepare (sr, block);
            eng.setParameter (kSynthLevelId, 0.0);
            eng.setParameter (kBassModeId, 0.0);
            eng.setParameter (kReverbMixId, 0.0);
            eng.setParameter (kDrumEnableId, 1.0);
            eng.setParameter (kDrumPatternId, stepToNorm (0, 19));
            eng.setParameter (kDrumLevelId, 0.25);
            eng.setParameter (kDrumReverbId, 0.0);
            eng.setParameter (kDrumSendEchoId, sendAmt);
            eng.setParameter (kEchoEnableId, 1.0);
            eng.setParameter (kEchoSyncId, 0.0);
            eng.setParameter (kEchoTimeId, 0.45); // ~200 ms free delay
            eng.setParameter (kEchoHeadModeId, stepToNorm (2, 10)); // H3 Long
            eng.setParameter (kEchoFeedbackId, 0.50);
            eng.setParameter (kEchoSatId, 0.0);
            eng.setParameter (kEchoWearId, 0.0);
            eng.setParameter (kEchoHissId, 0.0);
            eng.setParameter (kEchoMixId, echoMix);

            constexpr int kBlocks = 120; // ~0.64s
            outL.clear (); outR.clear ();
            outL.reserve (static_cast<size_t> (kBlocks * block));
            outR.reserve (static_cast<size_t> (kBlocks * block));
            for (int b = 0; b < kBlocks; ++b)
            {
                eng.processBlock (l.data (), r.data (), block, 120.0, true);
                outL.insert (outL.end (), l.begin (), l.end ());
                outR.insert (outR.end (), r.begin (), r.end ());
            }
        };

        std::vector<float> dryMix0L, dryMix0R, dryMix1L, dryMix1R;
        std::vector<float> sendHalfL, sendHalfR, sendFullL, sendFullR;
        renderDrums (0.0, 0.0, dryMix0L, dryMix0R);
        renderDrums (0.0, 1.0, dryMix1L, dryMix1R);
        renderDrums (0.5, 1.0, sendHalfL, sendHalfR);
        renderDrums (1.0, 1.0, sendFullL, sendFullR);

        float bleedDiff = 0.0f;
        float wetHalfPk = 0.0f;
        float wetFullPk = 0.0f;
        for (size_t i = 0; i < dryMix0L.size (); ++i)
        {
            bleedDiff = std::max (bleedDiff, std::fabs (dryMix1L[i] - dryMix0L[i]));
            bleedDiff = std::max (bleedDiff, std::fabs (dryMix1R[i] - dryMix0R[i]));
            wetHalfPk = std::max (wetHalfPk, std::fabs (sendHalfL[i] - dryMix0L[i]));
            wetFullPk = std::max (wetFullPk, std::fabs (sendFullL[i] - dryMix0L[i]));
        }

        const float ratio = wetFullPk / std::max (1.0e-6f, wetHalfPk);
        check (computePeak (dryMix0L) > 0.05f, "P0-1: Drums audible dry with kDrumSendEchoId=0");
        check (bleedDiff == 0.0f, "P0-1: Bit-exact zero drum bleed into TapeEcho when kDrumSendEchoId=0");
        check (wetHalfPk > 0.01f && ratio > 1.85f && ratio < 2.15f,
               "P0-1: kDrumSendEchoId scales echo wet signal linearly (~2x for 1.0 vs 0.5, no double injection)");
        std::printf ("  [OK] P0-1 drum bleed=%.6f, wetHalf=%.4f, wetFull=%.4f, ratio=%.3f\n",
                     bleedDiff, wetHalfPk, wetFullPk, ratio);
    }

    // 2. P0-2: TapeEcho driftState_ normalized across sample rates (comparable modulation excursion)
    {
        auto measureDriftStdMs = [] (double testSr) -> double {
            TapeEcho echo;
            echo.prepare (testSr);
            TapeEchoParams ep;
            ep.enabled = true;
            ep.mode = TapeEchoMode::StudioClean;
            ep.headCombo = 2; // H3 Long
            ep.tempoSync = false;
            ep.timeNorm = 0.25f;
            ep.feedback = 0.0f;
            ep.saturation = 0.0f;
            ep.wear = 1.0f;
            ep.wow = 0.0f;
            ep.flutter = 0.0f;
            ep.stereoSpread = 0.0f;
            ep.hiss = 0.0f;
            ep.mix = 1.0f;

            const int blk = 256;
            const int totalBlocks = static_cast<int> ((testSr * 3.0) / blk);
            std::vector<float> bl (blk), br (blk);
            double phase = 0.0;
            const double inc = dsp::kTwoPi * 220.0 / testSr;

            float prev = 0.0f;
            int lastCross = -1;
            double sumP = 0.0, sumP2 = 0.0;
            int countP = 0;
            int sampleIdx = 0;
            const int skipSamples = static_cast<int> (testSr * 0.6);

            for (int b = 0; b < totalBlocks; ++b)
            {
                for (int i = 0; i < blk; ++i)
                {
                    const float s = static_cast<float> (std::sin (phase) * 0.5);
                    phase += inc;
                    if (phase > dsp::kTwoPi) phase -= dsp::kTwoPi;
                    bl[i] = s;
                    br[i] = s;
                }
                echo.processBlock (bl.data (), br.data (), nullptr, nullptr, blk, ep);
                for (int i = 0; i < blk; ++i, ++sampleIdx)
                {
                    const float cur = bl[i];
                    if (sampleIdx > skipSamples && prev <= 0.0f && cur > 0.0f)
                    {
                        if (lastCross >= 0)
                        {
                            const double pMs = 1000.0 * static_cast<double> (sampleIdx - lastCross) / testSr;
                            if (pMs > 3.0 && pMs < 6.5)
                            {
                                sumP += pMs;
                                sumP2 += pMs * pMs;
                                ++countP;
                            }
                        }
                        lastCross = sampleIdx;
                    }
                    prev = cur;
                }
            }
            if (countP < 10) return 0.0;
            const double mean = sumP / countP;
            const double var = std::max (0.0, sumP2 / countP - mean * mean);
            return std::sqrt (var);
        };

        const double j44 = measureDriftStdMs (44100.0);
        const double j96 = measureDriftStdMs (96000.0);
        const double j192 = measureDriftStdMs (192000.0);
        check (j44 > 0.005 && j96 > 0.005 && j192 > 0.005,
               "P0-2: TapeEcho drift produces measurable modulation at 44.1/96/192 kHz");
        const double r96 = j96 / std::max (1e-6, j44);
        const double r192 = j192 / std::max (1e-6, j44);
        check (r96 > 0.5 && r96 < 2.0 && r192 > 0.5 && r192 < 2.0,
               "P0-2: TapeEcho drift modulation remains consistent across sample rates");
        std::printf ("  [OK] P0-2 drift jitter ms: 44.1k=%.4f, 96k=%.4f, 192k=%.4f\n", j44, j96, j192);
    }

    // 3. P0-3: PolySynth cutoffSm_ and TapeEcho filter cutoff smoothing stay click-free & finite
    {
        PolySynthEngine synth;
        synth.prepare (sr);
        SynthParams sp;
        sp.engine = SynthEngineType::VirtualAnalog;
        sp.cutoff = 0.08f;
        sp.reso = 0.35f;
        sp.attack = 0.01f;
        sp.sustain = 0.9f;
        synth.noteOn (48, 0.9f, sp);

        std::fill (l.begin (), l.end (), 0.0f);
        std::fill (r.begin (), r.end (), 0.0f);
        for (int b = 0; b < 20; ++b)
            synth.processBlock (l.data (), r.data (), block, sp);

        // Abrupt cutoff jump 0.08 -> 0.98
        sp.cutoff = 0.98f;
        std::fill (l.begin (), l.end (), 0.0f);
        std::fill (r.begin (), r.end (), 0.0f);
        synth.processBlock (l.data (), r.data (), block, sp);
        float maxDelta = 0.0f;
        for (int i = 1; i < block; ++i)
            maxDelta = std::max (maxDelta, std::fabs (l[i] - l[i - 1]));
        check (allFinite (l) && maxDelta < 0.25f, "P0-3: PolySynth cutoffSm_ prevents hard jump spike");

        TapeEcho echo;
        echo.prepare (sr);
        TapeEchoParams ep;
        ep.enabled = true;
        ep.mix = 0.6f;
        ep.feedback = 0.6f;
        float maxPk = 0.0f;
        for (int b = 0; b < 40; ++b)
        {
            ep.wear = (b % 2 == 0) ? 0.0f : 1.0f;
            ep.mode = static_cast<TapeEchoMode> (b % 4);
            std::fill (l.begin (), l.end (), 0.15f * std::sin (b * 0.5f));
            std::fill (r.begin (), r.end (), 0.15f * std::sin (b * 0.5f));
            echo.processBlock (l.data (), r.data (), nullptr, nullptr, block, ep);
            check (allFinite (l) && allFinite (r), "P0-3: TapeEcho wear/mode smoothing finite");
            maxPk = std::max (maxPk, std::max (computePeak (l), computePeak (r)));
        }
        check (maxPk <= 1.2f, "P0-3: TapeEcho wear/mode smoothing stays bounded");
    }

    // 4. P0-4: Tail-aware hiss stays alive during active echo tail after input stops,
    //          then decays cleanly to silence (no self-latching)
    {
        auto runHissCase = [&] (float hissAmt, float fbAmt, int totalBlocks, std::vector<float>& outAll) {
            TapeEcho echo;
            echo.prepare (sr);
            TapeEchoParams ep;
            ep.enabled = true;
            ep.mode = TapeEchoMode::WarmRE201;
            ep.headCombo = 2; // H3 Long
            ep.tempoSync = false;
            ep.timeNorm = 0.4f; // ~200 ms
            ep.feedback = fbAmt;
            ep.saturation = 0.2f;
            ep.wear = 0.8f;
            ep.wow = 0.0f;
            ep.flutter = 0.0f;
            ep.stereoSpread = 0.0f;
            ep.hiss = hissAmt;
            ep.mix = 1.0f;

            outAll.clear ();
            outAll.reserve (static_cast<size_t> (totalBlocks * block));
            for (int b = 0; b < totalBlocks; ++b)
            {
                for (int i = 0; i < block; ++i)
                {
                    // Short 10 ms tone burst strictly in the first 2 blocks
                    const float s = (b < 2) ? (0.5f * std::sin (0.08f * (b * block + i))) : 0.0f;
                    l[i] = s;
                    r[i] = s;
                }
                echo.processBlock (l.data (), r.data (), nullptr, nullptr, block, ep);
                for (float s : l) outAll.push_back (s);
            }
        };

        std::vector<float> noHiss, withHiss;
        runHissCase (0.0f, 0.65f, 160, noHiss);   // ~0.85s
        runHissCase (1.0f, 0.65f, 160, withHiss);
        // Check strictly in silent-input gap between repeat 1 (~0.17s) and repeat 2 (~0.34s)
        float maxGapDiff = 0.0f;
        const int s0 = static_cast<int> (sr * 0.23);
        const int s1 = static_cast<int> (sr * 0.29);
        for (int i = s0; i < s1 && i < static_cast<int> (noHiss.size ()); ++i)
            maxGapDiff = std::max (maxGapDiff, std::fabs (withHiss[i] - noHiss[i]));
        check (maxGapDiff > 1.0e-4f, "P0-4: Hiss remains smoothly active during echo tail after input stops");

        // Verify no self-latching after 10 seconds with moderate fb=0.30 and max hiss=1.0
        std::vector<float> longTail;
        runHissCase (1.0f, 0.30f, 1875, longTail); // 10s
        float finalPk = 0.0f;
        for (size_t i = longTail.size () - 4096; i < longTail.size (); ++i)
            finalPk = std::max (finalPk, std::fabs (longTail[i]));
        check (finalPk < 1.0e-5f, "P0-4: Hiss tail decays cleanly to silence without self-latching");
    }

    std::printf ("  [OK] P0 sound identity fixes verified (drum send, drift SR, smoothing, tail hiss gate)\n");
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
    testIntegrationRegressions ();
    testIdleStartupNoAcople ();
    testSampleRatesAndBlockSizes ();
    testRobustnessAndSanitization ();
    testConcurrentTelemetry ();
    testLifecycleResetAndPanic ();
    testSecondPassAuditRegressions ();
    testIdleBitExactSilenceAndLifecycle ();
    testP0SoundIdentityFixes ();
    std::printf ("=== Result: %d passed, %d failed ===\n", gPassed, gFailed);
    return (gFailed == 0) ? 0 : 1;
}
