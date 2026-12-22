#pragma once

#if defined(_WIN32)

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "public.sdk/source/common/pluginview.h"
#include "music/music_types.h"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <vector>

namespace GoldenOrchid {

class Controller;

class GoldenOrchidView final : public Steinberg::CPluginView
{
public:
    explicit GoldenOrchidView (Controller* controller);
    ~GoldenOrchidView () override;

    // Steinberg::IPlugView
    Steinberg::tresult PLUGIN_API isPlatformTypeSupported (Steinberg::FIDString type) override;
    Steinberg::tresult PLUGIN_API attached (void* parent, Steinberg::FIDString type) override;
    Steinberg::tresult PLUGIN_API removed () override;
    Steinberg::tresult PLUGIN_API getSize (Steinberg::ViewRect* size) override;
    Steinberg::tresult PLUGIN_API canResize () override;
    Steinberg::tresult PLUGIN_API checkSizeConstraint (Steinberg::ViewRect* newRect) override;

    // Called by Controller::terminate() / destructor to avoid dangling Controller*
    void detachController () noexcept;

private:
    static constexpr int kWidth = 1120;
    static constexpr int kHeight = 680;
    static constexpr UINT_PTR kTimerId = 1001;

    enum class CtrlKind
    {
        Knob,
        BigDial,
        Toggle,
        ActionBtn,
        TabBtn,
        CycleBtn,
        ChordQualBtn,
        ExtToggleBtn,
        PianoKey,
        PresetCard
    };

    struct Control
    {
        CtrlKind kind;
        D2D1_RECT_F rect;
        uint32_t paramId;
        int extra;          // step value / key midi / tab index / preset index
        const char* label;
        bool isBlackKey {false};
    };

    static LRESULT CALLBACK wndProc (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage (UINT msg, WPARAM wp, LPARAM lp);

    bool initGraphics ();
    void releaseGraphics ();
    void rebuildControls ();
    void paint ();

    // Drawing helpers
    void setColor (UINT32 rgb, float alpha = 1.0f);
    void fillRoundRect (const D2D1_RECT_F& r, float rad, UINT32 rgb, float alpha = 1.0f);
    void strokeRoundRect (const D2D1_RECT_F& r, float rad, UINT32 rgb, float width = 1.0f, float alpha = 1.0f);
    void drawText (const char* text, const D2D1_RECT_F& r, IDWriteTextFormat* fmt,
                   UINT32 rgb, float alpha = 1.0f,
                   DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_CENTER);
    void drawKnob (const Control& c, double normVal, bool big);
    void drawTapeReel (float cx, float cy, float radius, float angleRad, float glow);

    // Input helpers
    int hitTest (float x, float y) const;
    void onMouseDown (float x, float y);
    void onMouseMove (float x, float y, bool shiftHeld);
    void onMouseUp ();
    void onMouseDoubleClick (float x, float y);
    void onMouseWheel (float x, float y, int delta, bool shiftHeld);

    Controller* controller_ {nullptr};
    HWND hwnd_ {nullptr};

    ID2D1Factory* d2dFactory_ {nullptr};
    ID2D1HwndRenderTarget* rt_ {nullptr};
    ID2D1SolidColorBrush* brush_ {nullptr};
    IDWriteFactory* dwFactory_ {nullptr};
    IDWriteTextFormat* fmtTitle_ {nullptr};
    IDWriteTextFormat* fmtChord_ {nullptr};
    IDWriteTextFormat* fmtLabel_ {nullptr};
    IDWriteTextFormat* fmtSmall_ {nullptr};
    IDWriteTextFormat* fmtValue_ {nullptr};
    IDWriteTextFormat* fmtBtn_ {nullptr};

    int activeTab_ {0}; // 0=Synth&Bass, 1=TapeEcho, 2=Loop&Drums, 3=Presets&MIDI
    std::vector<Control> controls_;

    // Interaction state
    int dragIdx_ {-1};
    float dragStartY_ {0.0f};
    double dragStartVal_ {0.0};
    int pressedKey_ {-1};

    // Animation state
    float reelAngle_ {0.0f};
    UiTelemetry telemetry_ {};
};

} // namespace GoldenOrchid

#endif // _WIN32
