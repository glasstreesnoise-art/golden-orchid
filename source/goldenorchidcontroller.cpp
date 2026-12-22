#include "goldenorchidcontroller.h"
#include "dsp/bass_synth.h"
#include "dsp/presets.h"
#include "dsp/tape_echo.h"
#include "goldenorchidparamids.h"
#include "music/drum_sequencer.h"

#if defined(_WIN32)
#include "gui/goldenorchidview.h"
#endif

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "public.sdk/source/vst/vstparameters.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace GoldenOrchid {

namespace {

void addEnumParam (Steinberg::Vst::ParameterContainer& params, Steinberg::Vst::ParamID id,
                   const char* title, const char* const* items, int count,
                   double defaultNorm, bool canAutomate)
{
    Steinberg::Vst::TChar titleW[64];
    Steinberg::UString (titleW, 64).fromAscii (title);
    auto* p = new Steinberg::Vst::StringListParameter (
        titleW, id, nullptr,
        canAutomate ? Steinberg::Vst::ParameterInfo::kCanAutomate
                    : Steinberg::Vst::ParameterInfo::kNoFlags);
    for (int i = 0; i < count; ++i)
    {
        Steinberg::Vst::TChar itemW[64];
        Steinberg::UString (itemW, 64).fromAscii (items[i]);
        p->appendString (itemW);
    }
    p->setNormalized (defaultNorm);
    params.addParameter (p);
}

void addToggleParam (Steinberg::Vst::ParameterContainer& params, Steinberg::Vst::ParamID id,
                     const char* title, double defaultNorm, bool canAutomate)
{
    static constexpr const char* kOnOff[2] = {"Off", "On"};
    addEnumParam (params, id, title, kOnOff, 2, defaultNorm, canAutomate);
}

void addPctParam (Steinberg::Vst::ParameterContainer& params, Steinberg::Vst::ParamID id,
                  const char* title, double defaultNorm, bool canAutomate)
{
    Steinberg::Vst::TChar titleW[64];
    Steinberg::UString (titleW, 64).fromAscii (title);
    auto* p = new Steinberg::Vst::RangeParameter (
        titleW, id, STR16 ("%"), 0.0, 100.0, defaultNorm * 100.0, 0,
        canAutomate ? Steinberg::Vst::ParameterInfo::kCanAutomate
                    : Steinberg::Vst::ParameterInfo::kNoFlags);
    params.addParameter (p);
}

} // namespace

