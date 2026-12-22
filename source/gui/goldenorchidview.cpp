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

// Golden Orchid Palette (Love Hulten walnut + champagne gold + obsidian + amber OLED)
constexpr UINT32 kColWalnutDark   = 0x16110D;
constexpr UINT32 kColWalnutMid    = 0x241B15;
constexpr UINT32 kColPanelBg      = 0x181B20;
constexpr UINT32 kColPanelRecess  = 0x111317;
constexpr UINT32 kColGoldBright   = 0xE6C37A;
constexpr UINT32 kColGoldMid      = 0xC69A4B;
constexpr UINT32 kColGoldDim      = 0x6F562A;
constexpr UINT32 kColAmberOled    = 0xFFB85C;
constexpr UINT32 kColOledBg       = 0x0B100E;
constexpr UINT32 kColMint         = 0x5AD9B6;
constexpr UINT32 kColCoral        = 0xE06B5A;
constexpr UINT32 kColIvory        = 0xEFE6D5;
constexpr UINT32 kColEbony        = 0x1C1E22;
constexpr UINT32 kColTextLight    = 0xF0E8DA;
constexpr UINT32 kColTextMuted    = 0x9B9486;
constexpr UINT32 kColBtnBg        = 0x23272F;
constexpr UINT32 kColBtnActive    = 0xC69A4B;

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

    if (FAILED (rt_->CreateSolidColorBrush (D2D1::ColorF (kColGoldBright), &brush_)) || !brush_)
    {
        releaseGraphics ();
        return false;
    }

    if (FAILED (DWriteCreateFactory (DWRITE_FACTORY_TYPE_SHARED, __uuidof (IDWriteFactory),
                                     reinterpret_cast<IUnknown**> (&dwFactory_))) || !dwFactory_)
    {
        releaseGraphics ();
        return false;
    }

    auto mkFmt = [&] (const wchar_t* face, float szPt, DWRITE_FONT_WEIGHT wt, IDWriteTextFormat** out) -> bool {
        if (FAILED (dwFactory_->CreateTextFormat (face, nullptr, wt, DWRITE_FONT_STYLE_NORMAL,
                                                 DWRITE_FONT_STRETCH_NORMAL, szPt, L"en-US", out)) || !(*out))
            return false;
        (*out)->SetParagraphAlignment (DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        (*out)->SetTextAlignment (DWRITE_TEXT_ALIGNMENT_CENTER);
        return true;
    };

    if (!mkFmt (L"Segoe UI", 22.0f, DWRITE_FONT_WEIGHT_BOLD, &fmtTitle_) ||
        !mkFmt (L"Consolas", 36.0f, DWRITE_FONT_WEIGHT_BOLD, &fmtChord_) ||
        !mkFmt (L"Segoe UI", 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &fmtLabel_) ||
        !mkFmt (L"Segoe UI", 10.0f, DWRITE_FONT_WEIGHT_NORMAL, &fmtSmall_) ||
        !mkFmt (L"Consolas", 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &fmtValue_) ||
        !mkFmt (L"Segoe UI", 11.5f, DWRITE_FONT_WEIGHT_BOLD, &fmtBtn_))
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
    safeReleaseT (fmtValue_);
    safeReleaseT (fmtSmall_);
    safeReleaseT (fmtLabel_);
    safeReleaseT (fmtChord_);
    safeReleaseT (fmtTitle_);
    safeReleaseT (dwFactory_);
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

    // --- TOP HEADER BAR (y: 18..68) ---
    controls_.push_back ({CtrlKind::ActionBtn, rc (320, 22, 30, 32), kPresetId, -1, "<"});
    controls_.push_back ({CtrlKind::ActionBtn, rc (560, 22, 30, 32), kPresetId, +1, ">"});
    controls_.push_back ({CtrlKind::Knob,      rc (610, 19, 86, 46), kBpmId, 1, "TEMPO"});
    controls_.push_back ({CtrlKind::Toggle,    rc (708, 22, 60, 32), kHostSyncId, 0, "SYNC"});
    controls_.push_back ({CtrlKind::ActionBtn, rc (780, 22, 62, 32), kPanicId, 0, "PANIC"});
    controls_.push_back ({CtrlKind::Knob,      rc (850, 19, 86, 46), kGainId, 1, "MASTER"});

    // --- HERO PERFORMANCE BAY (y: 78..328) ---
    // Left: Chord Matrix (2 rows + Auto + Scale)
    controls_.push_back ({CtrlKind::Toggle,       rc (28,  104, 56, 30), kKeyModeId, 0, "KEY"});
    controls_.push_back ({CtrlKind::CycleBtn,     rc (90,  104, 56, 30), kKeyRootId, 11, "ROOT"});
    controls_.push_back ({CtrlKind::CycleBtn,     rc (152, 104, 126, 30), kScaleId, 9, "SCALE"});

    // Chord Quality row
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (28,  148, 56, 36), kChordQualityId, 0, "AUTO"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (90,  148, 44, 36), kChordQualityId, 1, "DIM"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (140, 148, 44, 36), kChordQualityId, 2, "MIN"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (190, 148, 44, 36), kChordQualityId, 3, "MAJ"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (240, 148, 44, 36), kChordQualityId, 4, "SUS"});

    // Additional qualities + Extensions row
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (28,  194, 58, 36), kExt6Id, 0, "6TH"});
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (92,  194, 58, 36), kExt7Id, 0, "m7"});
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (156, 194, 58, 36), kExtMaj7Id, 0, "M7"});
    controls_.push_back ({CtrlKind::ExtToggleBtn, rc (220, 194, 58, 36), kExt9Id, 0, "9TH"});

    controls_.push_back ({CtrlKind::ChordQualBtn, rc (28,  242, 62, 28), kChordQualityId, 5, "AUG"});
    controls_.push_back ({CtrlKind::ChordQualBtn, rc (96,  242, 62, 28), kChordQualityId, 6, "5TH"});
    controls_.push_back ({CtrlKind::CycleBtn,     rc (164, 242, 114, 28), kVoiceSpreadId, 3, "SPREAD"});

    controls_.push_back ({CtrlKind::CycleBtn,     rc (28,  280, 120, 28), kPlayTierId, 3, "TIER"});
    controls_.push_back ({CtrlKind::Toggle,       rc (156, 280, 122, 28), kLatchId, 0, "LATCH HOLD"});

    // Center: Clickable 1-octave Mini-Keyboard (below OLED) y: 222..314
    static constexpr int kWhiteMidis[7] = {60, 62, 64, 65, 67, 69, 71};
    static constexpr const char* kWhiteLabels[7] = {"C", "D", "E", "F", "G", "A", "B"};
    const float kbX = 326.0f;
    const float kbY = 222.0f;
    const float kw = 62.0f;
    const float kh = 92.0f;
    for (int i = 0; i < 7; ++i)
    {
        controls_.push_back ({CtrlKind::PianoKey, rc (kbX + i * kw, kbY, kw - 3.0f, kh), 0, kWhiteMidis[i], kWhiteLabels[i], false});
    }
    struct BkDef { float off; int midi; const char* lbl; };
    static constexpr BkDef kBlacks[5] = {
        {0.66f, 61, "C#"}, {1.66f, 63, "Eb"}, {3.66f, 66, "F#"}, {4.66f, 68, "Ab"}, {5.66f, 70, "Bb"}
    };
    for (const auto& bk : kBlacks)
    {
        controls_.push_back ({CtrlKind::PianoKey, rc (kbX + bk.off * kw, kbY, 38.0f, 56.0f), 0, bk.midi, bk.lbl, true});
    }

    // Right: Signature Giant Voicing Dial + Performance Mode controls
    controls_.push_back ({CtrlKind::BigDial,  rc (800, 90,  112, 114), kVoicingDialId, 0, "VOICING DIAL"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (932, 92,  150, 28),  kPerfModeId, 5, "PERF MODE"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (932, 128, 72,  26),  kPerfRateId, 7, "RATE"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (1010,128, 72,  26),  kPerfDirectionId, 3, "DIR"});
    controls_.push_back ({CtrlKind::Knob,     rc (936, 162, 66,  72),  kPerfAmountId, 0, "AMOUNT"});
    controls_.push_back ({CtrlKind::Knob,     rc (1012,162, 66,  72),  kPerfSwingId, 0, "SWING"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (804, 222, 112, 26),  kPerfPatternId, 11, "PATTERN"});
    controls_.push_back ({CtrlKind::Toggle,   rc (804, 256, 112, 26),  kPerfOctavesId, 0, "2 OCTAVE"});
    controls_.push_back ({CtrlKind::Toggle,   rc (932, 256, 150, 26),  kPerfLockId, 0, "PERF LOCK"});
    controls_.push_back ({CtrlKind::CycleBtn, rc (804, 290, 278, 26),  kOctaveShiftId, 4, "OCTAVE SHIFT"});

    // --- TAB BAR (y: 342..376) ---
    static constexpr const char* kTabNames[4] = {
        "SYNTH & BASS", "GOLDEN TAPE ECHO", "LOOPER & DRUMS", "PRESETS & MIDI"
    };
    for (int t = 0; t < 4; ++t)
    {
        controls_.push_back ({CtrlKind::TabBtn, rc (24.0f + t * 270.0f, 342.0f, 260.0f, 34.0f), 0, t, kTabNames[t]});
    }

    // --- TAB CONTENT (y: 392..656) ---
    if (activeTab_ == 0) // SYNTH & BASS
    {
        // Left: Poly Synth (x: 24..648)
        controls_.push_back ({CtrlKind::CycleBtn, rc (40,  426, 200, 32), kSynthEngineId, 3, "ENGINE"});
        controls_.push_back ({CtrlKind::Knob, rc (268, 408, 66, 68), kSynthToneId, 0, "CHAR"});
        controls_.push_back ({CtrlKind::Knob, rc (348, 408, 66, 68), kSynthCutoffId, 0, "CUTOFF"});
        controls_.push_back ({CtrlKind::Knob, rc (428, 408, 66, 68), kSynthResoId, 0, "RESO/IDX"});
        controls_.push_back ({CtrlKind::Knob, rc (508, 408, 66, 68), kSynthFilterEnvId, 0, "MOD ENV"});
        controls_.push_back ({CtrlKind::Knob, rc (580, 408, 66, 68), kSynthLevelId, 0, "LEVEL"});

        controls_.push_back ({CtrlKind::Knob, rc (42,  506, 70, 72), kSynthAttackId, 0, "ATTACK"});
        controls_.push_back ({CtrlKind::Knob, rc (126, 506, 70, 72), kSynthDecayId, 0, "DECAY"});
        controls_.push_back ({CtrlKind::Knob, rc (210, 506, 70, 72), kSynthSustainId, 0, "SUSTAIN"});
        controls_.push_back ({CtrlKind::Knob, rc (294, 506, 70, 72), kSynthReleaseId, 0, "RELEASE"});
        controls_.push_back ({CtrlKind::Knob, rc (384, 506, 70, 72), kSynthDetuneId, 0, "DRIFT"});
        controls_.push_back ({CtrlKind::Knob, rc (468, 506, 70, 72), kSynthDriveId, 0, "DRIVE"});
        controls_.push_back ({CtrlKind::Knob, rc (552, 506, 70, 72), kSynthChorusId, 0, "CHORUS"});

        // Right: Independent Bass Engine (x: 668..1096)
        controls_.push_back ({CtrlKind::CycleBtn, rc (688, 426, 122, 32), kBassModeId, 4, "BASS MODE"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (820, 426, 134, 32), kBassPresetId, 11, "BASS SOUND"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (964, 426, 114, 32), kBassPatternId, 7, "PATTERN"});

        controls_.push_back ({CtrlKind::CycleBtn, rc (688, 506, 92, 32),  kBassOctaveId, 2, "OCTAVE"});
        controls_.push_back ({CtrlKind::Knob,     rc (794, 496, 82, 82),  kBassGlideId, 0, "GLIDE"});
        controls_.push_back ({CtrlKind::Knob,     rc (888, 496, 82, 82),  kBassCutoffId, 0, "CUTOFF"});
        controls_.push_back ({CtrlKind::Knob,     rc (982, 496, 82, 82),  kBassLevelId, 0, "LEVEL"});
    }
    else if (activeTab_ == 1) // GOLDEN TAPE ECHO
    {
        controls_.push_back ({CtrlKind::Toggle,   rc (42,  408, 88, 30),  kEchoEnableId, 0, "ECHO ON"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (140, 408, 152, 30), kEchoModeId, 3, "TAPE MODE"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (302, 408, 168, 30), kEchoHeadModeId, 10, "HEAD COMBO"});
        controls_.push_back ({CtrlKind::Toggle,   rc (480, 408, 82, 30),  kEchoSyncId, 0, "SYNC"});
        controls_.push_back ({CtrlKind::Toggle,   rc (572, 408, 88, 30),  kEchoLockId, 0, "FX LOCK"});

        // Tape echo knobs row (below controls, right side has spinning reels!)
        controls_.push_back ({CtrlKind::Knob, rc (42,  450, 74, 74), kEchoTimeId, 0, "TIME"});
        controls_.push_back ({CtrlKind::Knob, rc (128, 450, 74, 74), kEchoFeedbackId, 0, "REPEATS"});
        controls_.push_back ({CtrlKind::Knob, rc (214, 450, 74, 74), kEchoSatId, 0, "SATURATE"});
        controls_.push_back ({CtrlKind::Knob, rc (300, 450, 74, 74), kEchoWearId, 0, "WEAR"});
        controls_.push_back ({CtrlKind::Knob, rc (386, 450, 74, 74), kEchoWowId, 0, "WOW"});
        controls_.push_back ({CtrlKind::Knob, rc (472, 450, 74, 74), kEchoFlutterId, 0, "FLUTTER"});
        controls_.push_back ({CtrlKind::Knob, rc (558, 450, 74, 74), kEchoMixId, 0, "ECHO MIX"});

        // Bottom strip: stereo spread, hiss + Plate Reverb
        controls_.push_back ({CtrlKind::Knob, rc (42,  560, 74, 74), kEchoSpreadId, 0, "SPREAD"});
        controls_.push_back ({CtrlKind::Knob, rc (128, 560, 74, 74), kEchoHissId, 0, "HISS"});
        controls_.push_back ({CtrlKind::Knob, rc (272, 560, 74, 74), kReverbMixId, 0, "REV MIX"});
        controls_.push_back ({CtrlKind::Knob, rc (358, 560, 74, 74), kReverbDecayId, 0, "REV DECAY"});
        controls_.push_back ({CtrlKind::Knob, rc (444, 560, 74, 74), kReverbDampId, 0, "REV DAMP"});
    }
    else if (activeTab_ == 2) // LOOPER & DRUMS
    {
        // Left: MIDI Chord Looper (x: 24..468)
        controls_.push_back ({CtrlKind::ActionBtn, rc (42,  432, 76, 36), kLoopStateId, 0, "STOP"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (128, 432, 76, 36), kLoopStateId, 1, "PLAY"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (214, 432, 76, 36), kLoopStateId, 2, "REC"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (300, 432, 92, 36), kLoopStateId, 3, "OVERDUB"});

        controls_.push_back ({CtrlKind::ActionBtn, rc (42,  482, 86, 32), kLoopUndoId, 0, "UNDO"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (138, 482, 86, 32), kLoopClearId, 0, "CLEAR"});
        controls_.push_back ({CtrlKind::CycleBtn,  rc (234, 482, 102, 32), kLoopLengthId, 3, "LENGTH"});
        controls_.push_back ({CtrlKind::CycleBtn,  rc (346, 482, 102, 32), kLoopQuantizeId, 2, "QUANT"});

        controls_.push_back ({CtrlKind::Knob, rc (42, 536, 76, 76), kLoopLevelId, 0, "LOOP LVL"});

        // Right: Drum Machine (x: 492..1096)
        controls_.push_back ({CtrlKind::Toggle,    rc (512, 432, 90, 34),  kDrumEnableId, 0, "DRUMS ON"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (616, 432, 32, 34),  kDrumPatternId, -1, "<"});
        controls_.push_back ({CtrlKind::ActionBtn, rc (826, 432, 32, 34),  kDrumPatternId, +1, ">"});
        controls_.push_back ({CtrlKind::CycleBtn,  rc (874, 432, 106, 34), kDrumVariationId, 2, "VAR"});

        controls_.push_back ({CtrlKind::Knob, rc (520, 488, 76, 78), kDrumSwingId, 0, "SWING"});
        controls_.push_back ({CtrlKind::Knob, rc (620, 488, 76, 78), kDrumDriveId, 0, "TAPE SAT"});
        controls_.push_back ({CtrlKind::Knob, rc (720, 488, 76, 78), kDrumReverbId, 0, "ROOM"});
        controls_.push_back ({CtrlKind::Knob, rc (820, 488, 76, 78), kDrumSendEchoId, 0, "TO ECHO"});
        controls_.push_back ({CtrlKind::Knob, rc (920, 488, 76, 78), kDrumLevelId, 0, "DRUM LVL"});
    }
    else // PRESETS & MIDI
    {
        for (int i = 0; i < 24; ++i)
        {
            const int col = i % 6;
            const int row = i / 6;
            controls_.push_back ({
                CtrlKind::PresetCard,
                rc (38.0f + col * 144.0f, 412.0f + row * 58.0f, 136.0f, 48.0f),
                kPresetId, i, getFactoryPresetName (i)
            });
        }
        // Global MIDI / Performance options strip on right
        controls_.push_back ({CtrlKind::CycleBtn, rc (918, 412, 162, 32), kPlayTierId, 3, "PLAY TIER"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (918, 456, 162, 32), kMidiVelCurveId, 3, "VEL CURVE"});
        controls_.push_back ({CtrlKind::CycleBtn, rc (918, 500, 162, 32), kOctaveShiftId, 4, "OCTAVE"});
        controls_.push_back ({CtrlKind::Toggle,   rc (918, 544, 162, 32), kPerfDensitySyncId, 0, "ARP DENSITY"});
        controls_.push_back ({CtrlKind::Toggle,   rc (918, 588, 162, 32), kEchoLockId, 0, "FX LOCK"});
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
void GoldenOrchidView::drawKnob (const Control& c, double normVal, bool big)
{
    normVal = safeParamNorm (normVal);
    const bool compact = (!big && c.extra == 1);
    const bool echoSync = controller_ && (controller_->getParamNormalized (kEchoSyncId) >= 0.5);

    if (compact)
    {
        const float cx = c.rect.left + 20.0f;
        const float cy = 0.5f * (c.rect.top + c.rect.bottom);
        const float rad = 14.0f;

        setColor (0x0A0C0F, 1.0f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad + 3.0f, rad + 3.0f), brush_);
        setColor (0x2B3038, 1.0f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_);
        setColor (kColGoldMid, 0.9f);
        rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_, 1.4f);

        const float ang = (-2.35619f + static_cast<float> (normVal) * 4.71239f) - 1.57079f;
        setColor (kColGoldBright, 1.0f);
        rt_->DrawLine (D2D1::Point2F (cx + std::cos (ang) * 3.0f, cy + std::sin (ang) * 3.0f),
                       D2D1::Point2F (cx + std::cos (ang) * (rad - 2.5f), cy + std::sin (ang) * (rad - 2.5f)),
                       brush_, 2.0f);

        drawText (c.label, D2D1::RectF (cx + rad + 6.0f, cy - 14.0f, c.rect.right + 4.0f, cy),
                  fmtSmall_, kColTextMuted, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);
        char valBuf[32];
        const char* vStr = formatParamValue (c.paramId, normVal, valBuf, sizeof (valBuf), echoSync);
        drawText (vStr, D2D1::RectF (cx + rad + 6.0f, cy, c.rect.right + 4.0f, cy + 14.0f),
                  fmtValue_, kColGoldBright, 0.95f, DWRITE_TEXT_ALIGNMENT_LEADING);
        return;
    }

    const float cx = 0.5f * (c.rect.left + c.rect.right);
    const float cy = c.rect.top + (big ? 46.0f : 26.0f);
    const float rad = big ? 36.0f : 19.0f;

    // Outer recessed ring
    setColor (0x0A0C0F, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad + 4.0f, rad + 4.0f), brush_);

    // Tick marks around arc (-135 to +135 deg)
    const int ticks = big ? 13 : 9;
    for (int t = 0; t < ticks; ++t)
    {
        const float tn = static_cast<float> (t) / static_cast<float> (ticks - 1);
        const float ang = (-2.35619f + tn * 4.71239f) - 1.57079f;
        const float r1 = rad + 5.5f;
        const float r2 = rad + (big ? 10.5f : 8.5f);
        const bool lit = tn <= static_cast<float> (normVal) + 0.02f;
        setColor (lit ? kColGoldBright : 0x3D424B, 1.0f);
        rt_->DrawLine (D2D1::Point2F (cx + std::cos (ang) * r1, cy + std::sin (ang) * r1),
                       D2D1::Point2F (cx + std::cos (ang) * r2, cy + std::sin (ang) * r2),
                       brush_, big ? 2.2f : 1.5f);
    }

    // Metallic cap
    setColor (big ? kColGoldMid : 0x2B3038, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_);
    setColor (big ? kColGoldBright : kColGoldDim, 0.9f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad, rad), brush_, big ? 2.2f : 1.5f);

    if (big)
    {
        setColor (0x1B1712, 0.9f);
        rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), rad - 9.0f, rad - 9.0f), brush_);
    }

    // Indicator needle
    const float ang = (-2.35619f + static_cast<float> (normVal) * 4.71239f) - 1.57079f;
    setColor (big ? kColAmberOled : kColGoldBright, 1.0f);
    rt_->DrawLine (D2D1::Point2F (cx + std::cos (ang) * (rad * 0.25f), cy + std::sin (ang) * (rad * 0.25f)),
                   D2D1::Point2F (cx + std::cos (ang) * (rad - 3.0f), cy + std::sin (ang) * (rad - 3.0f)),
                   brush_, big ? 3.2f : 2.3f);

    // Label below
    const float labelTop = cy + rad + (big ? 12.0f : 9.0f);
    const D2D1_RECT_F lRect = D2D1::RectF (c.rect.left - 8.0f, labelTop,
                                           c.rect.right + 8.0f, labelTop + 13.0f);
    drawText (c.label, lRect, fmtSmall_, kColTextMuted, 1.0f);

    char valBuf[32];
    const char* vStr = formatParamValue (c.paramId, normVal, valBuf, sizeof (valBuf), echoSync);
    const float valTop = labelTop + 13.0f;
    const D2D1_RECT_F vRect = D2D1::RectF (c.rect.left - 8.0f, valTop,
                                           c.rect.right + 8.0f, valTop + 14.0f);
    drawText (vStr, vRect, fmtValue_, big ? kColAmberOled : kColGoldBright, 0.95f);
}

