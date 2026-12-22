#pragma once

#include "dsp/instrument_engine.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <array>
#include <atomic>
#include <mutex>

namespace GoldenOrchid {

class Processor final : public Steinberg::Vst::AudioEffect
{
public:
    Processor ();
    ~Processor () override = default;

    static Steinberg::FUnknown* createInstance (void* /*context*/)
    {
        return static_cast<Steinberg::Vst::IAudioProcessor*> (new Processor ());
    }

    Steinberg::tresult PLUGIN_API initialize (Steinberg::FUnknown* context) override;
    Steinberg::tresult PLUGIN_API terminate () override;
    Steinberg::tresult PLUGIN_API setActive (Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API setProcessing (Steinberg::TBool state) override;
    Steinberg::tresult PLUGIN_API canProcessSampleSize (Steinberg::int32 symbolicSampleSize) override;
    Steinberg::tresult PLUGIN_API setupProcessing (Steinberg::Vst::ProcessSetup& newSetup) override;
    Steinberg::tresult PLUGIN_API setBusArrangements (Steinberg::Vst::SpeakerArrangement* inputs,
                                                      Steinberg::int32 numIns,
                                                      Steinberg::Vst::SpeakerArrangement* outputs,
                                                      Steinberg::int32 numOuts) override;
    Steinberg::uint32 PLUGIN_API getTailSamples () override;
    Steinberg::tresult PLUGIN_API process (Steinberg::Vst::ProcessData& data) override;
    Steinberg::tresult PLUGIN_API setState (Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API getState (Steinberg::IBStream* state) override;
    Steinberg::tresult PLUGIN_API notify (Steinberg::Vst::IMessage* message) override;

private:
    static constexpr int kMaxParamId = 128;
    static constexpr int kScratchFrames = 2048;
    static constexpr uint32_t kGuiNoteQueueSize = 32; // power of 2

    void pushGuiNote (int32_t pitch, bool isOn) noexcept;
    void flushGuiActions () noexcept;
    void applyPendingStateLocked () noexcept;
    void applyPendingStateIfAny () noexcept;
    void syncShadowStateAfterProcess () noexcept;
    void clearPendingGuiActions () noexcept;
    void dispatchMidiEventsNoAudio (Steinberg::Vst::IEventList* events) noexcept;
    void renderAudioSlice (float* outL, float* outR, Steinberg::int32 numFrames,
                           Steinberg::Vst::IEventList* events, Steinberg::int32& eventCursor,
                           Steinberg::int32 blockOffset, double hostBpm, bool hostPlaying) noexcept;

    InstrumentEngine engine_ {};
    double sampleRate_ {44100.0};
    int maxBlockSize_ {1024};
    bool isPrepared_ {false};
    double lastHostBpm_ {110.0};
    std::atomic<bool> isInitialized_ {false};
    std::atomic<bool> isActive_ {false};
    std::atomic<bool> isProcessing_ {false};
    std::atomic<bool> replyingTelemetry_ {false};

    // Pre-allocated scratch buffers for kSample64 (double) and mono output conversion (zero alloc in process)
    std::array<float, kScratchFrames> scratchL_ {};
    std::array<float, kScratchFrames> scratchR_ {};

    // Lock-free SPSC queue for GUI mini-keyboard triggers (never drops rapid clicks or NoteOffs)
    std::array<std::atomic<uint16_t>, kGuiNoteQueueSize> guiNoteQueue_ {};
    std::atomic<uint32_t> guiNoteWrite_ {0};
    std::atomic<uint32_t> guiNoteRead_ {0};
    std::atomic<bool> pendingGuiPanic_ {false};
    std::atomic<bool> pendingGuiLoopUndo_ {false};
    std::atomic<bool> pendingGuiLoopClear_ {false};

    // Thread-safe state handoff between host/UI (setState/getState) and audio thread (process)
    std::mutex stateMutex_ {};
    std::array<std::atomic<double>, kMaxParamId> shadowParams_ {};
    std::array<double, kMaxParamId> pendingParams_ {};
    std::array<uint8_t, kMaxParamId> pendingParamMask_ {};
    int32_t pendingPresetIndex_ {-1};
    std::array<LoopChordEvent, kMaxLoopEvents> pendingLoopEvents_ {};
    int32_t pendingLoopCount_ {0};
    bool hasPendingLoop_ {false};
    std::atomic<uint32_t> pendingStateSeq_ {0};
    std::atomic<uint32_t> appliedStateSeq_ {0};

    std::array<LoopChordEvent, kMaxLoopEvents> shadowLoopEvents_ {};
    int32_t shadowLoopCount_ {0};
};

} // namespace GoldenOrchid
