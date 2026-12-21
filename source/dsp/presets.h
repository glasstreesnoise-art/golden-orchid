#pragma once

#include "../goldenorchidparamids.h"
#include "../music/music_types.h"
#include <cstdint>

namespace GoldenOrchid {

struct FactoryPreset
{
    const char* name;
    const char* category;
    // Key/Harmony
    int keyRoot;
    int scale;
    int voiceSpread;
    float voicingDial;
    // Perf
    int perfMode;
    int perfRate;
    float perfAmount;
    int perfPattern;
    // Synth
    int engine;
    float cutoff, reso, attack, decay, sustain, release, filterEnv, detune, drive, chorus, tone;
    // Bass
    int bassMode, bassPreset, bassPattern;
    float bassLevel;
    // Drums
    int drumOn, drumPattern;
    float drumLevel;
    // Tape Echo & Reverb
    int echoOn, echoMode, echoHead;
    float echoTime, echoFb, echoSat, echoWear, echoWow, echoFlutter, echoMix;
    float revMix, revDecay;
};

const FactoryPreset& getFactoryPreset (int index) noexcept;
const char* getFactoryPresetName (int index) noexcept;
int getFactoryPresetCount () noexcept;

} // namespace GoldenOrchid
