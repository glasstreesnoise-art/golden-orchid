#if defined(_WIN32)

#include "goldenorchidview.h"
#include "goldenorchidcontroller.h"
#include "goldenorchidparamids.h"
#include "dsp/bass_synth.h"
#include "dsp/presets.h"
#include "dsp/tape_echo.h"
#include "music/drum_sequencer.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>

namespace GoldenOrchid {

namespace {

// Golden Orchid P2 Palette (Walnut + Champagne Brass + Ivory + Sage Green + Amber)
constexpr UINT32 kColWalnutVoid     = 0x1A110B;
constexpr UINT32 kColWalnutDark     = 0x2B1C12;
constexpr UINT32 kColWalnutMid      = 0x3D281A;
constexpr UINT32 kColWalnutLight    = 0x563925;
constexpr UINT32 kColWalnutGrain    = 0x21140C;

constexpr UINT32 kColDeckBg         = 0x201A15;
constexpr UINT32 kColDeckRecess     = 0x16120E;
constexpr UINT32 kColTapeWell       = 0x100D0A;
constexpr UINT32 kColOledGlass      = 0x0E120F;

constexpr UINT32 kColBrassBright    = 0xF0D79E;
constexpr UINT32 kColBrassMid       = 0xCFA868;
constexpr UINT32 kColBrassWarm      = 0xA88246;
constexpr UINT32 kColBrassDim       = 0x6D5430;

constexpr UINT32 kColIvoryBright    = 0xF7EFE0;
constexpr UINT32 kColIvory          = 0xECE0C8;
constexpr UINT32 kColIvoryShade     = 0xB3A080;

constexpr UINT32 kColSageBright     = 0xA8C5A0;
constexpr UINT32 kColSageMid        = 0x7A9B76;
constexpr UINT32 kColSageDeep       = 0x486246;
constexpr UINT32 kColSageDarkText   = 0x141F13;

constexpr UINT32 kColAmberGlow      = 0xFFD080;
constexpr UINT32 kColAmber          = 0xF0A642;
constexpr UINT32 kColAmberDeep      = 0xB86D22;

constexpr UINT32 kColCoral          = 0xD96552;
constexpr UINT32 kColEbony          = 0x1F1A16;
constexpr UINT32 kColKnobBody       = 0x2B221B;
constexpr UINT32 kColBtnBg          = 0x27201A;
constexpr UINT32 kColTextLight      = 0xF4EBDC;
constexpr UINT32 kColTextMuted      = 0xA89A84;
constexpr UINT32 kColTextDark       = 0x1B140E;

// Active playback heads per TapeEcho::headComboName index (0..10), mirroring DSP definitions (read-only UI metadata).
constexpr bool kHeadActive[11][3] = {
    {true,  false, false}, // 0: H1 Short
    {false, true,  false}, // 1: H2 Medium
    {false, false, true},  // 2: H3 Long
    {true,  true,  false}, // 3: H1+H2 Slap
    {true,  true,  true},  // 4: H1+H2+H3 Lush
    {true,  false, true},  // 5: H1+H3 Wide
    {false, true,  true},  // 6: H2+H3 Swell
    {true,  true,  true},  // 7: Dotted Triple
    {true,  true,  true},  // 8: Golden Ratio
    {true,  true,  true},  // 9: Triplet Cascade
    {true,  true,  true},  // 10: Dub Cloud
};

constexpr float kTwoPiF = 6.283185307f;

HMODULE getPluginModule () noexcept
{
    HMODULE hm = nullptr;
    GetModuleHandleExW (
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR> (&getPluginModule),
        &hm);
    return hm;
}

std::wstring buildWindowClassName (HMODULE hm)
{
    wchar_t buf[96] {};
    std::swprintf (buf, sizeof (buf) / sizeof (buf[0]), L"GoldenOrchidVST3View_%p", static_cast<void*> (hm));
    return std::wstring (buf);
}

struct WindowClassGuard
{
    std::mutex mutex {};
    HMODULE hm {nullptr};
    std::wstring name {};
    bool registered {false};