//------------------------------------------------------------------------
void Controller::registerAllParameters ()
{
    // Master / Global
    addPctParam (parameters, kGainId, "Master Gain", 0.72, true);

    {
        const char* names[24];
        for (int i = 0; i < 24; ++i) names[i] = getFactoryPresetName (i);
        addEnumParam (parameters, kPresetId, "Preset", names, 24, 0.0, false);
    }

    {
        auto* bpm = new Steinberg::Vst::RangeParameter (
            STR16 ("Tempo"), kBpmId, STR16 ("BPM"), 40.0, 220.0, 110.0, 0,
            Steinberg::Vst::ParameterInfo::kCanAutomate);
        parameters.addParameter (bpm);
    }
    addToggleParam (parameters, kHostSyncId, "Host Sync", 1.0, false);
    addToggleParam (parameters, kPanicId, "Panic", 0.0, false);

    // Harmony Engine
    addToggleParam (parameters, kKeyModeId, "Key Mode", 1.0, true);
    static constexpr const char* kRoots[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    addEnumParam (parameters, kKeyRootId, "Key Root", kRoots, 12, 0.0, true);
    static constexpr const char* kScales[10] = {
        "Major", "Natural Min", "Dorian", "Phrygian", "Lydian",
        "Mixolydian", "Harmonic Min", "Melodic Min", "Pent Minor", "Pent Major"
    };
    addEnumParam (parameters, kScaleId, "Scale", kScales, 10, 0.0, true);
    static constexpr const char* kQuals[7] = {"Auto (Key)", "Dim", "Min", "Maj", "Sus4", "Aug", "Power 5"};
    addEnumParam (parameters, kChordQualityId, "Chord Type", kQuals, 7, 0.0, true);
    addToggleParam (parameters, kExt6Id, "Ext 6th", 0.0, true);
    addToggleParam (parameters, kExt7Id, "Ext m7", 0.0, true);
    addToggleParam (parameters, kExtMaj7Id, "Ext Maj7", 0.0, true);
    addToggleParam (parameters, kExt9Id, "Ext 9th", 0.0, true);
    static constexpr const char* kTiers[4] = {"Simple", "Advanced", "Free", "Direct"};
    addEnumParam (parameters, kPlayTierId, "Play Tier", kTiers, 4, stepToNorm (1, 3), true);
    addPctParam (parameters, kVoicingDialId, "Voicing Dial", 0.25, true);
    static constexpr const char* kSpreads[4] = {"Closed", "Open", "Wide", "Drop-2"};
    addEnumParam (parameters, kVoiceSpreadId, "Voice Spread", kSpreads, 4, stepToNorm (1, 3), true);
    static constexpr const char* kOcts[5] = {"-2", "-1", "0", "+1", "+2"};
    addEnumParam (parameters, kOctaveShiftId, "Octave Shift", kOcts, 5, 0.5, true);
    static constexpr const char* kVels[4] = {"Soft", "Linear", "Hard", "Fixed"};
    addEnumParam (parameters, kMidiVelCurveId, "Vel Curve", kVels, 4, stepToNorm (1, 3), false);
    addToggleParam (parameters, kLatchId, "Latch Hold", 0.0, true);

    // Performance Modes
    static constexpr const char* kPerfModes[6] = {"Off", "Strum", "Slop", "Arp", "Pattern", "Harp"};
    addEnumParam (parameters, kPerfModeId, "Perf Mode", kPerfModes, 6, stepToNorm (1, 5), true);
    static constexpr const char* kRates[8] = {"1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
    addEnumParam (parameters, kPerfRateId, "Perf Rate", kRates, 8, stepToNorm (4, 7), true);
    addPctParam (parameters, kPerfAmountId, "Perf Amount", 0.35, true);
    static constexpr const char* kPerfOcts[2] = {"1 Oct", "2 Oct"};
    addEnumParam (parameters, kPerfOctavesId, "Perf Octaves", kPerfOcts, 2, 0.0, true);
    static constexpr const char* kDirs[4] = {"Up", "Down", "UpDown", "Random"};
    addEnumParam (parameters, kPerfDirectionId, "Perf Direction", kDirs, 4, 0.0, true);
    static constexpr const char* kPerfPats[12] = {
        "Neo-Soul", "Quarter", "Dream 8th", "Lo-Fi Sync", "Indie Strum", "House Stabs",
        "Bossa Comp", "Dotted 8th", "Half-Time", "Driving 16", "Ballad", "Golden Psych"
    };
    addEnumParam (parameters, kPerfPatternId, "Perf Pattern", kPerfPats, 12, 0.0, true);
    addPctParam (parameters, kPerfSwingId, "Perf Swing", 0.15, true);
    addToggleParam (parameters, kPerfDensitySyncId, "Arp Density Sync", 1.0, false);
    addToggleParam (parameters, kPerfLockId, "Perf Lock", 0.0, false);

    // Sound Engines
    static constexpr const char* kEngines[4] = {"Virtual Analog", "4-Op FM", "Reed Piano", "Tape Keys"};
    addEnumParam (parameters, kSynthEngineId, "Sound Engine", kEngines, 4, 0.0, true);
    static constexpr const char* kTimbres[16] = {
        "01", "02", "03", "04", "05", "06", "07", "08",
        "09", "10", "11", "12", "13", "14", "15", "16"
    };
    addEnumParam (parameters, kChordPresetId, "Timbre Preset", kTimbres, 16, 0.0, true);
    addPctParam (parameters, kSynthCutoffId, "Cutoff", 0.68, true);
    addPctParam (parameters, kSynthResoId, "Resonance", 0.20, true);
    addPctParam (parameters, kSynthAttackId, "Attack", 0.08, true);
    addPctParam (parameters, kSynthDecayId, "Decay", 0.45, true);
    addPctParam (parameters, kSynthSustainId, "Sustain", 0.72, true);
    addPctParam (parameters, kSynthReleaseId, "Release", 0.42, true);
    addPctParam (parameters, kSynthFilterEnvId, "Filter Env", 0.38, true);
    addPctParam (parameters, kSynthDetuneId, "Analog Drift", 0.28, true);
    addPctParam (parameters, kSynthDriveId, "Drive", 0.18, true);
    addPctParam (parameters, kSynthChorusId, "Chorus / Trem", 0.35, true);
    addPctParam (parameters, kSynthLevelId, "Chord Level", 0.78, true);
    addPctParam (parameters, kSynthToneId, "Character", 0.30, true);

    // Bass Engine
    static constexpr const char* kBassModes[5] = {"Off", "Follow", "Fifth", "Walk", "Solo"};
    addEnumParam (parameters, kBassModeId, "Bass Mode", kBassModes, 5, stepToNorm (1, 4), true);
    {
        const char* bNames[12];
        for (int i = 0; i < 12; ++i) bNames[i] = BassSynth::presetName (i);
        addEnumParam (parameters, kBassPresetId, "Bass Sound", bNames, 12, 0.0, true);
    }
    static constexpr const char* kBassPats[8] = {
        "Sustain", "8th Pulse", "Syncopated", "Octave Pump",
        "Walking 4", "Dotted", "Stabs", "Acid 16th"
    };
    addEnumParam (parameters, kBassPatternId, "Bass Pattern", kBassPats, 8, 0.0, true);
    static constexpr const char* kBassOcts[3] = {"-2 Oct", "-1 Oct", "0 Oct"};
    addEnumParam (parameters, kBassOctaveId, "Bass Octave", kBassOcts, 3, 0.5, true);
    addPctParam (parameters, kBassGlideId, "Bass Glide", 0.15, true);
    addPctParam (parameters, kBassCutoffId, "Bass Cutoff", 0.48, true);
    addPctParam (parameters, kBassLevelId, "Bass Level", 0.62, true);

    // Looper
    static constexpr const char* kLoopStates[4] = {"Stop", "Play", "Rec", "Overdub"};
    addEnumParam (parameters, kLoopStateId, "Looper State", kLoopStates, 4, 0.0, false);
    static constexpr const char* kLoopLens[4] = {"1 Bar", "2 Bars", "4 Bars", "8 Bars"};
    addEnumParam (parameters, kLoopLengthId, "Loop Length", kLoopLens, 4, stepToNorm (1, 3), false);
    static constexpr const char* kLoopQs[3] = {"Off", "1/8", "1/16"};
    addEnumParam (parameters, kLoopQuantizeId, "Loop Quantize", kLoopQs, 3, 0.5, false);
    addToggleParam (parameters, kLoopUndoId, "Loop Undo", 0.0, false);
    addToggleParam (parameters, kLoopClearId, "Loop Clear", 0.0, false);
    addPctParam (parameters, kLoopLevelId, "Loop Level", 0.85, true);

    // Drum Machine
    addToggleParam (parameters, kDrumEnableId, "Drums On", 0.0, true);
    {
        const char* dNames[20];
        for (int i = 0; i < 20; ++i) dNames[i] = DrumSequencer::patternName (i);
        addEnumParam (parameters, kDrumPatternId, "Drum Pattern", dNames, 20, 0.0, true);
    }
    static constexpr const char* kDrumVars[3] = {"Var A", "Var B", "A + Fill"};
    addEnumParam (parameters, kDrumVariationId, "Drum Variation", kDrumVars, 3, 0.0, true);
    addPctParam (parameters, kDrumSwingId, "Drum Swing", 0.15, true);
    addPctParam (parameters, kDrumDriveId, "Drum Tape Sat", 0.25, true);
    addPctParam (parameters, kDrumReverbId, "Drum Room", 0.22, true);
    addPctParam (parameters, kDrumLevelId, "Drum Level", 0.65, true);
    addPctParam (parameters, kDrumSendEchoId, "Drum Echo Send", 0.10, true);

    // Golden Tape Echo & Reverb
    addToggleParam (parameters, kEchoEnableId, "Tape Echo On", 1.0, true);
    static constexpr const char* kEchoModes[4] = {"Studio Clean", "Warm RE-201", "Aged Cassette", "Dub Drift"};
    addEnumParam (parameters, kEchoModeId, "Tape Mode", kEchoModes, 4, stepToNorm (1, 3), true);
    {
        const char* hNames[11];
        for (int i = 0; i < 11; ++i) hNames[i] = TapeEcho::headComboName (i);
        addEnumParam (parameters, kEchoHeadModeId, "Tape Heads", hNames, 11, stepToNorm (4, 10), true);
    }
    addToggleParam (parameters, kEchoSyncId, "Echo Sync", 1.0, true);
    addPctParam (parameters, kEchoTimeId, "Echo Time", 0.4286, true);
    addPctParam (parameters, kEchoFeedbackId, "Echo Repeats", 0.44, true);
    addPctParam (parameters, kEchoSatId, "Tape Saturation", 0.35, true);
    addPctParam (parameters, kEchoWearId, "Tape Wear", 0.32, true);
    addPctParam (parameters, kEchoWowId, "Tape Wow", 0.24, true);
    addPctParam (parameters, kEchoFlutterId, "Tape Flutter", 0.18, true);
    addPctParam (parameters, kEchoSpreadId, "Echo Stereo", 0.65, true);
    addPctParam (parameters, kEchoHissId, "Tape Hiss", 0.08, true);
    addPctParam (parameters, kEchoMixId, "Echo Mix", 0.32, true);
    addToggleParam (parameters, kEchoLockId, "FX Lock", 0.0, false);

    addPctParam (parameters, kReverbMixId, "Reverb Mix", 0.28, true);
    addPctParam (parameters, kReverbDecayId, "Reverb Decay", 0.58, true);
    addPctParam (parameters, kReverbDampId, "Reverb Damp", 0.45, true);
}

//------------------------------------------------------------------------
Controller::~Controller ()
{
    detachAllViews ();
}

//------------------------------------------------------------------------
void Controller::detachAllViews () noexcept
{
    std::vector<GoldenOrchidView*> toDetach;
    {
        std::lock_guard<std::mutex> lock (viewsMutex_);
        toDetach.swap (activeViews_);
    }
#if defined(_WIN32)
    for (auto* v : toDetach)
    {
        if (v) v->detachController ();
    }
#else
    (void)toDetach;
#endif
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::initialize (Steinberg::FUnknown* context)
{
    const auto result = EditController::initialize (context);
    if (result != Steinberg::kResultOk) return result;
    registerAllParameters ();
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::terminate ()
{
    detachAllViews ();
    return EditController::terminate ();
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::setParamNormalized (Steinberg::Vst::ParamID tag,
                                                             Steinberg::Vst::ParamValue value)
{
    if (!std::isfinite (value)) return Steinberg::kInvalidArgument;
    return EditController::setParamNormalized (tag, std::clamp (value, 0.0, 1.0));
}

//------------------------------------------------------------------------
void Controller::setParamFromGui (Steinberg::Vst::ParamID tag, double normValue)
{
    if (!std::isfinite (normValue)) return;
    const double clamped = std::clamp (normValue, 0.0, 1.0);
    beginEdit (tag);
    setParamNormalized (tag, clamped);
    performEdit (tag, clamped);
    endEdit (tag);
}

//------------------------------------------------------------------------
void Controller::beginParamEdit (Steinberg::Vst::ParamID tag)
{
    beginEdit (tag);
}

//------------------------------------------------------------------------
void Controller::updateParamEdit (Steinberg::Vst::ParamID tag, double normValue)
{
    if (!std::isfinite (normValue)) return;
    const double clamped = std::clamp (normValue, 0.0, 1.0);
    setParamNormalized (tag, clamped);
    performEdit (tag, clamped);
}

//------------------------------------------------------------------------
void Controller::endParamEdit (Steinberg::Vst::ParamID tag)
{
    endEdit (tag);
}

//------------------------------------------------------------------------
void Controller::applyPresetFromGui (int presetIndex)
{
    if (applyingPreset_) return;
    struct Guard
    {
        bool& flag;
        explicit Guard (bool& f) : flag (f) { flag = true; }
        ~Guard () { flag = false; }
    } guard (applyingPreset_);

    const int idx = std::clamp (presetIndex, 0, getFactoryPresetCount () - 1);
    const auto& p = getFactoryPreset (idx);
    const bool perfLock = getParamNormalized (kPerfLockId) >= 0.5;
    const bool fxLock = getParamNormalized (kEchoLockId) >= 0.5;

    setParamFromGui (kPresetId, stepToNorm (idx, 23));
    setParamFromGui (kKeyRootId, stepToNorm (p.keyRoot, 11));
    setParamFromGui (kScaleId, stepToNorm (p.scale, 9));
    setParamFromGui (kVoiceSpreadId, stepToNorm (p.voiceSpread, 3));
    setParamFromGui (kVoicingDialId, p.voicingDial);

    if (!perfLock)
    {
        setParamFromGui (kPerfModeId, stepToNorm (p.perfMode, 5));
        setParamFromGui (kPerfRateId, stepToNorm (p.perfRate, 7));
        setParamFromGui (kPerfAmountId, p.perfAmount);
        setParamFromGui (kPerfPatternId, stepToNorm (p.perfPattern, 11));
    }

    setParamFromGui (kSynthEngineId, stepToNorm (p.engine, 3));
    setParamFromGui (kSynthCutoffId, p.cutoff);
    setParamFromGui (kSynthResoId, p.reso);
    setParamFromGui (kSynthAttackId, p.attack);
    setParamFromGui (kSynthDecayId, p.decay);
    setParamFromGui (kSynthSustainId, p.sustain);
    setParamFromGui (kSynthReleaseId, p.release);
    setParamFromGui (kSynthFilterEnvId, p.filterEnv);
    setParamFromGui (kSynthDetuneId, p.detune);
    setParamFromGui (kSynthDriveId, p.drive);
    setParamFromGui (kSynthChorusId, p.chorus);
    setParamFromGui (kSynthToneId, p.tone);

    setParamFromGui (kBassModeId, stepToNorm (p.bassMode, 4));
    setParamFromGui (kBassPresetId, stepToNorm (p.bassPreset, 11));
    setParamFromGui (kBassPatternId, stepToNorm (p.bassPattern, 7));
    setParamFromGui (kBassLevelId, p.bassLevel);

    setParamFromGui (kDrumEnableId, p.drumOn ? 1.0 : 0.0);
    setParamFromGui (kDrumPatternId, stepToNorm (p.drumPattern, 19));
    setParamFromGui (kDrumLevelId, p.drumLevel);

    if (!fxLock)
    {
        setParamFromGui (kEchoEnableId, p.echoOn ? 1.0 : 0.0);
        setParamFromGui (kEchoModeId, stepToNorm (p.echoMode, 3));
        setParamFromGui (kEchoHeadModeId, stepToNorm (p.echoHead, 10));
        setParamFromGui (kEchoTimeId, p.echoTime);
        setParamFromGui (kEchoFeedbackId, p.echoFb);
        setParamFromGui (kEchoSatId, p.echoSat);
        setParamFromGui (kEchoWearId, p.echoWear);
        setParamFromGui (kEchoWowId, p.echoWow);
        setParamFromGui (kEchoFlutterId, p.echoFlutter);
        setParamFromGui (kEchoMixId, p.echoMix);
        setParamFromGui (kReverbMixId, p.revMix);
        setParamFromGui (kReverbDecayId, p.revDecay);
    }
}

//------------------------------------------------------------------------
void Controller::sendGuiNote (int pitch, bool isOn)
{
    if (auto* msg = allocateMessage ())
    {
        msg->setMessageID ("GuiNote");
        if (auto* attrs = msg->getAttributes ())
        {
            attrs->setInt ("pitch", pitch);
            attrs->setInt ("isOn", isOn ? 1 : 0);
            sendMessage (msg);
        }
        msg->release ();
    }
}

//------------------------------------------------------------------------
void Controller::sendGuiPanic ()
{
    if (auto* msg = allocateMessage ())
    {
        msg->setMessageID ("GuiPanic");
        sendMessage (msg);
        msg->release ();
    }
}

//------------------------------------------------------------------------
void Controller::sendGuiLoopUndo ()
{
    if (auto* msg = allocateMessage ())
    {
        msg->setMessageID ("GuiLoopUndo");
        sendMessage (msg);
        msg->release ();
    }
}

//------------------------------------------------------------------------
void Controller::sendGuiLoopClear ()
{
    if (auto* msg = allocateMessage ())
    {
        msg->setMessageID ("GuiLoopClear");
        sendMessage (msg);
        msg->release ();
    }
}

//------------------------------------------------------------------------
void Controller::requestTelemetryFromProcessor ()
{
    if (auto* msg = allocateMessage ())
    {
        msg->setMessageID ("PollTelemetry");
        sendMessage (msg);
        msg->release ();
    }
}

//------------------------------------------------------------------------
void Controller::syncLoopStateFromTelemetry (uint8_t loopState)
{
    // Called only on the UI thread (from WM_TIMER) so EditController is never mutated off-thread.
    const int32_t st = static_cast<int32_t> (loopState & 3u);
    if (normToStep (getParamNormalized (kLoopStateId), 3) != st)
    {
        EditController::setParamNormalized (kLoopStateId, stepToNorm (st, 3));
    }
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::notify (Steinberg::Vst::IMessage* message)
{
    if (message && message->getMessageID () && std::strcmp (message->getMessageID (), "Telemetry") == 0)
    {
        if (auto* attrs = message->getAttributes ())
        {
            const void* ptr = nullptr;
            Steinberg::uint32 size = 0;
            if (attrs->getBinary ("data", ptr, size) == Steinberg::kResultOk &&
                ptr != nullptr && size == sizeof (UiTelemetry))
            {
                std::lock_guard<std::mutex> lock (telemetryMutex_);
                std::memcpy (&telemetry_, ptr, sizeof (UiTelemetry));
                telemetry_.chordName[sizeof (telemetry_.chordName) - 1] = '\0';
            }
        }
        return Steinberg::kResultOk;
    }
    return EditController::notify (message);
}

//------------------------------------------------------------------------
void Controller::copyTelemetry (UiTelemetry& out) const noexcept
{
    std::lock_guard<std::mutex> lock (telemetryMutex_);
    out = telemetry_;
}

//------------------------------------------------------------------------
void Controller::unregisterView (GoldenOrchidView* view) noexcept
{
    std::lock_guard<std::mutex> lock (viewsMutex_);
    activeViews_.erase (std::remove (activeViews_.begin (), activeViews_.end (), view), activeViews_.end ());
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API Controller::setComponentState (Steinberg::IBStream* state)
{
    if (state == nullptr) return Steinberg::kResultFalse;

    Steinberg::IBStreamer streamer (state, kLittleEndian);
    Steinberg::int32 version = 0;
    if (!streamer.readInt32 (version)) return Steinberg::kResultFalse;

    if (version == 1)
    {
        double savedGain = kDefaultGain;
        if (!streamer.readDouble (savedGain)) return Steinberg::kResultFalse;
        const double safe = std::isfinite (savedGain) ? std::clamp (savedGain, 0.0, 1.0) : kDefaultGain;
        setParamNormalized (kGainId, safe);
        return Steinberg::kResultOk;
    }

    if (version >= 2)
    {
        Steinberg::int32 count = 0;
        if (!streamer.readInt32 (count)) return Steinberg::kResultFalse;
        count = std::clamp (count, 0, 256);

        for (Steinberg::int32 i = 0; i < count; ++i)
        {
            Steinberg::int32 pidRaw = 0;
            double val = 0.0;
            if (!streamer.readInt32 (pidRaw) || !streamer.readDouble (val))
                return Steinberg::kResultFalse;
            const auto pid = static_cast<Steinberg::uint32> (pidRaw);
            if (pid == kLoopUndoId || pid == kLoopClearId || pid == kPanicId) continue;
            if (!std::isfinite (val)) continue;
            setParamNormalized (pid, std::clamp (val, 0.0, 1.0));
        }
    }

    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::IPlugView* PLUGIN_API Controller::createView (Steinberg::FIDString name)
{
#if defined(_WIN32)
    if (name && Steinberg::FIDStringsEqual (name, Steinberg::Vst::ViewType::kEditor))
    {
        auto* view = new GoldenOrchidView (this);
        std::lock_guard<std::mutex> lock (viewsMutex_);
        activeViews_.push_back (view);
        return view;
    }
#else
    (void)name;
#endif
    return nullptr;
}

} // namespace GoldenOrchid