//------------------------------------------------------------------------
void GoldenOrchidView::drawTapeReel (float cx, float cy, float radius, float angleRad, float glow)
{
    // Dark recessed well
    setColor (0x0C0D10, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius + 6.0f, radius + 6.0f), brush_);

    // Magnetic tape pack
    setColor (0x2A1E15, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius - 4.0f, radius - 4.0f), brush_);

    // Brushed gold rim
    setColor (kColGoldMid, 1.0f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius, radius), brush_, 3.0f);
    setColor (kColGoldBright, 0.65f + glow * 0.35f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), radius - 14.0f, radius - 14.0f), brush_, 1.5f);

    // 3 spinning flange spokes
    for (int s = 0; s < 3; ++s)
    {
        const float a = angleRad + static_cast<float> (s) * (kTwoPiF / 3.0f);
        const float x1 = cx + std::cos (a) * 16.0f;
        const float y1 = cy + std::sin (a) * 16.0f;
        const float x2 = cx + std::cos (a) * (radius - 6.0f);
        const float y2 = cy + std::sin (a) * (radius - 6.0f);
        setColor (kColGoldBright, 0.85f);
        rt_->DrawLine (D2D1::Point2F (x1, y1), D2D1::Point2F (x2, y2), brush_, 6.0f);
    }

    // Center hub spindle
    setColor (0x1B1D22, 1.0f);
    rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 14.0f, 14.0f), brush_);
    setColor (kColAmberOled, 0.45f + glow * 0.55f);
    rt_->DrawEllipse (D2D1::Ellipse (D2D1::Point2F (cx, cy), 8.0f, 8.0f), brush_, 2.0f);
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

    rt_->BeginDraw ();
    rt_->Clear (D2D1::ColorF (kColWalnutDark));

    // Outer walnut frame & champagne gold hairline bezel
    fillRoundRect (D2D1::RectF (8, 8, kWidth - 8, kHeight - 8), 14.0f, kColWalnutMid);
    fillRoundRect (D2D1::RectF (16, 14, kWidth - 16, kHeight - 14), 10.0f, kColPanelBg);
    strokeRoundRect (D2D1::RectF (16, 14, kWidth - 16, kHeight - 14), 10.0f, kColGoldMid, 1.8f);

    if (!controller_)
    {
        drawText ("GOLDEN ORCHID", D2D1::RectF (40, 260, kWidth - 40, 340), fmtTitle_, kColGoldBright, 1.0f);
        drawText ("Session closed", D2D1::RectF (40, 340, kWidth - 40, 380), fmtLabel_, kColTextMuted, 1.0f);
        const HRESULT hrIdle = rt_->EndDraw ();
        if (SUCCEEDED (hrIdle) && targetDc)
        {
            BitBlt (targetDc, 0, 0, kWidth, kHeight, memDc_, 0, 0, SRCCOPY);
        }
        return;
    }

    // Top Header accent bar
    fillRoundRect (D2D1::RectF (22, 18, kWidth - 22, 68), 8.0f, kColPanelRecess);
    drawText ("GOLDEN ORCHID", D2D1::RectF (36, 20, 290, 56), fmtTitle_, kColGoldBright, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);
    drawText ("HARMONIC SYNTH  •  TAPE ECHO", D2D1::RectF (38, 48, 290, 64), fmtSmall_, kColGoldMid, 0.85f, DWRITE_TEXT_ALIGNMENT_LEADING);

    // Preset Display box
    fillRoundRect (D2D1::RectF (354, 22, 556, 54), 5.0f, kColOledBg);
    strokeRoundRect (D2D1::RectF (354, 22, 556, 54), 5.0f, kColGoldDim, 1.0f);
    const int curPreset = normToStep (controller_->getParamNormalized (kPresetId), 23);
    char pTitle[64];
    std::snprintf (pTitle, sizeof (pTitle), "%02d  %s", curPreset + 1, getFactoryPresetName (curPreset));
    drawText (pTitle, D2D1::RectF (360, 22, 550, 54), fmtBtn_, kColAmberOled, 1.0f);

    // Stereo VU Meter (top right)
    fillRoundRect (D2D1::RectF (942, 24, 1082, 54), 4.0f, kColOledBg);
    strokeRoundRect (D2D1::RectF (942, 24, 1082, 54), 4.0f, kColGoldDim, 1.0f);
    const float vuW = 128.0f;
    const float pkL = std::isfinite (telemetry_.peakL) ? telemetry_.peakL : 0.0f;
    const float pkR = std::isfinite (telemetry_.peakR) ? telemetry_.peakR : 0.0f;
    const float lW = std::clamp (pkL * 1.15f, 0.0f, 1.0f) * vuW;
    const float rW = std::clamp (pkR * 1.15f, 0.0f, 1.0f) * vuW;
    fillRoundRect (D2D1::RectF (948, 30, 948 + vuW, 37), 2.0f, 0x22262C);
    fillRoundRect (D2D1::RectF (948, 41, 948 + vuW, 48), 2.0f, 0x22262C);
    fillRoundRect (D2D1::RectF (948, 30, 948 + lW, 37), 2.0f, pkL > 0.88f ? kColCoral : kColGoldBright);
    fillRoundRect (D2D1::RectF (948, 41, 948 + rW, 48), 2.0f, pkR > 0.88f ? kColCoral : kColMint);

    // Hero Bay Cards
    fillRoundRect (D2D1::RectF (22, 78, 294, 328), 8.0f, kColPanelRecess);
    strokeRoundRect (D2D1::RectF (22, 78, 294, 328), 8.0f, kColGoldDim, 1.0f);
    drawText ("CHORD MATRIX", D2D1::RectF (30, 82, 286, 100), fmtLabel_, kColGoldMid, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);

    fillRoundRect (D2D1::RectF (308, 78, 774, 328), 8.0f, kColPanelRecess);
    strokeRoundRect (D2D1::RectF (308, 78, 774, 328), 8.0f, kColGoldDim, 1.0f);

    // Retro Amber OLED Screen inside Center Bay
    fillRoundRect (D2D1::RectF (324, 92, 758, 210), 8.0f, kColOledBg);
    strokeRoundRect (D2D1::RectF (324, 92, 758, 210), 8.0f, kColGoldMid, 1.5f);
    const char* chordTxt = (telemetry_.chordName[0] != '\0') ? telemetry_.chordName : "---";
    drawText (chordTxt, D2D1::RectF (336, 104, 746, 162), fmtChord_, kColAmberOled, 1.0f);

    // Voiced note names under main chord readout
    char notesLine[96] = "Play a key or click the mini-keyboard";
    if (safeChordNotes > 0)
    {
        int pos = 0;
        for (int i = 0; i < safeChordNotes && pos < 80; ++i)
        {
            const int m = std::clamp<int> (telemetry_.chordNotes[i], 0, 127);
            const int wrote = std::snprintf (notesLine + pos, static_cast<size_t> (sizeof (notesLine) - pos),
                                             "%s%d  ", noteName (m % 12), (m / 12) - 1);
            if (wrote <= 0) break;
            pos = std::min<int> (pos + wrote, static_cast<int> (sizeof (notesLine) - 1));
        }
        notesLine[sizeof (notesLine) - 1] = '\0';
    }
    drawText (notesLine, D2D1::RectF (336, 160, 746, 182), fmtValue_, kColMint, 0.9f);

    const float safeBpm = std::isfinite (telemetry_.bpm) ? std::clamp (telemetry_.bpm, 40.0f, 240.0f) : 110.0f;
    const float safeEchoAct = std::isfinite (telemetry_.echoActivity) ? std::clamp (telemetry_.echoActivity, 0.0f, 1.0f) : 0.0f;
    char statusLine[96];
    std::snprintf (statusLine, sizeof (statusLine), "%s %s  •  %.0f BPM  •  %d VOICES  •  LOOP: %d ev",
                   noteName (normToStep (controller_->getParamNormalized (kKeyRootId), 11)),
                   scaleName (normToStep (controller_->getParamNormalized (kScaleId), 9)),
                   safeBpm, telemetry_.activeVoices, telemetry_.loopEventCount);
    drawText (statusLine, D2D1::RectF (336, 184, 746, 204), fmtSmall_, kColTextMuted, 0.9f);

    // Right Hero Bay: Voicing Dial & Performance
    fillRoundRect (D2D1::RectF (788, 78, 1098, 328), 8.0f, kColPanelRecess);
    strokeRoundRect (D2D1::RectF (788, 78, 1098, 328), 8.0f, kColGoldDim, 1.0f);

    // Lower Tab Console Background
    fillRoundRect (D2D1::RectF (22, 386, kWidth - 22, 658), 10.0f, kColPanelRecess);
    strokeRoundRect (D2D1::RectF (22, 386, kWidth - 22, 658), 10.0f, kColGoldDim, 1.2f);

    // Tab-specific decorative framing & live visualizers
    if (activeTab_ == 0)
    {
        strokeRoundRect (D2D1::RectF (32, 396, 652, 646), 8.0f, kColGoldDim, 1.0f, 0.6f);
        drawText ("POLYPHONIC SYNTH ENGINE (16 VOICES)", D2D1::RectF (42, 400, 320, 418), fmtSmall_, kColGoldBright, 0.9f, DWRITE_TEXT_ALIGNMENT_LEADING);
        strokeRoundRect (D2D1::RectF (668, 396, 1088, 646), 8.0f, kColGoldDim, 1.0f, 0.6f);
        drawText ("INDEPENDENT BASS ENGINE", D2D1::RectF (684, 400, 950, 418), fmtSmall_, kColGoldBright, 0.9f, DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    else if (activeTab_ == 1)
    {
        // Spinning dual magnetic tape reels window!
        fillRoundRect (D2D1::RectF (696, 406, 1082, 638), 10.0f, kColOledBg);
        strokeRoundRect (D2D1::RectF (696, 406, 1082, 638), 10.0f, kColGoldMid, 1.5f);
        drawText ("GOLDEN TAPE TRANSPORT", D2D1::RectF (712, 414, 1066, 434), fmtLabel_, kColAmberOled, 0.95f);

        // Moving magnetic tape ribbon between reels & pinch roller
        setColor (0x4A3423, 1.0f);
        rt_->DrawLine (D2D1::Point2F (782, 574), D2D1::Point2F (996, 574), brush_, 4.0f);
        rt_->DrawLine (D2D1::Point2F (736, 514), D2D1::Point2F (782, 574), brush_, 3.0f);
        rt_->DrawLine (D2D1::Point2F (1042, 514), D2D1::Point2F (996, 574), brush_, 3.0f);

        // 3 Tape Head LEDs
        for (int h = 0; h < 3; ++h)
        {
            const float hx = 838.0f + h * 50.0f;
            const bool echoOn = controller_->getParamNormalized (kEchoEnableId) >= 0.5;
            setColor (echoOn ? kColAmberOled : 0x3A3D44, 0.45f + safeEchoAct * 0.55f);
            rt_->FillEllipse (D2D1::Ellipse (D2D1::Point2F (hx, 574.0f), 6.0f, 6.0f), brush_);
            char hl[8];
            std::snprintf (hl, sizeof (hl), "H%d", h + 1);
            drawText (hl, D2D1::RectF (hx - 14, 586, hx + 14, 602), fmtSmall_, kColTextMuted, 1.0f);
        }

        drawTapeReel (794.0f, 512.0f, 56.0f, reelAngle_, safeEchoAct);
        drawTapeReel (984.0f, 512.0f, 56.0f, reelAngle_ * 0.96f, safeEchoAct);

        drawText ("REVERB (PLATE / SPRING)", D2D1::RectF (266, 540, 524, 556), fmtSmall_, kColGoldBright, 0.85f, DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    else if (activeTab_ == 2)
    {
        strokeRoundRect (D2D1::RectF (32, 396, 468, 646), 8.0f, kColGoldDim, 1.0f, 0.6f);
        drawText ("MIDI CHORD LOOPER", D2D1::RectF (44, 402, 260, 422), fmtLabel_, kColGoldBright, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);

        // Live Looper timeline progress bar
        fillRoundRect (D2D1::RectF (140, 564, 448, 594), 6.0f, kColOledBg);
        strokeRoundRect (D2D1::RectF (140, 564, 448, 594), 6.0f, kColGoldDim, 1.0f);
        const float lpProg = std::isfinite (telemetry_.loopProgress)
                                 ? std::clamp (telemetry_.loopProgress, 0.0f, 1.0f)
                                 : 0.0f;
        const UINT32 lCol = (telemetry_.loopState == 2) ? kColCoral
                          : (telemetry_.loopState == 3) ? kColAmberOled
                                                        : kColMint;
        fillRoundRect (D2D1::RectF (142, 566, 142 + lpProg * 304.0f, 592), 4.0f, lCol, 0.78f);
        char lInfo[64];
        static constexpr const char* lNames[4] = {"STOPPED", "PLAYING", "RECORDING", "OVERDUB"};
        std::snprintf (lInfo, sizeof (lInfo), "%s  •  %d CHORDS  •  UNDO: %d",
                       lNames[telemetry_.loopState & 3], telemetry_.loopEventCount, telemetry_.loopUndoDepth);
        drawText (lInfo, D2D1::RectF (142, 564, 446, 594), fmtSmall_, kColTextLight, 1.0f);

        // Drum Machine panel + pattern name readout + 16-step LED matrix
        strokeRoundRect (D2D1::RectF (492, 396, 1088, 646), 8.0f, kColGoldDim, 1.0f, 0.6f);
        drawText ("DRUM MACHINE (20 GROOVES)", D2D1::RectF (512, 402, 820, 422), fmtLabel_, kColGoldBright, 1.0f, DWRITE_TEXT_ALIGNMENT_LEADING);

        fillRoundRect (D2D1::RectF (654, 432, 820, 466), 5.0f, kColOledBg);
        strokeRoundRect (D2D1::RectF (654, 432, 820, 466), 5.0f, kColGoldDim, 1.0f);
        drawText (DrumSequencer::patternName (normToStep (controller_->getParamNormalized (kDrumPatternId), 19)),
                  D2D1::RectF (658, 432, 816, 466), fmtBtn_, kColAmberOled, 1.0f);

        // Live 16-step glowing sequencer LEDs
        for (int s = 0; s < 16; ++s)
        {
            const float lx = 516.0f + s * 34.5f;
            const bool isCur = (telemetry_.drumRunning != 0 && telemetry_.activeDrumStep == s);
            const bool isBeat = ((s & 3) == 0);
            fillRoundRect (D2D1::RectF (lx, 600, lx + 28, 628), 4.0f,
                           isCur ? kColAmberOled : (isBeat ? 0x2B3038 : 0x1E2228));
            strokeRoundRect (D2D1::RectF (lx, 600, lx + 28, 628), 4.0f,
                             isCur ? kColGoldBright : kColGoldDim, 1.0f, 0.6f);
            char sn[4];
            std::snprintf (sn, sizeof (sn), "%d", s + 1);
            drawText (sn, D2D1::RectF (lx, 600, lx + 28, 628), fmtSmall_,
                      isCur ? 0x111317 : kColTextMuted, 1.0f);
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
                fillRoundRect (c.rect, 5.0f, on ? kColGoldMid : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, on ? kColGoldBright : kColGoldDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, on ? 0x14120F : kColTextMuted, 1.0f);
                break;
            }

            case CtrlKind::ActionBtn:
            {
                bool active = false;
                if (c.paramId == kLoopStateId) active = ((telemetry_.loopState & 3u) == static_cast<uint8_t> (c.extra));
                fillRoundRect (c.rect, 5.0f, active ? (c.extra == 2 ? kColCoral : kColGoldMid) : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, active ? kColGoldBright : kColGoldDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, active ? 0x12100D : kColTextLight, 1.0f);
                break;
            }

            case CtrlKind::TabBtn:
            {
                const bool sel = (activeTab_ == c.extra);
                fillRoundRect (c.rect, 6.0f, sel ? kColGoldMid : kColBtnBg);
                strokeRoundRect (c.rect, 6.0f, sel ? kColGoldBright : kColGoldDim, 1.3f);
                drawText (c.label, c.rect, fmtBtn_, sel ? 0x14110D : kColTextMuted, 1.0f);
                break;
            }

            case CtrlKind::CycleBtn:
            {
                char vBuf[32];
                const char* vTxt = formatParamValue (c.paramId, val, vBuf, sizeof (vBuf));
                fillRoundRect (c.rect, 5.0f, kColOledBg);
                strokeRoundRect (c.rect, 5.0f, kColGoldDim, 1.2f);
                drawText (vTxt, c.rect, fmtBtn_, kColGoldBright, 1.0f);
                break;
            }

            case CtrlKind::ChordQualBtn:
            {
                const bool sel = (normToStep (val, 6) == c.extra);
                fillRoundRect (c.rect, 5.0f, sel ? kColGoldMid : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, sel ? kColGoldBright : kColGoldDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, sel ? 0x14110D : kColTextLight, 1.0f);
                break;
            }

            case CtrlKind::ExtToggleBtn:
            {
                const bool on = val >= 0.5;
                fillRoundRect (c.rect, 5.0f, on ? kColMint : kColBtnBg);
                strokeRoundRect (c.rect, 5.0f, on ? 0x8EF0D6 : kColGoldDim, 1.2f);
                drawText (c.label, c.rect, fmtBtn_, on ? 0x0C1A16 : kColTextLight, 1.0f);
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
                if (isRoot) fillCol = kColAmberOled;
                else if (isChordTone) fillCol = kColMint;
                else if (pressedKey_ == c.extra) fillCol = kColGoldBright;

                fillRoundRect (c.rect, 4.0f, fillCol);
                strokeRoundRect (c.rect, 4.0f, kColGoldDim, 1.0f);
                const D2D1_RECT_F kr = D2D1::RectF (c.rect.left, c.rect.bottom - 20.0f, c.rect.right, c.rect.bottom - 2.0f);
                drawText (c.label, kr, fmtSmall_, c.isBlackKey && !isChordTone && !isRoot ? kColTextMuted : 0x1A1814, 1.0f);
                break;
            }

            case CtrlKind::PresetCard:
            {
                const int curP = normToStep (controller_->getParamNormalized (kPresetId), 23);
                const bool sel = (curP == c.extra);
                fillRoundRect (c.rect, 6.0f, sel ? kColGoldMid : kColBtnBg);
                strokeRoundRect (c.rect, 6.0f, sel ? kColGoldBright : kColGoldDim, 1.2f);
                drawText (c.label, D2D1::RectF (c.rect.left + 6, c.rect.top + 4, c.rect.right - 6, c.rect.top + 26),
                          fmtBtn_, sel ? 0x14110D : kColTextLight, 1.0f);
                drawText (getFactoryPreset (c.extra).category,
                          D2D1::RectF (c.rect.left + 6, c.rect.top + 25, c.rect.right - 6, c.rect.bottom - 4),
                          fmtSmall_, sel ? 0x2B2111 : kColGoldMid, 0.95f);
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