    ~WindowClassGuard () noexcept
    {
        if (registered && hm && !name.empty ())
        {
            UnregisterClassW (name.c_str (), hm);
        }
    }
};

WindowClassGuard gWindowClassGuard {};

double safeParamNorm (double v) noexcept
{
    return std::isfinite (v) ? std::clamp (v, 0.0, 1.0) : 0.0;
}

std::wstring utf8ToWide (const char* s)
{
    if (!s || !*s) return L"";
    const int len = MultiByteToWideChar (CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return L"";
    std::wstring out (static_cast<size_t> (len - 1), L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s, -1, out.data (), len);
    return out;
}

double getDefaultNorm (uint32_t paramId)
{
    for (const auto& sp : kParamSpecs)
        if (sp.id == paramId) return sp.defaultNorm;
    return 0.5;
}

const char* formatParamValue (uint32_t paramId, double norm, char* buf, int size, bool echoSync = true)
{
    switch (paramId)
    {
        case kBpmId:
            std::snprintf (buf, static_cast<size_t> (size), "%.0f BPM", 40.0 + norm * 180.0);
            return buf;
        case kKeyRootId:
            return noteName (normToStep (norm, 11));
        case kScaleId:
            return scaleName (normToStep (norm, 9));
        case kVoiceSpreadId:
        {
            static constexpr const char* s[4] = {"CLOSED", "OPEN", "WIDE", "DROP-2"};
            return s[normToStep (norm, 3)];
        }
        case kPlayTierId:
        {
            static constexpr const char* s[4] = {"SIMPLE", "ADV", "FREE", "DIRECT"};
            return s[normToStep (norm, 3)];
        }
        case kOctaveShiftId:
            std::snprintf (buf, static_cast<size_t> (size), "OCT %+d", normToStep (norm, 4) - 2);
            return buf;
        case kMidiVelCurveId:
        {
            static constexpr const char* s[4] = {"SOFT", "LINEAR", "HARD", "FIXED"};
            return s[normToStep (norm, 3)];
        }
        case kPerfModeId:
            return perfModeName (normToStep (norm, 5));
        case kPerfRateId:
        {
            static constexpr const char* s[8] = {"1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
            return s[normToStep (norm, 7)];
        }
        case kPerfDirectionId:
        {
            static constexpr const char* s[4] = {"UP", "DOWN", "UP/DN", "RND"};
            return s[normToStep (norm, 3)];
        }
        case kPerfPatternId:
        {
            static constexpr const char* s[12] = {
                "NEO-SL", "QTR", "DRM 8", "LO-FI", "INDIE", "HOUSE",
                "BOSSA", "DOT 8", "HALF", "DRV 16", "BALLAD", "PSYCH"
            };
            return s[normToStep (norm, 11)];
        }
        case kSynthEngineId:
            return synthEngineName (normToStep (norm, 3));
        case kSynthCutoffId:
        {
            const float hz = 90.0f * std::pow (13500.0f / 90.0f, static_cast<float> (std::clamp (norm, 0.0, 1.0)));
            if (hz >= 1000.0f) std::snprintf (buf, static_cast<size_t> (size), "%.1fkHz", hz * 0.001f);
            else               std::snprintf (buf, static_cast<size_t> (size), "%.0fHz", hz);
            return buf;
        }
        case kBassModeId:
            return bassModeName (normToStep (norm, 4));
        case kBassPresetId:
            return BassSynth::presetName (normToStep (norm, 11));
        case kBassPatternId:
        {
            static constexpr const char* s[8] = {"SUST", "8TH", "SYNC", "OCT", "WALK", "DOT", "STAB", "ACID"};
            return s[normToStep (norm, 7)];
        }
        case kBassOctaveId:
            std::snprintf (buf, static_cast<size_t> (size), "%d OCT", normToStep (norm, 2) - 2);
            return buf;
        case kBassCutoffId:
        {
            const float hz = 55.0f * std::pow (5200.0f / 55.0f, static_cast<float> (std::clamp (norm, 0.0, 1.0)));
            if (hz >= 1000.0f) std::snprintf (buf, static_cast<size_t> (size), "%.1fkHz", hz * 0.001f);
            else               std::snprintf (buf, static_cast<size_t> (size), "%.0fHz", hz);
            return buf;
        }
        case kLoopLengthId:
        {
            static constexpr const char* s[4] = {"1 BAR", "2 BARS", "4 BARS", "8 BARS"};
            return s[normToStep (norm, 3)];
        }
        case kLoopQuantizeId:
        {
            static constexpr const char* s[3] = {"OFF", "1/8", "1/16"};
            return s[normToStep (norm, 2)];
        }
        case kDrumPatternId:
            return DrumSequencer::patternName (normToStep (norm, 19));
        case kDrumVariationId:
        {
            static constexpr const char* s[3] = {"VAR A", "VAR B", "A+FILL"};
            return s[normToStep (norm, 2)];
        }
        case kEchoModeId:
            return tapeModeName (normToStep (norm, 3));
        case kEchoHeadModeId:
            return TapeEcho::headComboName (normToStep (norm, 10));
        case kEchoTimeId:
            if (echoSync)
            {
                static constexpr const char* s[8] = {"1/32", "1/16", "1/12", "1/8", "1/8D", "1/4", "1/4D", "1/2"};
                const int idx = std::clamp (static_cast<int> (std::clamp (norm, 0.0, 1.0) * 7.99), 0, 7);
                return s[idx];
            }
            else
            {
                const float ms = 45.0f * std::pow (1250.0f / 45.0f, static_cast<float> (std::clamp (norm, 0.0, 1.0)));
                std::snprintf (buf, static_cast<size_t> (size), "%.0fms", ms);
                return buf;
            }
        default:
            std::snprintf (buf, static_cast<size_t> (size), "%d%%", static_cast<int> (norm * 100.0 + 0.5));
            return buf;
    }
}

template <class T>
void safeReleaseT (T*& p)
{
    if (p) { p->Release (); p = nullptr; }
}

bool pointInRect (float x, float y, const D2D1_RECT_F& r)
{
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

} // namespace

//------------------------------------------------------------------------
GoldenOrchidView::GoldenOrchidView (Controller* controller)
    : CPluginView (nullptr), controller_ (controller)
{
    Steinberg::ViewRect r (0, 0, kWidth, kHeight);
    setRect (r);
}

//------------------------------------------------------------------------
GoldenOrchidView::~GoldenOrchidView ()
{
    removed ();
    if (controller_)
    {
        controller_->unregisterView (this);
        controller_ = nullptr;
    }
    releaseGraphics ();
}

//------------------------------------------------------------------------
void GoldenOrchidView::endActiveParamEdit () noexcept
{
    if (isEditingParam_)
    {
        const uint32_t pid = editingParamId_;
        isEditingParam_ = false;
        if (controller_) controller_->endParamEdit (pid);
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::detachController () noexcept
{
    endActiveParamEdit ();
    controller_ = nullptr;
    dragIdx_ = -1;
    pressedKey_ = -1;
    if (hwnd_ && IsWindow (hwnd_))
    {
        KillTimer (hwnd_, kTimerId);
        if (GetCapture () == hwnd_) ReleaseCapture ();
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::releasePressedKey () noexcept
{
    if (pressedKey_ >= 0)
    {
        const int key = pressedKey_;
        pressedKey_ = -1;
        if (controller_) controller_->sendGuiNote (key, false);
    }
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::isPlatformTypeSupported (Steinberg::FIDString type)
{
    if (type && std::strcmp (type, Steinberg::kPlatformTypeHWND) == 0)
        return Steinberg::kResultTrue;
    return Steinberg::kResultFalse;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::getSize (Steinberg::ViewRect* size)
{
    if (!size) return Steinberg::kResultFalse;
    size->left = 0;
    size->top = 0;
    size->right = kWidth;
    size->bottom = kHeight;
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::onSize (Steinberg::ViewRect* newSize)
{
    if (!newSize) return Steinberg::kResultFalse;
    const int rawW = static_cast<int> (newSize->right - newSize->left);
    const int rawH = static_cast<int> (newSize->bottom - newSize->top);
    const int w = (rawW > 0) ? rawW : kWidth;
    const int h = (rawH > 0) ? rawH : kHeight;
    Steinberg::ViewRect fixed (newSize->left, newSize->top, newSize->left + kWidth, newSize->top + kHeight);
    setRect (fixed);
    if (hwnd_ && IsWindow (hwnd_))
    {
        SetWindowPos (hwnd_, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect (hwnd_, nullptr, FALSE);
    }
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::canResize ()
{
    return Steinberg::kResultFalse;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::checkSizeConstraint (Steinberg::ViewRect* newRect)
{
    if (!newRect) return Steinberg::kResultFalse;
    newRect->right = newRect->left + kWidth;
    newRect->bottom = newRect->top + kHeight;
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::attached (void* parent, Steinberg::FIDString type)
{
    if (!parent || isPlatformTypeSupported (type) != Steinberg::kResultTrue)
        return Steinberg::kResultFalse;

    // Clean up any previous attachment defensively before re-attaching (reopen stability)
    if (hwnd_) removed ();

    HWND parentHwnd = static_cast<HWND> (parent);
    if (!IsWindow (parentHwnd)) return Steinberg::kResultFalse;

    moduleHandle_ = getPluginModule ();
    if (!moduleHandle_) moduleHandle_ = GetModuleHandleW (nullptr);
    const std::wstring clsName = buildWindowClassName (moduleHandle_);

    {
        std::lock_guard<std::mutex> lock (gWindowClassGuard.mutex);
        WNDCLASSEXW wc {};
        wc.cbSize = sizeof (WNDCLASSEXW);
        if (!GetClassInfoExW (moduleHandle_, clsName.c_str (), &wc))
        {
            wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
            wc.lpfnWndProc = wndProc;
            wc.hInstance = moduleHandle_;
            wc.hCursor = LoadCursorW (nullptr, IDC_ARROW);
            wc.hbrBackground = nullptr;
            wc.lpszClassName = clsName.c_str ();
            if (RegisterClassExW (&wc))
            {
                gWindowClassGuard.hm = moduleHandle_;
                gWindowClassGuard.name = clsName;
                gWindowClassGuard.registered = true;
            }
            else if (GetLastError () != ERROR_CLASS_ALREADY_EXISTS)
            {
                return Steinberg::kResultFalse;
            }
        }
    }

    // Create hidden first so WS_VISIBLE never triggers WM_PAINT before graphics/controls are ready
    hwnd_ = CreateWindowExW (
        0, clsName.c_str (), L"Golden Orchid",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, kWidth, kHeight,
        parentHwnd, nullptr, moduleHandle_, this);

    if (!hwnd_) return Steinberg::kResultFalse;

    if (!initGraphics ())
    {
        SetWindowLongPtrW (hwnd_, GWLP_USERDATA, 0);
        DestroyWindow (hwnd_);
        hwnd_ = nullptr;
        return Steinberg::kResultFalse;
    }

    rebuildControls ();
    CPluginView::attached (parent, type);

    // Pre-render first valid frame into DIB backbuffer before showing the child HWND (prevents black flash)
    if (memDc_) paint (nullptr);
    if (controller_) controller_->requestTelemetryFromProcessor ();

    ShowWindow (hwnd_, SW_SHOWNOACTIVATE);
    InvalidateRect (hwnd_, nullptr, FALSE);
    UpdateWindow (hwnd_);
    SetTimer (hwnd_, kTimerId, 33, nullptr); // ~30 FPS smooth UI telemetry & tape reels
    return Steinberg::kResultOk;
}

//------------------------------------------------------------------------
Steinberg::tresult PLUGIN_API GoldenOrchidView::removed ()
{
    dragIdx_ = -1;
    endActiveParamEdit ();
    HWND oldHwnd = hwnd_;
    hwnd_ = nullptr;

    if (oldHwnd && IsWindow (oldHwnd))
    {
        KillTimer (oldHwnd, kTimerId);
        if (GetCapture () == oldHwnd) ReleaseCapture ();
        releasePressedKey ();
        SetWindowLongPtrW (oldHwnd, GWLP_USERDATA, 0);
        DestroyWindow (oldHwnd);
    }
    else
    {
        releasePressedKey ();
    }

    releaseGraphics ();
    return CPluginView::removed ();
}

//------------------------------------------------------------------------
bool GoldenOrchidView::initGraphics ()
{
    releaseGraphics ();
    if (!hwnd_) return false;

    // Create offscreen 32-bit top-down DIB section + memory DC
    HDC screenDc = GetDC (hwnd_);
    memDc_ = CreateCompatibleDC (screenDc);
    if (screenDc) ReleaseDC (hwnd_, screenDc);
    if (!memDc_)
    {
        releaseGraphics ();
        return false;
    }

    BITMAPINFO bmi {};
    bmi.bmiHeader.biSize = sizeof (BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kWidth;
    bmi.bmiHeader.biHeight = -kHeight; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    dib_ = CreateDIBSection (memDc_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib_ || !bits)
    {
        releaseGraphics ();
        return false;
    }
    std::memset (bits, 0, static_cast<size_t> (kWidth) * static_cast<size_t> (kHeight) * 4u);
    oldBmp_ = SelectObject (memDc_, dib_);

    if (FAILED (D2D1CreateFactory (D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_)) || !d2dFactory_)
    {
        releaseGraphics ();
        return false;
    }

    // Software DCRenderTarget avoids DXGI swap-chain black windows inside FL Studio 21 / nested HWNDs / RDP.
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties (
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat (DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f, 96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT);

    if (FAILED (d2dFactory_->CreateDCRenderTarget (&rtProps, &rt_)) || !rt_)
    {
        releaseGraphics ();
        return false;
    }

    RECT rc {0, 0, kWidth, kHeight};
    if (FAILED (rt_->BindDC (memDc_, &rc)))
    {
        releaseGraphics ();
        return false;
    }

    if (FAILED (rt_->CreateSolidColorBrush (D2D1::ColorF (kColBrassBright), &brush_)) || !brush_)
    {
        releaseGraphics ();
        return false;
    }

    auto mkLinearGrad = [&] (const D2D1_GRADIENT_STOP* stops, UINT32 count,
                             D2D1_POINT_2F p0, D2D1_POINT_2F p1,
                             ID2D1LinearGradientBrush** out) -> bool {
        ID2D1GradientStopCollection* coll = nullptr;
        if (FAILED (rt_->CreateGradientStopCollection (stops, count, D2D1_GAMMA_2_2,
                                                       D2D1_EXTEND_MODE_CLAMP, &coll)) || !coll)
            return false;
        const HRESULT hr = rt_->CreateLinearGradientBrush (
            D2D1::LinearGradientBrushProperties (p0, p1), coll, out);
        safeReleaseT (coll);
        return SUCCEEDED (hr) && (*out);
    };

    const D2D1_GRADIENT_STOP walnutStops[3] = {
        D2D1::GradientStop (0.0f, D2D1::ColorF (kColWalnutLight)),
        D2D1::GradientStop (0.45f, D2D1::ColorF (kColWalnutMid)),
        D2D1::GradientStop (1.0f, D2D1::ColorF (kColWalnutDark)),
    };
    const D2D1_GRADIENT_STOP faceplateStops[3] = {
        D2D1::GradientStop (0.0f, D2D1::ColorF (0x261E18)),
        D2D1::GradientStop (0.5f, D2D1::ColorF (kColDeckBg)),
        D2D1::GradientStop (1.0f, D2D1::ColorF (0x17120E)),
    };
    const D2D1_GRADIENT_STOP brassStops[3] = {
        D2D1::GradientStop (0.0f, D2D1::ColorF (kColBrassBright)),
        D2D1::GradientStop (0.5f, D2D1::ColorF (kColBrassMid)),
        D2D1::GradientStop (1.0f, D2D1::ColorF (kColBrassWarm)),
    };
    const D2D1_GRADIENT_STOP sheenStops[2] = {
        D2D1::GradientStop (0.0f, D2D1::ColorF (kColIvoryBright, 0.06f)),
        D2D1::GradientStop (1.0f, D2D1::ColorF (kColIvoryBright, 0.0f)),
    };

    if (!mkLinearGrad (walnutStops, 3, D2D1::Point2F (0.0f, 0.0f), D2D1::Point2F (0.0f, static_cast<float> (kHeight)), &gradWalnut_) ||
        !mkLinearGrad (faceplateStops, 3, D2D1::Point2F (0.0f, 14.0f), D2D1::Point2F (0.0f, static_cast<float> (kHeight - 14)), &gradFaceplate_) ||
        !mkLinearGrad (brassStops, 3, D2D1::Point2F (0.0f, 0.0f), D2D1::Point2F (0.0f, 100.0f), &gradBrass_) ||
        !mkLinearGrad (sheenStops, 2, D2D1::Point2F (0.0f, 0.0f), D2D1::Point2F (0.0f, 60.0f), &gradOledSheen_))
    {
        releaseGraphics ();
        return false;
    }

    {
        const D2D1_GRADIENT_STOP glowStops[3] = {
            D2D1::GradientStop (0.0f, D2D1::ColorF (kColAmberGlow, 0.40f)),
            D2D1::GradientStop (0.52f, D2D1::ColorF (kColBrassMid, 0.14f)),
            D2D1::GradientStop (1.0f, D2D1::ColorF (kColAmberDeep, 0.0f)),
        };
        ID2D1GradientStopCollection* glowColl = nullptr;
        if (FAILED (rt_->CreateGradientStopCollection (glowStops, 3, D2D1_GAMMA_2_2,
                                                       D2D1_EXTEND_MODE_CLAMP, &glowColl)) || !glowColl)
        {
            releaseGraphics ();
            return false;
        }
        const HRESULT hrGlow = rt_->CreateRadialGradientBrush (
            D2D1::RadialGradientBrushProperties (D2D1::Point2F (600.0f, 148.0f), D2D1::Point2F (0.0f, 0.0f), 62.0f, 62.0f),
            glowColl, &gradOrchidGlow_);
        safeReleaseT (glowColl);
        if (FAILED (hrGlow) || !gradOrchidGlow_)
        {
            releaseGraphics ();
            return false;
        }
    }

    if (FAILED (DWriteCreateFactory (DWRITE_FACTORY_TYPE_SHARED, __uuidof (IDWriteFactory),
                                     reinterpret_cast<IUnknown**> (&dwFactory_))) || !dwFactory_)
    {
        releaseGraphics ();
        return false;
    }

    auto mkFmt = [&] (const wchar_t* face, float szPt, DWRITE_FONT_WEIGHT wt,
                      bool noWrap, IDWriteTextFormat** out) -> bool {
        if (FAILED (dwFactory_->CreateTextFormat (face, nullptr, wt, DWRITE_FONT_STYLE_NORMAL,
                                                 DWRITE_FONT_STRETCH_NORMAL, szPt, L"en-US", out)) || !(*out))
            return false;
        (*out)->SetParagraphAlignment (DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        (*out)->SetTextAlignment (DWRITE_TEXT_ALIGNMENT_CENTER);
        if (noWrap) (*out)->SetWordWrapping (DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };

    if (!mkFmt (L"Segoe UI", 20.0f, DWRITE_FONT_WEIGHT_BOLD,      true, &fmtTitle_) ||
        !mkFmt (L"Consolas", 28.0f, DWRITE_FONT_WEIGHT_BOLD,      true, &fmtChord_) ||
        !mkFmt (L"Segoe UI", 10.8f, DWRITE_FONT_WEIGHT_SEMI_BOLD, true, &fmtLabel_) ||
        !mkFmt (L"Segoe UI",  9.8f, DWRITE_FONT_WEIGHT_NORMAL,    true, &fmtSmall_) ||
        !mkFmt (L"Segoe UI",  8.6f, DWRITE_FONT_WEIGHT_SEMI_BOLD, true, &fmtMicro_) ||
        !mkFmt (L"Consolas", 10.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, true, &fmtValue_) ||
        !mkFmt (L"Consolas",  9.2f, DWRITE_FONT_WEIGHT_SEMI_BOLD, true, &fmtValueSm_) ||
        !mkFmt (L"Segoe UI", 10.5f, DWRITE_FONT_WEIGHT_BOLD,      true, &fmtBtn_))
    {
        releaseGraphics ();
        return false;
    }

    targetLost_ = false;
    return true;
}

//------------------------------------------------------------------------
void GoldenOrchidView::releaseGraphics () noexcept
{
    safeReleaseT (fmtBtn_);
    safeReleaseT (fmtValueSm_);
    safeReleaseT (fmtValue_);
    safeReleaseT (fmtMicro_);
    safeReleaseT (fmtSmall_);
    safeReleaseT (fmtLabel_);
    safeReleaseT (fmtChord_);
    safeReleaseT (fmtTitle_);
    safeReleaseT (dwFactory_);
    safeReleaseT (gradOrchidGlow_);
    safeReleaseT (gradOledSheen_);
    safeReleaseT (gradBrass_);
    safeReleaseT (gradFaceplate_);
    safeReleaseT (gradWalnut_);
    safeReleaseT (brush_);
    safeReleaseT (rt_);
    safeReleaseT (d2dFactory_);

    if (memDc_)
    {
        if (oldBmp_ && oldBmp_ != HGDI_ERROR)
        {
            SelectObject (memDc_, oldBmp_);
        }
        oldBmp_ = nullptr;
        DeleteDC (memDc_);
        memDc_ = nullptr;
    }
    if (dib_)
    {
        DeleteObject (dib_);
        dib_ = nullptr;
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::rebuildControls ()
{
    controls_.clear ();
    auto rc = [] (float x, float y, float w, float h) -> D2D1_RECT_F {
        return D2D1::RectF (x, y, x + w, y + h);
    };

    // --- TOP HEADER BAR (y: 22..70) ---
    controls_.push_back ({CtrlKind::ActionBtn, rc (318, 30, 30, 32), kPresetId, -1, "<"});
    controls_.push_back ({CtrlKind::ActionBtn, rc (544, 30, 30, 32), kPresetId, +1, ">"});
    controls_.push_back ({CtrlKind::Knob,      rc (590, 24, 92, 44), kBpmId, 1, "TEMPO"});
    controls_.push_back ({CtrlKind::Toggle,    rc (690, 30, 58, 32), kHostSyncId, 0, "SYNC"});
    controls_.push_back ({CtrlKind::ActionBtn, rc (756, 30, 62, 32), kPanicId, 0, "PANIC"});
    controls_.push_back ({CtrlKind::Knob,      rc (830, 24, 92, 44), kGainId, 1, "MASTER"});

    // --- HERO PERFORMANCE BAY (y: 80..314) ---
    // Left: Chord Matrix (x: 24..304)
    controls_.push_back ({CtrlKind::Toggle,       rc (34,  108, 56, 26),  kKeyModeId, 0, "KEY"});
    controls_.push_back ({CtrlKind::CycleBtn,     rc (96,  108, 58, 26),  kKeyRootId, 11, "ROOT"});
    controls_.push_back ({CtrlKind::CycleBtn,     rc (160, 108, 134, 26), kScaleId, 9, "SCALE"});

    // Chord Quality row
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (34,  142, 54, 30), kChordQualityId, 0, "AUTO"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (94,  142, 45, 30), kChordQualityId, 1, "DIM"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (145, 142, 45, 30), kChordQualityId, 2, "MIN"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (196, 142, 45, 30), kChordQualityId, 3, "MAJ"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (247, 142, 47, 30), kChordQualityId, 4, "SUS"});

    // Extensions row (sage accents when active)
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (34,  180, 60, 30), kExt6Id, 0, "6TH"});
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (100, 180, 60, 30), kExt7Id, 0, "m7"});
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (166, 180, 60, 30), kExtMaj7Id, 0, "M7"});
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (232, 180, 62, 30), kExt9Id, 0, "9TH"});

    controls_.push_back ({CtrlKind::ChordQualBtn, rc (34,  218, 60, 28),  kChordQualityId, 5, "AUG"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (100, 218, 60, 28),  kChordQualityId, 6, "5TH"});
    controls_.push_back ({CtrlKind::CycleBtn,     rc (166, 218, 128, 28), kVoiceSpreadId, 3, "SPREAD"});

    controls_.push_back ({CtrlKind::CycleBtn,     rc (34,  254, 126, 28), kPlayTierId, 3, "TIER"});
    controls_.push_back ({CtrlKind::Toggle,       rc (166, 254, 128, 28), kLatchId, 0, "LATCH HOLD"});

    // Center: Clickable 1-octave Ivory/Ebony Mini-Keyboard centered around cx=600 (y: 216..306)
    static constexpr int kWhiteMidis[7] = {60, 62, 64, 65, 67, 69, 71};
    static constexpr const char* kWhiteLabels[7] = {"C", "D", "E", "F", "G", "A", "B"};
    const float kbX = 356.5f;
    const float kbY = 216.0f;
    const float kw = 70.0f;
    const float kh = 90.0f;
    for (int i = 0; i < 7; ++i)
    {
        controls_.push_back ({CtrlKind::PianoKey, rc (kbX + i * kw, kbY, kw - 3.0f, kh), 0, kWhiteMidis[i], kWhiteLabels[i], false});
    }
    struct BkDef { float off; int midi; const char* lbl; };
    static constexpr BkDef kBlacks[5] = {
        {0.67f, 61, "C#"}, {1.67f, 63, "Eb"}, {3.67f, 66, "F#"}, {4.67f, 68, "Ab"}, {5.67f, 70, "Bb"}
    };
    for (const auto& bk : kBlacks)
    {
        controls_.push_back ({CtrlKind::PianoKey, rc (kbX + bk.off * kw, kbY, 42.0f, 54.0f), 0, bk.midi, bk.lbl, true});
    }

    // Right: Signature Giant Voicing Dial + Performance Mode controls (x: 896..1176)
    controls_.push_back ({CtrlKind::BigDial,  rc (906,  108, 108, 114), kVoicingDialId, 0, "VOICING DIAL"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (1022, 108, 144, 26),  kPerfModeId, 5, "PERF MODE"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (1022, 140, 69,  25),  kPerfRateId, 7, "RATE"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (1097, 140, 69,  25),  kPerfDirectionId, 3, "DIR"});
    controls_.push_back ({CtrlKind::Knob,     rc (1022, 172, 69,  66),  kPerfAmountId, 2, "AMOUNT"});
    controls_.push_back ({CtrlKind::Knob,     rc (1097, 172, 69,  66),  kPerfSwingId, 2, "SWING"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (906,  224, 108, 25),  kPerfPatternId, 11, "PATTERN"});
    controls_.push_back ({CtrlKind::Toggle,   rc (906,  254, 108, 25),  kPerfOctavesId, 0, "2 OCTAVE"});
    controls_.push_back ({CtrlKind::Toggle,   rc (1022, 254, 144, 25),  kPerfLockId, 0, "PERF LOCK"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (906,  284, 260, 24),  kOctaveShiftId, 4, "OCTAVE SHIFT"});

    // --- PERMANENT GOLDEN TAPE ECHO & REVERB DECK (y: 324..490, always visible!) ---
    controls_.push_back ({CtrlKind::Toggle,   rc (36,  354, 72,  28), kEchoEnableId, 0, "ECHO ON"});
    controls_.push_back ({CtrlKind::Toggle,   rc (114, 354, 54,  28), kEchoSyncId, 0, "SYNC"});
    controls_.push_back ({CtrlKind::Toggle,   rc (174, 354, 62,  28), kEchoLockId, 0, "FX LOCK"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (36,  390, 200, 28), kEchoModeId, 3, "TAPE MODE"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (36,  426, 200, 28), kEchoHeadModeId, 10, "HEAD COMBO"});

    // Echo knobs row 1 (y: 338..404, deck style extra=2)
    controls_.push_back ({CtrlKind::Knob, rc (530, 338, 78, 66), kEchoTimeId,     2, "TIME"});
    controls_.push_back ({CtrlKind::Knob, rc (616, 338, 78, 66), kEchoFeedbackId, 2, "REPEATS"});
    controls_.push_back ({CtrlKind::Knob, rc (702, 338, 78, 66), kEchoSatId,      2, "SATURATE"});
    controls_.push_back ({CtrlKind::Knob, rc (788, 338, 78, 66), kEchoWearId,     2, "WEAR"});
    controls_.push_back ({CtrlKind::Knob, rc (874, 338, 78, 66), kEchoMixId,      2, "ECHO MIX"});

    // Echo knobs row 2 (y: 412..478, slot 5 is live echo level telemetry meter)
    controls_.push_back ({CtrlKind::Knob, rc (530, 412, 78, 66), kEchoWowId,      2, "WOW"});
    controls_.push_back ({CtrlKind::Knob, rc (616, 412, 78, 66), kEchoFlutterId,  2, "FLUTTER"});
    controls_.push_back ({CtrlKind::Knob, rc (702, 412, 78, 66), kEchoSpreadId,   2, "SPREAD"});
    controls_.push_back ({CtrlKind::Knob, rc (788, 412, 78, 66), kEchoHissId,     2, "HISS"});

    // Plate / Spring Reverb bay (right side of Tape Echo deck)
    controls_.push_back ({CtrlKind::Knob, rc (984,  348, 80, 66), kReverbMixId,   2, "REV MIX"});
    controls_.push_back ({CtrlKind::Knob, rc (1074, 348, 80, 66), kReverbDecayId, 2, "REV DECAY"});
    controls_.push_back ({CtrlKind::Knob, rc (984,  416, 80, 66), kReverbDampId,  2, "REV DAMP"});

    // --- LOWER CONSOLE TAB BAR (y: 500..532) ---
    static constexpr const char* kTabNames[3] = {
        "SYNTH & BASS", "LOOPER & DRUMS", "PRESETS & MIDI"
    };
    for (int t = 0; t < 3; ++t)
    {
        controls_.push_back ({CtrlKind::TabBtn, rc (24.0f + t * 388.0f, 500.0f, 376.0f, 32.0f), 0, t, kTabNames[t]});
    }

    // --- TAB CONTENT (y: 540..758) ---
    if (activeTab_ == 0) // SYNTH & BASS
    {
        // Left: Poly Synth (x: 34..714)
        controls_.push_back ({CtrlKind::CycleBtn, rc (46, 594, 198, 32), kSynthEngineId, 3, "ENGINE"});
        controls_.push_back ({CtrlKind::Knob, rc (268, 580, 74, 72), kSynthToneId,      0, "CHAR"});
        controls_.push_back ({CtrlKind::Knob, rc (354, 580, 74, 72), kSynthCutoffId,    0, "CUTOFF"});
        controls_.push_back ({CtrlKind::Knob, rc (440, 580, 74, 72), kSynthResoId,      0, "RESO/IDX"});
        controls_.push_back ({CtrlKind::Knob, rc (526, 580, 74, 72), kSynthFilterEnvId, 0, "MOD ENV"});
        controls_.push_back ({CtrlKind::Knob, rc (612, 580, 74, 72), kSynthLevelId,     0, "LEVEL"});

        controls_.push_back ({CtrlKind::Knob, rc (48,  666, 74, 72), kSynthAttackId,  0, "ATTACK"});
        controls_.push_back ({CtrlKind::Knob, rc (140, 666, 74, 72), kSynthDecayId,   0, "DECAY"});
        controls_.push_back ({CtrlKind::Knob, rc (232, 666, 74, 72), kSynthSustainId, 0, "SUSTAIN"});
        controls_.push_back ({CtrlKind::Knob, rc (324, 666, 74, 72), kSynthReleaseId, 0, "RELEASE"});
        controls_.push_back ({CtrlKind::Knob, rc (424, 666, 74, 72), kSynthDetuneId,  0, "DRIFT"});
        controls_.push_back ({CtrlKind::Knob, rc (516, 666, 74, 72), kSynthDriveId,   0, "DRIVE"});
        controls_.push_back ({CtrlKind::Knob, rc (608, 666, 74, 72), kSynthChorusId,  0, "CHORUS"});

        // Right: Independent Bass Engine (x: 728..1166)
        controls_.push_back ({CtrlKind::CycleBtn, rc (742,  588, 126, 32), kBassModeId,    4,  "BASS MODE"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (878,  588, 148, 32), kBassPresetId,  11, "BASS SOUND"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (1036, 588, 116, 32), kBassPatternId, 7,  "PATTERN"});

        controls_.push_back ({CtrlKind::CycleBtn, rc (742,  666, 98, 32), kBassOctaveId, 2, "OCTAVE"});
        controls_.push_back ({CtrlKind::Knob,     rc (856,  652, 86, 78), kBassGlideId,  0, "GLIDE"});
        controls_.push_back ({CtrlKind::Knob,     rc (958,  652, 86, 78), kBassCutoffId, 0, "CUTOFF"});
        controls_.push_back ({CtrlKind::Knob,     rc (1060, 652, 86, 78), kBassLevelId,  0, "LEVEL"});
    }
    else if (activeTab_ == 1) // LOOPER & DRUMS
    {
        // Left: MIDI Chord Looper (x: 34..496)
        controls_.push_back ({CtrlKind::ActionBtn, rc (46,  580, 92,  34), kLoopStateId, 0, "STOP"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (148, 580, 92,  34), kLoopStateId, 1, "PLAY"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (250, 580, 92,  34), kLoopStateId, 2, "REC"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (352, 580, 128, 34), kLoopStateId, 3, "OVERDUB"});

        controls_.push_back ({CtrlKind::ActionBtn, rc (46,  624, 92,  32), kLoopUndoId,     0, "UNDO"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (148, 624, 92,  32), kLoopClearId,    0, "CLEAR"});
        controls_.push_back ({CtrlKind::CycleBtn,  rc (250, 624, 110, 32), kLoopLengthId,   3, "LENGTH"});
        controls_.push_back ({CtrlKind::CycleBtn,  rc (370, 624, 110, 32), kLoopQuantizeId, 2, "QUANT"});

        controls_.push_back ({CtrlKind::Knob, rc (48, 668, 78, 68), kLoopLevelId, 2, "LOOP LVL"});

        // Right: Drum Machine (x: 510..1166)
        controls_.push_back ({CtrlKind::Toggle,    rc (524, 580, 96,  32), kDrumEnableId,    0,  "DRUMS ON"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (634, 580, 32,  32), kDrumPatternId,  -1,  "<"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (874, 580, 32,  32), kDrumPatternId,  +1,  ">"});
        controls_.push_back ({CtrlKind::CycleBtn,  rc (920, 580, 116, 32), kDrumVariationId, 2,  "VAR"});

        controls_.push_back ({CtrlKind::Knob, rc (534, 624, 78, 66), kDrumSwingId,    2, "SWING"});
        controls_.push_back ({CtrlKind::Knob, rc (650, 624, 78, 66), kDrumDriveId,    2, "TAPE SAT"});
        controls_.push_back ({CtrlKind::Knob, rc (766, 624, 78, 66), kDrumReverbId,   2, "ROOM"});
        controls_.push_back ({CtrlKind::Knob, rc (882, 624, 78, 66), kDrumSendEchoId, 2, "TO ECHO"});
        controls_.push_back ({CtrlKind::Knob, rc (998, 624, 78, 66), kDrumLevelId,    2, "DRUM LVL"});
    }
    else // PRESETS & MIDI
    {
        for (int i = 0; i < 24; ++i)
        {
            const int col = i % 6;
            const int row = i / 6;
            controls_.push_back ({
                CtrlKind::PresetCard,
                rc (36.0f + col * 154.0f, 556.0f + row * 48.0f, 144.0f, 41.0f),
                kPresetId, i, getFactoryPresetName (i)
            });
        }
        // Global MIDI / Performance options strip on right
        controls_.push_back ({CtrlKind::CycleBtn, rc (970, 556, 190, 32), kPlayTierId,        3, "PLAY TIER"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (970, 595, 190, 32), kMidiVelCurveId,    3, "VEL CURVE"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (970, 634, 190, 32), kOctaveShiftId,     4, "OCTAVE"});
        controls_.push_back ({CtrlKind::Toggle,   rc (970, 673, 190, 32), kPerfDensitySyncId, 0, "ARP DENSITY"});
        controls_.push_back ({CtrlKind::Toggle,   rc (970, 712, 190, 32), kEchoLockId,        0, "FX LOCK"});
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::setColor (UINT32 rgb, float alpha)
{
    if (brush_) brush_->SetColor (D2D1::ColorF (rgb, alpha));
}

void GoldenOrchidView::fillRoundRect (const D2D1_RECT_F& r, float rad, UINT32 rgb, float alpha)
{
    setColor (rgb, alpha);
    rt_->FillRoundedRectangle (D2D1::RoundedRect (r, rad, rad), brush_);
}

void GoldenOrchidView::strokeRoundRect (const D2D1_RECT_F& r, float rad, UINT32 rgb, float width, float alpha)
{
    setColor (rgb, alpha);
    rt_->DrawRoundedRectangle (D2D1::RoundedRect (r, rad, rad), brush_, width);
}

void GoldenOrchidView::drawText (const char* text, const D2D1_RECT_F& r, IDWriteTextFormat* fmt,
                                 UINT32 rgb, float alpha, DWRITE_TEXT_ALIGNMENT hAlign)
{
    if (!text || !fmt) return;
    auto w = utf8ToWide (text);
    fmt->SetTextAlignment (hAlign);
    setColor (rgb, alpha);
    rt_->DrawTextW (w.c_str (), static_cast<UINT32> (w.size ()), fmt, r, brush_);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawWalnutCabinet ()
{
    rt_->Clear (D2D1::ColorF (kColWalnutVoid));

    // Outer rounded walnut cabinet body
    const D2D1_RECT_F cab = D2D1::RectF (4.0f, 4.0f, static_cast<float> (kWidth - 4), static_cast<float> (kHeight - 4));
    if (gradWalnut_)
    {
        gradWalnut_->SetStartPoint (D2D1::Point2F (0.0f, 4.0f));
        gradWalnut_->SetEndPoint (D2D1::Point2F (0.0f, static_cast<float> (kHeight - 4)));
        rt_->FillRoundedRectangle (D2D1::RoundedRect (cab, 14.0f, 14.0f), gradWalnut_);
    }
    else
    {
        fillRoundRect (cab, 14.0f, kColWalnutMid);
    }

    // Subtle organic wood-grain streaks around the walnut borders (visible frame margins)
    for (int i = 0; i < 16; ++i)
    {
        const float y = 9.0f + static_cast<float> (i) * 48.0f;
        const float drift = std::sin (static_cast<float> (i) * 1.37f) * 3.5f;
        setColor ((i & 1) ? kColWalnutGrain : kColWalnutLight, (i & 1) ? 0.34f : 0.14f);
        rt_->DrawLine (D2D1::Point2F (12.0f, y), D2D1::Point2F (static_cast<float> (kWidth - 12), y + drift), brush_, 1.2f);
    }
    // Top & bottom walnut rail fine grain
    for (int i = 0; i < 4; ++i)
    {
        const float ty = 6.5f + static_cast<float> (i) * 2.1f;
        const float by = static_cast<float> (kHeight - 13) + static_cast<float> (i) * 2.1f;
        setColor (kColWalnutGrain, 0.28f - i * 0.04f);
        rt_->DrawLine (D2D1::Point2F (24.0f, ty), D2D1::Point2F (static_cast<float> (kWidth - 24), ty), brush_, 0.9f);
        rt_->DrawLine (D2D1::Point2F (24.0f, by), D2D1::Point2F (static_cast<float> (kWidth - 24), by), brush_, 0.9f);
    }

    // Raised wood chamfer highlight
    strokeRoundRect (D2D1::RectF (5.0f, 5.0f, static_cast<float> (kWidth - 5), static_cast<float> (kHeight - 5)),
                     13.5f, kColWalnutLight, 1.3f, 0.55f);

    // Recessed main instrument faceplate with double champagne-brass hairline bezel
    const D2D1_RECT_F plate = D2D1::RectF (16.0f, 14.0f, static_cast<float> (kWidth - 16), static_cast<float> (kHeight - 14));
    if (gradFaceplate_)
    {
        gradFaceplate_->SetStartPoint (D2D1::Point2F (0.0f, 14.0f));
        gradFaceplate_->SetEndPoint (D2D1::Point2F (0.0f, static_cast<float> (kHeight - 14)));
        rt_->FillRoundedRectangle (D2D1::RoundedRect (plate, 10.0f, 10.0f), gradFaceplate_);
    }
    else
    {
        fillRoundRect (plate, 10.0f, kColDeckBg);
    }
    strokeRoundRect (plate, 10.0f, kColBrassMid, 1.8f, 0.95f);
    strokeRoundRect (D2D1::RectF (19.0f, 17.0f, static_cast<float> (kWidth - 19), static_cast<float> (kHeight - 17)),
                     8.5f, kColBrassDim, 0.8f, 0.45f);

    // Corner machined brass dome screws on walnut cabinet
    drawBrassScrew (11.0f, 11.0f, 3.6f);
    drawBrassScrew (static_cast<float> (kWidth - 11), 11.0f, 3.6f);
    drawBrassScrew (11.0f, static_cast<float> (kHeight - 11), 3.6f);
    drawBrassScrew (static_cast<float> (kWidth - 11), static_cast<float> (kHeight - 11), 3.6f);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawBrassScrew (float cx, float cy, float radius)
{
    setColor (kColWalnutVoid, 0.85f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy + 0.5f), radius + 1.0f, radius + 1.0f), brush_);
    setColor (kColBrassMid, 0.95f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius, radius), brush_);
    setColor (kColBrassBright, 0.7f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx - radius * 0.25f, cy - radius * 0.25f), radius * 0.45f, radius * 0.45f), brush_);
    setColor (kColWalnutVoid, 0.8f);
    rt_->DrawLine (D2D1::Point2F (cx - radius * 0.65f, cy - radius * 0.35f),
                   D2D1::Point2F (cx + radius * 0.65f, cy + radius * 0.35f), brush_, 1.0f);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawPanelCard (const D2D1_RECT_F& r, float rad, UINT32 strokeCol,
                                      float strokeAlpha, bool cornerTicks)
{
    fillRoundRect (r, rad, kColDeckRecess, 1.0f);
    strokeRoundRect (r, rad, strokeCol, 1.1f, strokeAlpha);
    // Warm subtle brass top bevel sheen
    setColor (kColBrassBright, 0.16f);
    rt_->DrawLine (D2D1::Point2F (r.left + rad + 2.0f, r.top + 1.0f),
                   D2D1::Point2F (r.right - rad - 2.0f, r.top + 1.0f), brush_, 0.9f);

    if (cornerTicks)
    {
        const float len = 10.0f;
        const float pad = 4.0f;
        setColor (kColBrassMid, 0.65f);
        // Top-left
        rt_->DrawLine (D2D1::Point2F (r.left + pad, r.top + pad + len), D2D1::Point2F (r.left + pad, r.top + pad), brush_, 1.1f);
        rt_->DrawLine (D2D1::Point2F (r.left + pad, r.top + pad), D2D1::Point2F (r.left + pad + len, r.top + pad), brush_, 1.1f);
        // Top-right
        rt_->DrawLine (D2D1::Point2F (r.right - pad - len, r.top + pad), D2D1::Point2F (r.right - pad, r.top + pad), brush_, 1.1f);
        rt_->DrawLine (D2D1::Point2F (r.right - pad, r.top + pad), D2D1::Point2F (r.right - pad, r.top + pad + len), brush_, 1.1f);
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawOledBezel (const D2D1_RECT_F& r, float rad, UINT32 strokeCol)
{
    fillRoundRect (r, rad, kColOledGlass, 1.0f);
    if (gradOledSheen_)
    {
        gradOledSheen_->SetStartPoint (D2D1::Point2F (r.left, r.top));
        gradOledSheen_->SetEndPoint (D2D1::Point2F (r.left, r.top + (r.bottom - r.top) * 0.55f));
        rt_->FillRoundedRectangle (D2D1::RoundedRect (r, rad, rad), gradOledSheen_);
    }
    strokeRoundRect (r, rad, strokeCol, 1.25f, 0.95f);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawOrchidPetal (float cx, float cy, float scale, float angleRad,
                                        float length, float width, float curveOffset,
                                        UINT32 fillCol, UINT32 veinCol, UINT32 rimCol, float alpha)
{
    if (!d2dFactory_) return;
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED (d2dFactory_->CreatePathGeometry (&geo)) || !geo) return;

    const float ca = std::cos (angleRad);
    const float sa = std::sin (angleRad);
    const float nx = -sa;
    const float ny = ca;
    auto rotPt = [&] (float lx, float ly) -> D2D1_POINT_2F {
        const float sx = lx * scale;
        const float sy = ly * scale;
        return D2D1::Point2F (cx + sx * ca + sy * nx, cy + sx * sa + sy * ny);
    };

    ID2D1GeometrySink* sink = nullptr;
    if (SUCCEEDED (geo->Open (&sink)) && sink)
    {
        sink->BeginFigure (rotPt (0.0f, 0.0f), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddBezier (D2D1::BezierSegment (
            rotPt (length * 0.28f, width * 0.92f + curveOffset * 0.4f),
            rotPt (length * 0.72f, width * 0.65f + curveOffset),
            rotPt (length, curveOffset * 0.2f)));
        sink->AddBezier (D2D1::BezierSegment (
            rotPt (length * 0.72f, -width * 0.65f + curveOffset),
            rotPt (length * 0.28f, -width * 0.92f + curveOffset * 0.4f),
            rotPt (0.0f, 0.0f)));
        sink->EndFigure (D2D1_FIGURE_END_CLOSED);
        const HRESULT hrClose = sink->Close ();
        safeReleaseT (sink);

        if (SUCCEEDED (hrClose))
        {
            setColor (fillCol, alpha);
            rt_->FillGeometry (geo, brush_);
            setColor (rimCol, alpha * 0.92f);
            rt_->DrawGeometry (geo, brush_, std::max (0.65f, 1.05f * scale));

            if (scale > 0.4f)
            {
                setColor (veinCol, alpha * 0.55f);
                rt_->DrawLine (rotPt (length * 0.12f, 0.0f),
                               rotPt (length * 0.78f, curveOffset * 0.22f),
                               brush_, std::max (0.55f, 0.85f * scale));
            }
        }
    }
    safeReleaseT (geo);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawGoldenOrchidEmblem (float cx, float cy, float scale, float glow, bool withMedallion)
{
    const float safeGlow = std::clamp (glow, 0.0f, 1.0f);

    if (withMedallion)
    {
        // Horizontal champagne-brass bridge bars connecting medallion cleanly into left & right OLEDs
        const float rOuter = 58.0f * scale;
        setColor (kColBrassDim, 0.9f);
        rt_->FillRectangle (D2D1::RectF (cx - rOuter - 12.0f, cy - 3.5f, cx + rOuter + 12.0f, cy + 3.5f), brush_);
        setColor (kColBrassBright, 0.55f);
        rt_->DrawLine (D2D1::Point2F (cx - rOuter - 12.0f, cy - 2.0f), D2D1::Point2F (cx + rOuter + 12.0f, cy - 2.0f), brush_, 0.8f);

        // Recessed obsidian-walnut medallion housing
        setColor (kColTapeWell, 1.0f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rOuter, rOuter), brush_);

        // Soft warm amber aura pulsing gently with playing activity
        if (gradOrchidGlow_)
        {
            const float gRad = (52.0f + safeGlow * 10.0f) * scale;
            gradOrchidGlow_->SetCenter (D2D1::Point2F (cx, cy));
            gradOrchidGlow_->SetRadiusX (gRad);
            gradOrchidGlow_->SetRadiusY (gRad);
            gradOrchidGlow_->SetOpacity (0.55f + safeGlow * 0.45f);
            rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 52.0f * scale, 52.0f * scale), gradOrchidGlow_);
        }

        // Compass ticks etched into brass bezel
        for (int t = 0; t < 12; ++t)
        {
            const float a = static_cast<float> (t) * (kTwoPiF / 12.0f);
            const float r1 = 50.0f * scale;
            const float r2 = 54.0f * scale;
            setColor (kColBrassBright, 0.45f + safeGlow * 0.25f);
            rt_->DrawLine (D2D1::Point2F (cx + std::cos (a) * r1, cy + std::sin (a) * r1),
                           D2D1::Point2F (cx + std::cos (a) * r2, cy + std::sin (a) * r2), brush_, 1.0f);
        }

        // Double champagne-brass outer rings
        setColor (kColBrassMid, 1.0f);
        rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 56.0f * scale, 56.0f * scale), brush_, 2.2f);
        setColor (kColBrassBright, 0.65f);
        rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 49.5f * scale, 49.5f * scale), brush_, 1.0f);
    }

    // 1. Symmetrical sage-green botanical calyx leaves behind the flower
    drawOrchidPetal (cx, cy + 4.0f * scale, scale, 2.38f, 41.0f, 12.0f, 4.0f, kColSageMid, kColSageBright, kColSageDeep, 0.96f);
    drawOrchidPetal (cx, cy + 4.0f * scale, scale, 0.76f, 41.0f, 12.0f, -4.0f, kColSageMid, kColSageBright, kColSageDeep, 0.96f);

    // 2. Three outer ivory-champagne sepals (dorsal top + two lower lateral)
    drawOrchidPetal (cx, cy, scale, -1.5708f, 40.0f, 14.5f, 0.0f, kColIvory, kColBrassMid, kColBrassBright, 0.98f);
    drawOrchidPetal (cx, cy, scale,  2.14f,   35.0f, 12.5f, 2.0f, kColIvoryShade, kColBrassMid, kColIvoryBright, 0.95f);
    drawOrchidPetal (cx, cy, scale,  1.00f,   35.0f, 12.5f, -2.0f, kColIvoryShade, kColBrassMid, kColIvoryBright, 0.95f);

    // 3. Two sweeping champagne-brass lateral petals (signature silhouette!)
    drawOrchidPetal (cx, cy, scale, -2.62f, 41.0f, 17.5f, -3.5f, kColBrassMid, kColIvoryBright, kColBrassBright, 0.98f);
    drawOrchidPetal (cx, cy, scale, -0.52f, 41.0f, 17.5f,  3.5f, kColBrassMid, kColIvoryBright, kColBrassBright, 0.98f);

    // 4. Ruffled sculpted amber-gold labellum (lip)
    drawOrchidPetal (cx, cy + 2.0f * scale, scale, 1.5708f, 29.0f, 15.5f, 0.0f, kColAmber, kColAmberGlow, kColBrassBright, 1.0f);
    drawOrchidPetal (cx, cy + 1.0f * scale, scale, 1.5708f, 17.0f, 8.5f,  0.0f, kColAmberDeep, kColAmberGlow, kColAmber, 0.95f);

    // 5. Delicate inner ivory-amber stamen / column pearl
    setColor (kColAmberGlow, 0.35f + safeGlow * 0.55f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy - 1.5f * scale), 7.5f * scale, 7.5f * scale), brush_);
    setColor (kColIvoryBright, 0.98f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy - 1.5f * scale), 4.0f * scale, 4.0f * scale), brush_);
    setColor (kColAmberDeep, 0.85f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy - 1.5f * scale), 4.0f * scale, 4.0f * scale), brush_, std::max (0.5f, 0.9f * scale));
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawSegmentedVu (float x, float y, float w, float barH, float peak)
{
    constexpr int kSegs = 16;
    constexpr float kGap = 2.0f;
    const float segW = (w - kGap * static_cast<float> (kSegs - 1)) / static_cast<float> (kSegs);
    const float level = std::clamp (peak * 1.15f, 0.0f, 1.0f);
    const int litCount = static_cast<int> (level * static_cast<float> (kSegs) + 0.15f);

    for (int s = 0; s < kSegs; ++s)
    {
        const float sx = x + static_cast<float> (s) * (segW + kGap);
        UINT32 col = (s >= 13) ? kColCoral : (s >= 10) ? kColAmber : kColSageBright;
        const bool lit = s < litCount;
        fillRoundRect (D2D1::RectF (sx, y, sx + segW, y + barH), 1.5f, lit ? col : 0x221E19, lit ? 0.98f : 0.85f);
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawSpringCoil (const D2D1_RECT_F& r, float amount)
{
    fillRoundRect (r, 6.0f, kColOledGlass, 1.0f);
    strokeRoundRect (r, 6.0f, kColBrassDim, 1.0f, 0.85f);
    drawText ("SPRING", D2D1::RectF (r.left, r.top + 3.0f, r.right, r.top + 15.0f), fmtMicro_, kColSageBright, 0.8f);

    const float yMid = 0.5f * (r.top + 14.0f + r.bottom - 4.0f);
    const float x0 = r.left + 8.0f;
    const float x1 = r.right - 8.0f;
    const float amp = 6.5f;
    const int coils = 7;
    const float step = (x1 - x0) / static_cast<float> (coils);
    const float glow = std::clamp (amount, 0.0f, 1.0f);

    setColor (glow > 0.05f ? kColBrassBright : kColBrassDim, 0.55f + glow * 0.45f);
    for (int c = 0; c < coils; ++c)
    {
        const float xa = x0 + static_cast<float> (c) * step;
        const float xb = xa + step * 0.25f;
        const float xc = xa + step * 0.75f;
        const float xd = xa + step;
        rt_->DrawLine (D2D1::Point2F (xa, yMid), D2D1::Point2F (xb, yMid - amp), brush_, 1.3f);
        rt_->DrawLine (D2D1::Point2F (xb, yMid - amp), D2D1::Point2F (xc, yMid + amp), brush_, 1.3f);
        rt_->DrawLine (D2D1::Point2F (xc, yMid + amp), D2D1::Point2F (xd, yMid), brush_, 1.3f);
    }
    setColor (kColAmber, 0.3f + glow * 0.55f);
    rt_->DrawLine (D2D1::Point2F (x0, yMid), D2D1::Point2F (x1, yMid), brush_, 0.9f);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawKnob (const Control& c, double normVal, bool big)
{
    normVal = safeParamNorm (normVal);
    const bool compact = (!big && c.extra == 1);
    const bool deck = (!big && c.extra == 2);
    const bool echoSync = controller_ && (controller_->getParamNormalized (kEchoSyncId) >= 0.5);
    const bool isTapeAccent = (c.paramId >= kEchoTimeId && c.paramId <= kEchoMixId);

    if (compact)
    {
        const float cx = c.rect.left + 19.0f;
        const float cy = 0.5f * (c.rect.top + c.rect.bottom);
        const float rad = 14.0f;

        setColor (kColWalnutVoid, 1.0f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad + 3.0f, rad + 3.0f), brush_);
        setColor (kColKnobBody, 1.0f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_);
        setColor (kColBrassMid, 0.92f);
        rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_, 1.4f);

        const float ang = (-2.35619f + static_cast<float> (normVal) * 4.71239f) - 1.57079f;
        setColor (kColBrassBright, 1.0f);
        rt_->DrawLine (D2D1::Point2F (cx + std::cos (ang) * 3.0f, cy + std::sin (ang) * 3.0f),
                       D2D1::Point2F (cx + std::cos (ang) * (rad - 2.5f), cy + std::sin (ang) * (rad - 2.5f)),
                       brush_, 2.0f);

        drawText (c.label, D2D1::RectF (cx + rad + 6.0f, cy - 13.0f, c.rect.right + 4.0f, cy),
                  fmtMicro_, kColTextMuted, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);
        char valBuf[32];
        const char* vStr = formatParamValue (c.paramId, normVal, valBuf, sizeof (valBuf), echoSync);
        drawText (vStr, D2D1::RectF (cx + rad + 6.0f, cy - 1.0f, c.rect.right + 4.0f, cy + 13.0f),
                  fmtValueSm_, kColBrassBright, 0.98f, DWRITE_TEXT_ALIGNMENT_LEADING);
        return;
    }

    const float cx = 0.5f * (c.rect.left + c.rect.right);
    const float cy = c.rect.top + (big ? 41.0f : (deck ? 22.0f : 25.0f));
    const float rad = big ? 31.0f : (deck ? 15.0f : 18.5f);

    // Outer recessed walnut well
    setColor (kColWalnutVoid, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad + (deck ? 2.8f : 4.0f), rad + (deck ? 2.8f : 4.0f)), brush_);

    // Tick marks around arc (-135 to +135 deg)
    const int ticks = big ? 13 : 9;
    const UINT32 litCol = big ? kColAmberGlow : (isTapeAccent ? kColAmber : kColBrassBright);
    for (int t = 0; t < ticks; ++t)
    {
        const float tn = static_cast<float> (t) / static_cast<float> (ticks - 1);
        const float ang = (-2.35619f + tn * 4.71239f) - 1.57079f;
        const float r1 = rad + (deck ? 3.5f : 5.0f);
        const float r2 = rad + (big ? 9.0f : (deck ? 6.2f : 8.0f));
        const bool lit = tn <= static_cast<float> (normVal) + 0.02f;
        setColor (lit ? litCol : 0x3D3228, lit ? 1.0f : 0.85f);
        rt_->DrawLine (D2D1::Point2F (cx + std::cos (ang) * r1, cy + std::sin (ang) * r1),
                       D2D1::Point2F (cx + std::cos (ang) * r2, cy + std::sin (ang) * r2),
                       brush_, big ? 2.1f : (deck ? 1.3f : 1.5f));
    }

    // Knurled metallic cap
    if (big && gradBrass_)
    {
        gradBrass_->SetStartPoint (D2D1::Point2F (cx - rad, cy - rad));
        gradBrass_->SetEndPoint (D2D1::Point2F (cx + rad, cy + rad));
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), gradBrass_);
    }
    else
    {
        setColor (big ? kColBrassMid : kColKnobBody, 1.0f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_);
    }
    setColor (big ? kColBrassBright : (isTapeAccent ? kColBrassMid : kColBrassDim), 0.95f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_, big ? 2.0f : 1.4f);

