#pragma once

#include "dsp_utils.h"
#include <array>

namespace GoldenOrchid {

struct ReverbParams
{
    float mix {0.28f};
    float decay {0.58f};
    float damp {0.45f};
};

// Lush stereo modulated plate/spring reverb (Schroeder/Moorer topology, zero heap alloc).
class PlateReverb
{
public:
    PlateReverb () = default;

    void prepare (double sampleRate) noexcept;
    void reset () noexcept;
    void processBlock (float* ioL, float* ioR, int numSamples, const ReverbParams& params) noexcept;

private:
    static constexpr int kNumCombs = 4;
    static constexpr int kNumAllpass = 2;

    struct Comb
    {
        float buf[4096] {};
        int len {1200};
        int pos {0};
        float lp {0.0f};
    };

    struct Allpass
    {
        float buf[1024] {};
        int len {250};
        int pos {0};
    };

    float srF_ {44100.0f};
    std::array<Comb, kNumCombs> combL_ {};
    std::array<Comb, kNumCombs> combR_ {};
    std::array<Allpass, kNumAllpass> apL_ {};
    std::array<Allpass, kNumAllpass> apR_ {};
    dsp::OnePoleSmoother mixSm_ {};
};

} // namespace GoldenOrchid
