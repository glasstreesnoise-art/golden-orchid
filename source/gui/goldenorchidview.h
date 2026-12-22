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
    Steinberg::tresult PLUGIN_API onSize (Steinberg::ViewRect* newSize) override;
    Steinberg::tresult PLUGIN_API getSize (Steinberg::ViewRect* size) override;
    Steinberg::tresult PLUGIN_API canResize () override;
    Steinberg::tresult PLUGIN_API checkSizeConstraint (Steinberg::ViewRect* newRect) override;

    // Called by Controller::terminate() / destructor to avoid dangling Controller*
    void detachController () noexcept;

private:
    static constexpr int kWidth = 1200;
    static constexpr int kHeight = 780;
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
        int extra;          // step value / key midi / tab index / preset index / knob style (1=compact, 2=deck)
        const char* label;
        bool isBlackKey {false};
    };

    static LRESULT CALLBACK wndProc (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handleMessage (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    bool initGraphics ();
    void releaseGraphics () noexcept;
    void rebuildControls ();
    void paint (HDC targetDc);
    void releasePressedKey () noexcept;
    void endActiveParamEdit () noexcept;

    // Drawing helpers
    void setColor (UINT32 rgb, float alpha = 1.0f);
    void fillRoundRect (const D2D1_RECT_F& r, float rad, UINT32 rgb, float alpha = 1.0f);
    void strokeRoundRect (const D2D1_RECT_F& r, float rad, UINT32 rgb, float width = 1.0f, float alpha = 1.0f);
    void drawText (const char* text, const D2D1_RECT_F& r, IDWriteTextFormat* fmt,
                   UINT32 rgb, float alpha = 1.0f,
                   DWRITE_TEXT_ALIGNMENT hAlign = DWRITE_TEXT_ALIGNMENT_CENTER);
    void drawWalnutCabinet ();
    void drawBrassScrew (float cx, float cy, float radius);
    void drawPanelCard (const D2D1_RECT_F& r, float rad, UINT32 strokeCol, float strokeAlpha = 1.0f, bool cornerTicks = false);
    void drawOledBezel (const D2D1_RECT_F& r, float rad, UINT32 strokeCol);
    void drawOrchidPetal (float cx, float cy, float scale, float angleRad,
                          float length, float width, float curveOffset,
                          UINT32 fillCol, UINT32 veinCol, UINT32 rimCol, float alpha = 1.0f);
    void drawGoldenOrchidEmblem (float cx, float cy, float scale, float glow, bool withMedallion);
    void drawKnob (const Control& c, double normVal, bool big);
    void drawTapeReel (float cx, float cy, float radius, float tapeFill, float angleRad, float glow);
    void drawSegmentedVu (float x, float y, float w, float barH, float peak);
    void drawSpringCoil (const D2D1_RECT_F& r, float amount);

    // Input helpers
    int hitTest (float x, float y) const;
    void onMouseDown (float x, float y);
    void onMouseMove (float x, float y, bool shiftHeld);
    void onMouseUp ();
    void onMouseDoubleClick (float x, float y);
    void onMouseWheel (float x, float y, int delta, bool shiftHeld);

    Controller* controller_ {nullptr};
    HWND hwnd_ {nullptr};
    HMODULE moduleHandle_ {nullptr};

    // Offscreen 32-bit DIB backbuffer + software Direct2D DC render target
    // Immune to DXGI swap-chain black windows in FL Studio 21, nested HWNDs, RDP, and multi-GPU laptops.
    HDC memDc_ {nullptr};
    HBITMAP dib_ {nullptr};
    HGDIOBJ oldBmp_ {nullptr};
    bool recreatingTarget_ {false};
    bool targetLost_ {false};

    ID2D1Factory* d2dFactory_ {nullptr};
    ID2D1DCRenderTarget* rt_ {nullptr};
    ID2D1SolidColorBrush* brush_ {nullptr};
    ID2D1LinearGradientBrush* gradWalnut_ {nullptr};
    ID2D1LinearGradientBrush* gradFaceplate_ {nullptr};
    ID2D1LinearGradientBrush* gradBrass_ {nullptr};
    ID2D1LinearGradientBrush* gradOledSheen_ {nullptr};
    ID2D1RadialGradientBrush* gradOrchidGlow_ {nullptr};
    IDWriteFactory* dwFactory_ {nullptr};
    IDWriteTextFormat* fmtTitle_ {nullptr};
    IDWriteTextFormat* fmtChord_ {nullptr};
    IDWriteTextFormat* fmtLabel_ {nullptr};
    IDWriteTextFormat* fmtSmall_ {nullptr};
    IDWriteTextFormat* fmtMicro_ {nullptr};
    IDWriteTextFormat* fmtValue_ {nullptr};
    IDWriteTextFormat* fmtValueSm_ {nullptr};
    IDWriteTextFormat* fmtBtn_ {nullptr};

    int activeTab_ {0}; // 0=Synth&Bass, 1=Looper&Drums, 2=Presets&MIDI (Tape Echo permanently visible)
    std::vector<Control> controls_;

    // Interaction state
    int dragIdx_ {-1};
    float dragStartY_ {0.0f};
    double dragStartVal_ {0.0};
    bool isEditingParam_ {false};
    uint32_t editingParamId_ {0};
    int pressedKey_ {-1};

    // Animation state
    float reelAngle_ {0.0f};
    UiTelemetry telemetry_ {};
};

} // namespace GoldenOrchid

#endif // _WIN32