    if (big)
    {
        setColor (kColWalnutDark, 0.94f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad - 7.5f, rad - 7.5f), brush_);
        setColor (kColBrassMid, 0.55f);
        rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad - 7.5f, rad - 7.5f), brush_, 1.0f);
    }

    // Indicator needle
    const float ang = (-2.35619f + static_cast<float> (normVal) * 4.71239f) - 1.57079f;
    setColor (big ? kColAmberGlow : (isTapeAccent ? kColAmberGlow : kColIvoryBright), 1.0f);
    rt_->DrawLine (D2D1::Point2F (cx + std::cos (ang) * (rad * 0.24f), cy + std::sin (ang) * (rad * 0.24f)),
                   D2D1::Point2F (cx + std::cos (ang) * (rad - 2.5f), cy + std::sin (ang) * (rad - 2.5f)),
                   brush_, big ? 3.0f : (deck ? 2.0f : 2.2f));

    // Label below
    const float labelTop = cy + rad + (big ? 10.0f : (deck ? 5.0f : 8.0f));
    const float labelH = deck ? 11.0f : 12.0f;
    const D2D1_RECT_F lRect = D2D1::RectF (c.rect.left - 6.0f, labelTop,
                                           c.rect.right + 6.0f, labelTop + labelH);
    drawText (c.label, lRect, fmtMicro_, kColTextMuted, 1.0f);

    char valBuf[32];
    const char* vStr = formatParamValue (c.paramId, normVal, valBuf, sizeof (valBuf), echoSync);
    const float valTop = labelTop + labelH - (deck ? 0.5f : 0.0f);
    const D2D1_RECT_F vRect = D2D1::RectF (c.rect.left - 6.0f, valTop,
                                           c.rect.right + 6.0f, valTop + 13.0f);
    drawText (vStr, vRect, deck ? fmtValueSm_ : fmtValue_,
              big ? kColAmberGlow : (isTapeAccent ? kColAmberGlow : kColBrassBright), 0.96f);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawTapeReel (float cx, float cy, float radius, float tapeFill, float angleRad, float glow)
{
    const float safeFill = std::clamp (tapeFill, 0.35f, 0.92f);

    // Dark recessed circular cavity
    setColor (0x0A0806, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius + 4.5f, radius + 4.5f), brush_);

    // Magnetic oxide tape pack beneath brushed brass flange
    setColor (0x362316, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius * safeFill, radius * safeFill), brush_);
    setColor (0x543824, 0.45f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius * (safeFill * 0.85f), radius * (safeFill * 0.85f)), brush_, 1.2f);

    // Outer champagne-brass flange rim
    setColor (kColBrassMid, 1.0f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius, radius), brush_, 2.8f);
    setColor (kColBrassBright, 0.55f + glow * 0.4f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius - 8.5f, radius - 8.5f), brush_, 1.1f);

    // 3 rotating machined champagne-brass flange spokes + window slots
    for (int s = 0; s < 3; ++s)
    {
        const float a = angleRad + static_cast<float> (s) * (kTwoPiF / 3.0f);
        const float x1 = cx + std::cos (a) * 11.5f;
        const float y1 = cy + std::sin (a) * 11.5f;
        const float x2 = cx + std::cos (a) * (radius - 4.0f);
        const float y2 = cy + std::sin (a) * (radius - 4.0f);
        setColor (kColBrassBright, 0.88f);
        rt_->DrawLine (D2D1::Point2F (x1, y1), D2D1::Point2F (x2, y2), brush_, 4.6f);
        // Inner dark machined groove along spoke
        setColor (kColWalnutDark, 0.55f);
        rt_->DrawLine (D2D1::Point2F (cx + std::cos (a) * 15.0f, cy + std::sin (a) * 15.0f),
                       D2D1::Point2F (cx + std::cos (a) * (radius - 9.0f), cy + std::sin (a) * (radius - 9.0f)), brush_, 1.2f);
    }

    // Center brushed brass & walnut hub spindle
    setColor (kColWalnutDark, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 11.0f, 11.0f), brush_);
    setColor (kColBrassMid, 0.95f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 11.0f, 11.0f), brush_, 1.4f);
    setColor (kColAmberGlow, 0.45f + glow * 0.55f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 4.0f, 4.0f), brush_);
}

//------------------------------------------------------------------------
void GoldenOrchidView::paint (HDC targetDc)
{
    if (!rt_ || !brush_ || !memDc_)
    {
        if (targetLost_ && targetDc && hwnd_ && IsWindow (hwnd_) && !recreatingTarget_)
        {
            recreatingTarget_ = true;
            const bool ok = initGraphics ();
            recreatingTarget_ = false;
            if (!ok) return;
        }
        else
        {
            return;
        }
    }

    if (controller_)
    {
        controller_->copyTelemetry (telemetry_);
    }
    telemetry_.chordName[sizeof (telemetry_.chordName) - 1] = '\0';
    const int safeChordNotes = std::clamp<int> (telemetry_.chordNoteCount, 0, kMaxChordNotes);
    const float pkL = std::isfinite (telemetry_.peakL) ? std::clamp (telemetry_.peakL, 0.0f, 1.5f) : 0.0f;
    const float pkR = std::isfinite (telemetry_.peakR) ? std::clamp (telemetry_.peakR, 0.0f, 1.5f) : 0.0f;
    const float safeBpm = std::isfinite (telemetry_.bpm) ? std::clamp (telemetry_.bpm, 40.0f, 240.0f) : 110.0f;
    const float safeEchoAct = std::isfinite (telemetry_.echoActivity) ? std::clamp (telemetry_.echoActivity, 0.0f, 1.0f) : 0.0f;
    const float voiceGlow = std::clamp (static_cast<float> (telemetry_.activeVoices) / 6.0f, 0.0f, 1.0f);
    const float orchidGlow = std::clamp (std::max (voiceGlow * 0.7f, safeEchoAct * 0.9f) + (pkL + pkR) * 0.2f, 0.0f, 1.0f);

    rt_->BeginDraw ();
    drawWalnutCabinet ();

    if (!controller_)
    {
        drawGoldenOrchidEmblem (static_cast<float> (kWidth) * 0.5f, 320.0f, 1.25f, 0.25f, true);
        drawText ("GOLDEN ORCHID", D2D1::RectF (40.0f, 400.0f, static_cast<float> (kWidth - 40), 450.0f),
                  fmtTitle_, kColBrassBright, 1.0f);
        drawText ("Session closed", D2D1::RectF (40.0f, 448.0f, static_cast<float> (kWidth - 40), 480.0f),
                  fmtLabel_, kColTextMuted, 1.0f);
        const HRESULT hrIdle = rt_->EndDraw ();
        if (SUCCEEDED (hrIdle) && targetDc)
        {
            BitBlt (targetDc, 0, 0, kWidth, kHeight, memDc_, 0, 0, SRCCOPY);
        }
        return;
    }

    // === 1. TOP HEADER BAR (y: 22..70) ===
    drawPanelCard (D2D1::RectF (24.0f, 22.0f, 1176.0f, 70.0f), 8.0f, kColBrassDim, 0.95f, false);

    // Brand emblem + title
    drawGoldenOrchidEmblem (52.0f, 46.0f, 0.34f, orchidGlow, false);
    drawText ("GOLDEN ORCHID", D2D1::RectF (76.0f, 24.0f, 304.0f, 51.0f), fmtTitle_, kColBrassBright, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);
    drawText ("HARMONIC SYNTH  •  TAPE ECHO", D2D1::RectF (77.0f, 49.0f, 304.0f, 65.0f), fmtMicro_, kColSageBright, 0.9f, DWRITE_TEXT_ALIGNMENT_LEADING);

    // Preset Display OLED box
    drawOledBezel (D2D1::RectF (352.0f, 30.0f, 540.0f, 62.0f), 5.0f, kColBrassDim);
    const int curPreset = normToStep (controller_->getParamNormalized (kPresetId), 23);
    char pTitle[64];
    std::snprintf (pTitle, sizeof (pTitle), "%02d  %s", curPreset + 1, getFactoryPresetName (curPreset));
    drawText (pTitle, D2D1::RectF (358.0f, 30.0f, 534.0f, 62.0f), fmtBtn_, kColAmberGlow, 1.0f);

    // Segmented Stereo VU Meter (top right)
    drawOledBezel (D2D1::RectF (944.0f, 28.0f, 1164.0f, 64.0f), 5.0f, kColBrassDim);
    drawText ("L", D2D1::RectF (949.0f, 33.0f, 963.0f, 45.0f), fmtMicro_, kColTextMuted, 0.95f);
    drawText ("R", D2D1::RectF (949.0f, 47.0f, 963.0f, 59.0f), fmtMicro_, kColTextMuted, 0.95f);
    drawSegmentedVu (966.0f, 35.0f, 188.0f, 8.0f, pkL);
    drawSegmentedVu (966.0f, 49.0f, 188.0f, 8.0f, pkR);

    // === 2. HERO PERFORMANCE BAY (y: 80..314) ===
    // Left Card: Chord Matrix (x: 24..304)
    drawPanelCard (D2D1::RectF (24.0f, 80.0f, 304.0f, 314.0f), 8.0f, kColBrassDim, 0.95f, true);
    drawText ("CHORD MATRIX", D2D1::RectF (38.0f, 84.0f, 290.0f, 102.0f), fmtLabel_, kColBrassMid, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);
    setColor (kColBrassDim, 0.45f);
    rt_->DrawLine (D2D1::Point2F (34.0f, 292.0f), D2D1::Point2F (294.0f, 292.0f), brush_, 0.9f);
    drawText ("KEY  •  QUALITY  •  EXT  •  SPREAD", D2D1::RectF (34.0f, 294.0f, 294.0f, 310.0f), fmtMicro_, kColSageBright, 0.72f);

    // Center Card: Dual Amber OLEDs + Central Golden Orchid Medallion + Mini-Keyboard (x: 316..884, cx=600)
    drawPanelCard (D2D1::RectF (316.0f, 80.0f, 884.0f, 314.0f), 8.0f, kColBrassMid, 0.9f, true);

    // Left OLED: Active Chord & Voiced Notes
    drawOledBezel (D2D1::RectF (328.0f, 92.0f, 532.0f, 204.0f), 7.0f, kColBrassDim);
    drawText ("CHORD", D2D1::RectF (338.0f, 96.0f, 522.0f, 110.0f), fmtMicro_, kColSageBright, 0.78f, DWRITE_TEXT_ALIGNMENT_LEADING);
    const char* chordTxt = (telemetry_.chordName[0] != '\0') ? telemetry_.chordName : "---";
    drawText (chordTxt, D2D1::RectF (334.0f, 112.0f, 526.0f, 166.0f), fmtChord_, kColAmberGlow, 1.0f);

    char notesLine[96] = "Play MIDI or click keys";
    if (safeChordNotes > 0)
    {
        int pos = 0;
        for (int i = 0; i < safeChordNotes && pos < 80; ++i)
        {
            const int m = std::clamp<int> (telemetry_.chordNotes[i], 0, 127);
            const int wrote = std::snprintf (notesLine + pos, static_cast<size_t> (sizeof (notesLine) - pos),
                                             "%s%d ", noteName (m % 12), (m / 12) - 1);
            if (wrote <= 0) break;
            pos = std::min<int> (pos + wrote, static_cast<int> (sizeof (notesLine) - 1));
        }
        notesLine[sizeof (notesLine) - 1] = '\0';
    }
    drawText (notesLine, D2D1::RectF (334.0f, 170.0f, 526.0f, 198.0f), fmtValueSm_, kColSageBright, 0.95f);

    // Right OLED: Session Telemetry & Harmonic Activity Scope
    drawOledBezel (D2D1::RectF (668.0f, 92.0f, 872.0f, 204.0f), 7.0f, kColBrassDim);
    drawText ("STATUS", D2D1::RectF (678.0f, 96.0f, 862.0f, 110.0f), fmtMicro_, kColSageBright, 0.78f, DWRITE_TEXT_ALIGNMENT_LEADING);

    char lineKey[48], lineBpm[24], lineVoices[40], lineLoop[48];
    std::snprintf (lineKey, sizeof (lineKey), "%s %s",
                   noteName (normToStep (controller_->getParamNormalized (kKeyRootId), 11)),
                   scaleName (normToStep (controller_->getParamNormalized (kScaleId), 9)));
    std::snprintf (lineBpm, sizeof (lineBpm), "%.0f BPM", safeBpm);
    std::snprintf (lineVoices, sizeof (lineVoices), "VOICES: %d / 16", telemetry_.activeVoices);
    static constexpr const char* kLoopTag[4] = {"STOP", "PLAY", "REC", "OVDB"};
    std::snprintf (lineLoop, sizeof (lineLoop), "LOOP: %d ev  •  %s",
                   telemetry_.loopEventCount, kLoopTag[telemetry_.loopState & 3u]);

    drawText (lineKey,    D2D1::RectF (678.0f, 114.0f, 798.0f, 132.0f), fmtValueSm_, kColIvory, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);
    drawText (lineBpm,    D2D1::RectF (798.0f, 114.0f, 862.0f, 132.0f), fmtValueSm_, kColAmberGlow, 0.98f, DWRITE_TEXT_ALIGNMENT_TRAILING);
    drawText (lineVoices, D2D1::RectF (678.0f, 132.0f, 862.0f, 149.0f), fmtValueSm_, kColTextMuted, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);
    drawText (lineLoop,   D2D1::RectF (678.0f, 149.0f, 862.0f, 166.0f), fmtValueSm_, kColSageBright, 0.92f, DWRITE_TEXT_ALIGNMENT_LEADING);

    // Mini harmonic energy meter inside right OLED bottom
    constexpr int kBars = 16;
    const float energyBase = std::clamp (std::max (pkL, pkR) * 0.85f + safeEchoAct * 0.45f, 0.0f, 1.0f);
    for (int b = 0; b < kBars; ++b)
    {
        const float bx = 678.0f + static_cast<float> (b) * 11.4f;
        const float wave = 0.45f + 0.55f * std::abs (std::sin (reelAngle_ * 2.0f + static_cast<float> (b) * 0.62f));
        const float bh = 2.0f + energyBase * wave * 21.0f;
        const UINT32 bc = (b % 3 == 0) ? kColAmberGlow : ((b & 1) ? kColSageBright : kColBrassMid);
        fillRoundRect (D2D1::RectF (bx, 195.0f - bh, bx + 8.0f, 195.0f), 1.5f,
                       energyBase > 0.02f ? bc : 0x24211B, energyBase > 0.02f ? 0.92f : 0.7f);
    }

    // Central Golden Orchid Sculpted Brass Medallion (exact horizontal center cx=600!)
    drawGoldenOrchidEmblem (600.0f, 148.0f, 1.0f, orchidGlow, true);

    // Recessed walnut keybed well under mini-keyboard
    fillRoundRect (D2D1::RectF (349.0f, 212.0f, 851.0f, 309.0f), 6.0f, kColWalnutVoid, 1.0f);
    strokeRoundRect (D2D1::RectF (349.0f, 212.0f, 851.0f, 309.0f), 6.0f, kColBrassDim, 1.0f, 0.85f);

    // Right Card: Voicing Dial & Performance (x: 896..1176)
    drawPanelCard (D2D1::RectF (896.0f, 80.0f, 1176.0f, 314.0f), 8.0f, kColBrassDim, 0.95f, true);
    drawText ("VOICING & PERFORMANCE", D2D1::RectF (910.0f, 84.0f, 1166.0f, 102.0f), fmtLabel_, kColBrassMid, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);

    // === 3. PERMANENT GOLDEN TAPE ECHO & REVERB DECK (y: 324..490, always visible!) ===
    drawPanelCard (D2D1::RectF (24.0f, 324.0f, 1176.0f, 490.0f), 9.0f, kColBrassMid, 0.95f, true);
    // Warm amber accent strip crowning the Tape Echo deck
    fillRoundRect (D2D1::RectF (330.0f, 323.0f, 870.0f, 326.5f), 1.5f, kColAmber, 0.65f);

    drawText ("GOLDEN TAPE ECHO", D2D1::RectF (36.0f, 330.0f, 240.0f, 348.0f), fmtLabel_, kColAmberGlow, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);
    drawText ("3-HEAD MAGNETIC  •  PRE/DE-EMPH", D2D1::RectF (36.0f, 462.0f, 240.0f, 480.0f), fmtMicro_, kColSageBright, 0.78f, DWRITE_TEXT_ALIGNMENT_LEADING);

    // Smoked-glass Dual Magnetic Tape Reels Window (x: 252..516, y: 334..480)
    const D2D1_RECT_F tapeWin = D2D1::RectF (252.0f, 334.0f, 516.0f, 480.0f);
    fillRoundRect (tapeWin, 8.0f, kColTapeWell, 1.0f);
    if (gradOledSheen_)
    {
        gradOledSheen_->SetStartPoint (D2D1::Point2F (tapeWin.left, tapeWin.top));
        gradOledSheen_->SetEndPoint (D2D1::Point2F (tapeWin.left, tapeWin.top + 68.0f));
        rt_->FillRoundedRectangle (D2D1::RoundedRect (tapeWin, 8.0f, 8.0f), gradOledSheen_);
    }
    strokeRoundRect (tapeWin, 8.0f, kColBrassMid, 1.35f, 0.95f);

    const bool echoOn = controller_->getParamNormalized (kEchoEnableId) >= 0.5;
    const int curHeadCombo = std::clamp (normToStep (controller_->getParamNormalized (kEchoHeadModeId), 10), 0, 10);
    drawText (echoOn ? "TAPE TRANSPORT  •  ACTIVE" : "TAPE TRANSPORT  •  BYPASS",
              D2D1::RectF (262.0f, 338.0f, 506.0f, 353.0f), fmtMicro_,
              echoOn ? kColAmberGlow : kColTextMuted, 0.9f);

    // Guide rollers & moving oxide magnetic tape path
    setColor (0x573A26, 1.0f);
    rt_->DrawLine (D2D1::Point2F (280.0f, 412.0f), D2D1::Point2F (286.0f, 444.0f), brush_, 3.0f);
    rt_->DrawLine (D2D1::Point2F (286.0f, 444.0f), D2D1::Point2F (482.0f, 444.0f), brush_, 3.5f);
    rt_->DrawLine (D2D1::Point2F (482.0f, 444.0f), D2D1::Point2F (488.0f, 412.0f), brush_, 3.0f);

    // Machined brass guide posts
    setColor (kColBrassMid, 0.95f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (286.0f, 444.0f), 4.5f, 4.5f), brush_);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (482.0f, 444.0f), 4.5f, 4.5f), brush_);

    // 3 Playback Head LEDs reflecting selected head combo + live echo activity
    for (int h = 0; h < 3; ++h)
    {
        const float hx = 342.0f + static_cast<float> (h) * 42.0f;
        const bool headSel = kHeadActive[curHeadCombo][h];
        const bool lit = echoOn && headSel;
        // Tiny brass head block housing
        fillRoundRect (D2D1::RectF (hx - 9.0f, 439.0f, hx + 9.0f, 451.0f), 2.0f, 0x2B241D, 1.0f);
        strokeRoundRect (D2D1::RectF (hx - 9.0f, 439.0f, hx + 9.0f, 451.0f), 2.0f, kColBrassDim, 0.9f);
        if (lit)
        {
            setColor (kColAmberGlow, 0.25f + safeEchoAct * 0.55f);
            rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (hx, 445.0f), 7.0f, 7.0f), brush_);
        }
        setColor (lit ? kColAmber : 0x3A3129, lit ? (0.72f + safeEchoAct * 0.28f) : 0.85f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (hx, 445.0f), 3.8f, 3.8f), brush_);

        char hl[8];
        std::snprintf (hl, sizeof (hl), "H%d", h + 1);
        drawText (hl, D2D1::RectF (hx - 14.0f, 455.0f, hx + 14.0f, 471.0f), fmtMicro_,
                  lit ? kColBrassBright : kColTextMuted, lit ? 1.0f : 0.65f);
    }

    // Two slightly asymmetric spinning brass magnetic reels
    drawTapeReel (318.0f, 396.0f, 39.0f, 0.84f, reelAngle_, echoOn ? safeEchoAct : 0.0f);
    drawTapeReel (450.0f, 396.0f, 39.0f, 0.68f, reelAngle_ * 0.94f, echoOn ? safeEchoAct : 0.0f);

    // Echo Activity vertical bar meter in Row 2 Slot 5 (x: 874..952, y: 416..476)
    drawOledBezel (D2D1::RectF (874.0f, 415.0f, 952.0f, 476.0f), 6.0f, kColBrassDim);
    drawText ("ECHO LVL", D2D1::RectF (876.0f, 418.0f, 950.0f, 430.0f), fmtMicro_, kColTextMuted, 0.9f);
    {
        constexpr int kEchoSegs = 8;
        const float segW = 6.5f;
        const float gap = 2.0f;
        const float startX = 880.0f;
        const int activeSegs = echoOn ? static_cast<int> (safeEchoAct * static_cast<float> (kEchoSegs) + 0.15f) : 0;
        for (int s = 0; s < kEchoSegs; ++s)
        {
            const float sx = startX + static_cast<float> (s) * (segW + gap);
            const bool lit = s < activeSegs;
            const UINT32 col = (s >= 6) ? kColAmberGlow : ((s >= 4) ? kColAmber : kColSageBright);
            fillRoundRect (D2D1::RectF (sx, 436.0f, sx + segW, 466.0f), 1.5f,
                           lit ? col : 0x241F1A, lit ? 0.95f : 0.8f);
        }
    }

    // Vertical brass divider separating Tape Echo & Reverb
    setColor (kColBrassDim, 0.8f);
    rt_->DrawLine (D2D1::Point2F (966.0f, 336.0f), D2D1::Point2F (966.0f, 478.0f), brush_, 1.2f);

    // Plate / Spring Reverb section header & decorative helical spring badge
    drawText ("PLATE / SPRING REVERB", D2D1::RectF (976.0f, 330.0f, 1162.0f, 345.0f), fmtMicro_, kColSageBright, 0.95f);
    const float revAmt = static_cast<float> (safeParamNorm (controller_->getParamNormalized (kReverbMixId)));
    drawSpringCoil (D2D1::RectF (1076.0f, 422.0f, 1156.0f, 472.0f), revAmt);

    // === 4. LOWER TABBED CONSOLE (y: 540..758) ===
    drawPanelCard (D2D1::RectF (24.0f, 540.0f, 1176.0f, 758.0f), 10.0f, kColBrassDim, 0.95f, false);

    if (activeTab_ == 0) // SYNTH & BASS
    {
        strokeRoundRect (D2D1::RectF (34.0f, 550.0f, 714.0f, 748.0f), 8.0f, kColBrassDim, 1.0f, 0.65f);
        drawText ("POLYPHONIC SYNTH ENGINE  •  16 VOICES", D2D1::RectF (46.0f, 555.0f, 400.0f, 572.0f),
                  fmtMicro_, kColBrassBright, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);

        strokeRoundRect (D2D1::RectF (728.0f, 550.0f, 1166.0f, 748.0f), 8.0f, kColBrassDim, 1.0f, 0.65f);
        drawText ("INDEPENDENT BASS ENGINE", D2D1::RectF (742.0f, 555.0f, 1080.0f, 572.0f),
                  fmtMicro_, kColBrassBright, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    else if (activeTab_ == 1) // LOOPER & DRUMS
    {
        strokeRoundRect (D2D1::RectF (34.0f, 550.0f, 496.0f, 748.0f), 8.0f, kColBrassDim, 1.0f, 0.65f);
        drawText ("MIDI CHORD LOOPER", D2D1::RectF (46.0f, 555.0f, 280.0f, 572.0f),
                  fmtMicro_, kColBrassBright, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);

        // Live Looper timeline progress bar
        drawOledBezel (D2D1::RectF (148.0f, 684.0f, 480.0f, 718.0f), 6.0f, kColBrassDim);
        const float lpProg = std::isfinite (telemetry_.loopProgress)
                                 ? std::clamp (telemetry_.loopProgress, 0.0f, 1.0f)
                                 : 0.0f;
        const UINT32 lCol = (telemetry_.loopState == 2) ? kColCoral
                          : (telemetry_.loopState == 3) ? kColAmber
                                                        : kColSageMid;
        fillRoundRect (D2D1::RectF (150.0f, 686.0f, 150.0f + lpProg * 328.0f, 716.0f), 4.0f, lCol, 0.85f);
        char lInfo[64];
        static constexpr const char* lNames[4] = {"STOPPED", "PLAYING", "RECORDING", "OVERDUB"};
        std::snprintf (lInfo, sizeof (lInfo), "%s  •  %d CHORDS  •  UNDO: %d",
                       lNames[telemetry_.loopState & 3u], telemetry_.loopEventCount, telemetry_.loopUndoDepth);
        drawText (lInfo, D2D1::RectF (150.0f, 684.0f, 478.0f, 718.0f), fmtSmall_, kColIvoryBright, 1.0f);

        // Drum Machine panel + pattern OLED + 16-step LED matrix
        strokeRoundRect (D2D1::RectF (510.0f, 550.0f, 1166.0f, 748.0f), 8.0f, kColBrassDim, 1.0f, 0.65f);
        drawText ("DRUM MACHINE  •  20 GROOVES", D2D1::RectF (524.0f, 555.0f, 840.0f, 572.0f),
                  fmtMicro_, kColBrassBright, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);

        drawOledBezel (D2D1::RectF (672.0f, 580.0f, 868.0f, 612.0f), 5.0f, kColBrassDim);
        drawText (DrumSequencer::patternName (normToStep (controller_->getParamNormalized (kDrumPatternId), 19)),
                  D2D1::RectF (676.0f, 580.0f, 864.0f, 612.0f), fmtBtn_, kColAmberGlow, 1.0f);

        // Live 16-step glowing LED sequencer
        for (int s = 0; s < 16; ++s)
        {
            const float lx = 524.0f + static_cast<float> (s) * 39.5f;
            const bool isCur = (telemetry_.drumRunning != 0 && telemetry_.activeDrumStep == s);
            const bool isBeat = ((s & 3) == 0);
            fillRoundRect (D2D1::RectF (lx, 704.0f, lx + 33.0f, 734.0f), 4.0f,
                           isCur ? kColAmberGlow : (isBeat ? 0x312A22 : 0x221C17));
            strokeRoundRect (D2D1::RectF (lx, 704.0f, lx + 33.0f, 734.0f), 4.0f,
                             isCur ? kColBrassBright : (isBeat ? kColSageMid : kColBrassDim), 1.0f, isCur ? 1.0f : 0.65f);
            char sn[4];
            std::snprintf (sn, sizeof (sn), "%d", s + 1);
            drawText (sn, D2D1::RectF (lx, 704.0f, lx + 33.0f, 734.0f), fmtSmall_,
                      isCur ? kColTextDark : (isBeat ? kColSageBright : kColTextMuted), 1.0f);
        }
    }

    // --- Draw Interactive Controls ---
    for (size_t i = 0; i < controls_.size (); ++i)
    {
        const auto& c = controls_[i];
        const double val = controller_->getParamNormalized (c.paramId);

        switch (c.kind)
        {
            case CtrlKind::Knob:
                drawKnob (c, val, false);
                break;

            case CtrlKind::BigDial:
                drawKnob (c, val, true);
                break;

            case CtrlKind::Toggle:
            {
                const bool on = val >= 0.5;
                const bool echoToggle = (c.paramId == kEchoEnableId);
                const UINT32 onFill = echoToggle ? kColAmber : kColBrassMid;
                const UINT32 onRim = echoToggle ? kColAmberGlow : kColBrassBright;
                fillRoundRect (c.rect, 5.0f, on ? onFill : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, on ? onRim : kColBrassDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, on ? kColTextDark : kColTextMuted, 1.0f);
                break;
            }

            case CtrlKind::ActionBtn:
            {
                bool active = false;
                if (c.paramId == kLoopStateId) active = ((telemetry_.loopState & 3u) == static_cast<uint8_t> (c.extra));
                const bool isPanic = (c.paramId == kPanicId);
                fillRoundRect (c.rect, 5.0f, active ? (c.extra == 2 ? kColCoral : kColBrassMid) : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f,
                                 active ? kColBrassBright : (isPanic ? kColCoral : kColBrassDim),
                                 1.2f, isPanic && !active ? 0.78f : 1.0f);
                drawText (c.label, c.rect, fmtBtn_, active ? kColTextDark : (isPanic ? kColCoral : kColTextLight), 1.0f);
                break;
            }

            case CtrlKind::TabBtn:
            {
                const bool sel = (activeTab_ == c.extra);
                fillRoundRect (c.rect, 6.0f, sel ? kColBrassMid : kColBtnBg);
                strokeRoundRect (c.rect, 6.0f, sel ? kColBrassBright : kColBrassDim, sel ? 1.4f : 1.1f);
                drawText (c.label, c.rect, fmtBtn_, sel ? kColTextDark : kColTextMuted, 1.0f);
                if (sel)
                {
                    fillRoundRect (D2D1::RectF (c.rect.left + 84.0f, c.rect.bottom - 4.0f, c.rect.right - 84.0f, c.rect.bottom - 1.5f),
                                   1.2f, kColAmberGlow, 0.9f);
                }
                break;
            }

            case CtrlKind::CycleBtn:
            {
                char vBuf[32];
                const char* vTxt = formatParamValue (c.paramId, val, vBuf, sizeof (vBuf));
                fillRoundRect (c.rect, 5.0f, kColOledGlass);
                strokeRoundRect (c.rect, 5.0f, kColBrassDim, 1.2f);
                drawText (vTxt, c.rect, fmtBtn_, kColBrassBright, 1.0f);
                break;
            }

            case CtrlKind::ChordQualBtn:
            {
                const bool sel = (normToStep (val, 6) == c.extra);
                fillRoundRect (c.rect, 5.0f, sel ? kColBrassMid : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, sel ? kColBrassBright : kColBrassDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, sel ? kColTextDark : kColTextLight, 1.0f);
                break;
            }

            case CtrlKind::ExtToggleBtn:
            {
                const bool on = val >= 0.5;
                fillRoundRect (c.rect, 5.0f, on ? kColSageMid : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, on ? kColSageBright : kColBrassDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, on ? kColSageDarkText : kColTextLight, 1.0f);
                break;
            }

            case CtrlKind::PianoKey:
            {
                const int pc = c.extra % 12;
                bool isChordTone = false;
                for (int n = 0; n < safeChordNotes; ++n)
                {
                    if ((telemetry_.chordNotes[n] % 12) == pc) { isChordTone = true; break; }
                }
                const bool isRoot = (telemetry_.rootMidi >= 0 && (telemetry_.rootMidi % 12) == pc);
                UINT32 fillCol = c.isBlackKey ? kColEbony : kColIvory;
                if (isRoot) fillCol = kColAmber;
                else if (isChordTone) fillCol = kColSageBright;
                else if (pressedKey_ == c.extra) fillCol = kColBrassBright;

                fillRoundRect (c.rect, 4.0f, fillCol);
                if (!c.isBlackKey && !isRoot && !isChordTone && pressedKey_ != c.extra)
                {
                    // Warm ivory key front bevel shadow
                    fillRoundRect (D2D1::RectF (c.rect.left + 1.0f, c.rect.bottom - 7.0f, c.rect.right - 1.0f, c.rect.bottom - 1.0f),
                                   2.5f, kColIvoryShade, 0.55f);
                }
                else if (c.isBlackKey && !isRoot && !isChordTone && pressedKey_ != c.extra)
                {
                    // Crisp subtle ivory top highlight on ebony key
                    setColor (kColIvoryBright, 0.14f);
                    rt_->DrawLine (D2D1::Point2F (c.rect.left + 5.0f, c.rect.top + 2.0f),
                                   D2D1::Point2F (c.rect.right - 5.0f, c.rect.top + 2.0f), brush_, 1.0f);
                }
                strokeRoundRect (c.rect, 4.0f, isRoot ? kColAmberGlow : kColBrassDim, 1.0f);
                const D2D1_RECT_F kr = D2D1::RectF (c.rect.left, c.rect.bottom - 19.0f, c.rect.right, c.rect.bottom - 2.0f);
                drawText (c.label, kr, fmtMicro_,
                          c.isBlackKey && !isChordTone && !isRoot && pressedKey_ != c.extra ? kColTextMuted : kColTextDark, 1.0f);
                break;
            }

            case CtrlKind::PresetCard:
            {
                const int curP = normToStep (controller_->getParamNormalized (kPresetId), 23);
                const bool sel = (curP == c.extra);
                fillRoundRect (c.rect, 6.0f, sel ? kColBrassMid : kColBtnBg);
                strokeRoundRect (c.rect, 6.0f, sel ? kColBrassBright : kColBrassDim, 1.2f);
                drawText (c.label, D2D1::RectF (c.rect.left + 6.0f, c.rect.top + 3.0f, c.rect.right - 6.0f, c.rect.top + 22.0f),
                          fmtBtn_, sel ? kColTextDark : kColTextLight, 1.0f);
                drawText (getFactoryPreset (c.extra).category,
                          D2D1::RectF (c.rect.left + 6.0f, c.rect.top + 22.0f, c.rect.right - 6.0f, c.rect.bottom - 3.0f),
                          fmtMicro_, sel ? kColWalnutDark : kColSageBright, 0.92f);
                break;
            }
        }
    }

    const HRESULT hr = rt_->EndDraw ();
    if (SUCCEEDED (hr))
    {
        if (targetDc)
        {
            RECT cr {0, 0, kWidth, kHeight};
            if (hwnd_ && IsWindow (hwnd_)) GetClientRect (hwnd_, &cr);
            const int cw = std::max (1, static_cast<int> (cr.right - cr.left));
            const int ch = std::max (1, static_cast<int> (cr.bottom - cr.top));
            if (cw == kWidth && ch == kHeight)
            {
                BitBlt (targetDc, 0, 0, kWidth, kHeight, memDc_, 0, 0, SRCCOPY);
            }
            else
            {
                SetStretchBltMode (targetDc, HALFTONE);
                SetBrushOrgEx (targetDc, 0, 0, nullptr);
                StretchBlt (targetDc, 0, 0, cw, ch, memDc_, 0, 0, kWidth, kHeight, SRCCOPY);
            }
        }
    }
    else if (hr == D2DERR_RECREATE_TARGET && !recreatingTarget_)
    {
        recreatingTarget_ = true;
        if (initGraphics ())
        {
            paint (targetDc);
        }
        else
        {
            targetLost_ = true;
        }
        recreatingTarget_ = false;
    }
}

//------------------------------------------------------------------------
int GoldenOrchidView::hitTest (float x, float y) const
{
    // Test black piano keys first (they overlap white keys)
    for (int i = static_cast<int> (controls_.size ()) - 1; i >= 0; --i)
    {
        if (controls_[i].kind == CtrlKind::PianoKey && controls_[i].isBlackKey &&
            pointInRect (x, y, controls_[i].rect))
            return i;
    }
    for (int i = static_cast<int> (controls_.size ()) - 1; i >= 0; --i)
    {
        if (pointInRect (x, y, controls_[i].rect)) return i;
    }
    return -1;
}

//------------------------------------------------------------------------
void GoldenOrchidView::onMouseDown (float x, float y)
{
    if (!controller_) return;
    const int idx = hitTest (x, y);
    if (idx < 0) return;
    const auto& c = controls_[idx];

    switch (c.kind)
    {
        case CtrlKind::Knob:
        case CtrlKind::BigDial:
            endActiveParamEdit ();
            dragIdx_ = idx;
            dragStartY_ = y;
            dragStartVal_ = safeParamNorm (controller_->getParamNormalized (c.paramId));
            editingParamId_ = c.paramId;
            isEditingParam_ = true;
            controller_->beginParamEdit (c.paramId);
            if (hwnd_) SetCapture (hwnd_);
            break;

        case CtrlKind::Toggle:
        case CtrlKind::ExtToggleBtn:
        {
            const double cur = controller_->getParamNormalized (c.paramId);
            controller_->setParamFromGui (c.paramId, cur >= 0.5 ? 0.0 : 1.0);
            break;
        }

        case CtrlKind::ChordQualBtn:
            controller_->setParamFromGui (c.paramId, stepToNorm (c.extra, 6));
            break;

        case CtrlKind::CycleBtn:
        {
            const int cur = normToStep (controller_->getParamNormalized (c.paramId), c.extra);
            const int next = (cur + 1) % (c.extra + 1);
            controller_->setParamFromGui (c.paramId, stepToNorm (next, c.extra));
            break;
        }

        case CtrlKind::ActionBtn:
            if (c.paramId == kPresetId)
            {
                const int cur = normToStep (controller_->getParamNormalized (kPresetId), 23);
                const int next = (cur + c.extra + 24) % 24;
                controller_->applyPresetFromGui (next);
            }
            else if (c.paramId == kDrumPatternId)
            {
                const int cur = normToStep (controller_->getParamNormalized (kDrumPatternId), 19);
                const int next = (cur + c.extra + 20) % 20;
                controller_->setParamFromGui (kDrumPatternId, stepToNorm (next, 19));
            }
            else if (c.paramId == kPanicId)
            {
                controller_->sendGuiPanic ();
            }
            else if (c.paramId == kLoopUndoId)
            {
                controller_->sendGuiLoopUndo ();
            }
            else if (c.paramId == kLoopClearId)
            {
                controller_->sendGuiLoopClear ();
            }
            else if (c.paramId == kLoopStateId)
            {
                controller_->setParamFromGui (kLoopStateId, stepToNorm (c.extra, 3));
            }
            break;

        case CtrlKind::TabBtn:
            activeTab_ = c.extra;
            rebuildControls ();
            break;

        case CtrlKind::PresetCard:
            controller_->applyPresetFromGui (c.extra);
            break;

        case CtrlKind::PianoKey:
            pressedKey_ = c.extra;
            controller_->sendGuiNote (c.extra, true);
            if (hwnd_) SetCapture (hwnd_);
            break;
    }
    if (hwnd_ && IsWindow (hwnd_)) InvalidateRect (hwnd_, nullptr, FALSE);
}

//------------------------------------------------------------------------
void GoldenOrchidView::onMouseMove (float /*x*/, float y, bool shiftHeld)
{
    if (dragIdx_ >= 0 && dragIdx_ < static_cast<int> (controls_.size ()) && controller_)
    {
        const float sensitivity = shiftHeld ? 0.0018f : 0.0055f;
        const double next = std::clamp (dragStartVal_ + (dragStartY_ - y) * sensitivity, 0.0, 1.0);
        if (isEditingParam_)
            controller_->updateParamEdit (editingParamId_, next);
        else
            controller_->setParamFromGui (controls_[dragIdx_].paramId, next);
        if (hwnd_ && IsWindow (hwnd_)) InvalidateRect (hwnd_, nullptr, FALSE);
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::onMouseUp ()
{
    bool needRelease = false;
    if (dragIdx_ >= 0)
    {
        dragIdx_ = -1;
        endActiveParamEdit ();
        needRelease = true;
    }
    if (pressedKey_ >= 0)
    {
        releasePressedKey ();
        needRelease = true;
        if (hwnd_ && IsWindow (hwnd_)) InvalidateRect (hwnd_, nullptr, FALSE);
    }
    if (needRelease && hwnd_ && GetCapture () == hwnd_)
    {
        ReleaseCapture ();
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::onMouseDoubleClick (float x, float y)
{
    if (!controller_) return;
    const int idx = hitTest (x, y);
    if (idx < 0) return;
    const auto& c = controls_[idx];
    if (c.kind == CtrlKind::Knob || c.kind == CtrlKind::BigDial)
    {
        controller_->setParamFromGui (c.paramId, getDefaultNorm (c.paramId));
        if (hwnd_ && IsWindow (hwnd_)) InvalidateRect (hwnd_, nullptr, FALSE);
    }
}

//------------------------------------------------------------------------
void GoldenOrchidView::onMouseWheel (float x, float y, int delta, bool shiftHeld)
{
    if (!controller_) return;
    const int idx = hitTest (x, y);
    if (idx < 0) return;
    const auto& c = controls_[idx];
    if (c.kind == CtrlKind::Knob || c.kind == CtrlKind::BigDial)
    {
        const double step = (delta > 0 ? 1.0 : -1.0) * (shiftHeld ? 0.01 : 0.04);
        const double next = std::clamp (safeParamNorm (controller_->getParamNormalized (c.paramId)) + step, 0.0, 1.0);
        controller_->setParamFromGui (c.paramId, next);
        if (hwnd_ && IsWindow (hwnd_)) InvalidateRect (hwnd_, nullptr, FALSE);
    }
}

//------------------------------------------------------------------------
LRESULT CALLBACK GoldenOrchidView::wndProc (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    GoldenOrchidView* self = nullptr;
    if (msg == WM_NCCREATE)
    {
        auto* cs = reinterpret_cast<CREATESTRUCTW*> (lp);
        self = cs ? reinterpret_cast<GoldenOrchidView*> (cs->lpCreateParams) : nullptr;
        if (self)
        {
            self->hwnd_ = hwnd;
            SetWindowLongPtrW (hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (self));
        }
    }
    else
    {
        self = reinterpret_cast<GoldenOrchidView*> (GetWindowLongPtrW (hwnd, GWLP_USERDATA));
    }

    if (self) return self->handleMessage (hwnd, msg, wp, lp);
    return DefWindowProcW (hwnd, msg, wp, lp);
}

//------------------------------------------------------------------------
LRESULT GoldenOrchidView::handleMessage (HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            if (hwnd && IsWindow (hwnd)) InvalidateRect (hwnd, nullptr, FALSE);
            return 0;

        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint (hwnd, &ps);
            if (hdc) paint (hdc);
            EndPaint (hwnd, &ps);
            return 0;
        }

        case WM_PRINTCLIENT:
        {
            HDC hdc = reinterpret_cast<HDC> (wp);
            if (hdc) paint (hdc);
            return 0;
        }

        case WM_TIMER:
            if (wp == kTimerId && hwnd && IsWindow (hwnd) && IsWindowVisible (hwnd))
            {
                if (controller_)
                {
                    controller_->requestTelemetryFromProcessor ();
                    UiTelemetry latest {};
                    controller_->copyTelemetry (latest);
                    controller_->syncLoopStateFromTelemetry (latest.loopState);
                    const float speed = (controller_->getParamNormalized (kEchoEnableId) >= 0.5)
                                            ? 0.06f : 0.008f;
                    reelAngle_ += speed;
                    if (reelAngle_ > kTwoPiF) reelAngle_ -= kTwoPiF;
                }
                InvalidateRect (hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
        {
            float mx = static_cast<float> (GET_X_LPARAM (lp));
            float my = static_cast<float> (GET_Y_LPARAM (lp));
            RECT cr {0, 0, kWidth, kHeight};
            if (hwnd && IsWindow (hwnd) && GetClientRect (hwnd, &cr))
            {
                const float cw = static_cast<float> (cr.right - cr.left);
                const float ch = static_cast<float> (cr.bottom - cr.top);
                if (cw > 1.0f && ch > 1.0f) { mx *= kWidth / cw; my *= kHeight / ch; }
            }
            onMouseDown (mx, my);
            return 0;
        }

        case WM_MOUSEMOVE:
        {
            float mx = static_cast<float> (GET_X_LPARAM (lp));
            float my = static_cast<float> (GET_Y_LPARAM (lp));
            RECT cr {0, 0, kWidth, kHeight};
            if (hwnd && IsWindow (hwnd) && GetClientRect (hwnd, &cr))
            {
                const float cw = static_cast<float> (cr.right - cr.left);
                const float ch = static_cast<float> (cr.bottom - cr.top);
                if (cw > 1.0f && ch > 1.0f) { mx *= kWidth / cw; my *= kHeight / ch; }
            }
            onMouseMove (mx, my, (wp & MK_SHIFT) != 0);
            return 0;
        }

        case WM_LBUTTONUP:
            onMouseUp ();
            return 0;

        case WM_CAPTURECHANGED:
            dragIdx_ = -1;
            endActiveParamEdit ();
            if (pressedKey_ >= 0)
            {
                releasePressedKey ();
                if (hwnd && IsWindow (hwnd)) InvalidateRect (hwnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDBLCLK:
        {
            float mx = static_cast<float> (GET_X_LPARAM (lp));
            float my = static_cast<float> (GET_Y_LPARAM (lp));
            RECT cr {0, 0, kWidth, kHeight};
            if (hwnd && IsWindow (hwnd) && GetClientRect (hwnd, &cr))
            {
                const float cw = static_cast<float> (cr.right - cr.left);
                const float ch = static_cast<float> (cr.bottom - cr.top);
                if (cw > 1.0f && ch > 1.0f) { mx *= kWidth / cw; my *= kHeight / ch; }
            }
            onMouseDoubleClick (mx, my);
            return 0;
        }

        case WM_MOUSEWHEEL:
        {
            POINT pt {GET_X_LPARAM (lp), GET_Y_LPARAM (lp)};
            ScreenToClient (hwnd, &pt);
            float mx = static_cast<float> (pt.x);
            float my = static_cast<float> (pt.y);
            RECT cr {0, 0, kWidth, kHeight};
            if (hwnd && IsWindow (hwnd) && GetClientRect (hwnd, &cr))
            {
                const float cw = static_cast<float> (cr.right - cr.left);
                const float ch = static_cast<float> (cr.bottom - cr.top);
                if (cw > 1.0f && ch > 1.0f) { mx *= kWidth / cw; my *= kHeight / ch; }
            }
            onMouseWheel (mx, my, GET_WHEEL_DELTA_WPARAM (wp), (GET_KEYSTATE_WPARAM (wp) & MK_SHIFT) != 0);
            return 0;
        }

        case WM_DESTROY:
            if (hwnd) KillTimer (hwnd, kTimerId);
            dragIdx_ = -1;
            endActiveParamEdit ();
            releasePressedKey ();
            return 0;

        case WM_NCDESTROY:
            // Host may destroy parent HWND before calling IPlugView::removed() (e.g. FL Studio 21 teardown).
            if (hwnd) SetWindowLongPtrW (hwnd, GWLP_USERDATA, 0);
            if (hwnd_ == hwnd) hwnd_ = nullptr;
            dragIdx_ = -1;
            endActiveParamEdit ();
            releasePressedKey ();
            releaseGraphics ();
            return 0;

        default:
            return DefWindowProcW (hwnd, msg, wp, lp);
    }
}

} // namespace GoldenOrchid

#endif // _WIN32
