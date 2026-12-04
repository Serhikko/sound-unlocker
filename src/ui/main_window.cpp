#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>

#include "main_window.hpp"
#include "../resource.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace soundunlocker {

namespace {

constexpr int kBaseWidthDip = 456;
constexpr int kBaseHeightDip = 700;

constexpr UINT_PTR kTimerRender = 1;
constexpr UINT_PTR kTimerEqApoFlush = 2;

constexpr int kHotkeyUp = 101;
constexpr int kHotkeyDown = 102;
constexpr int kHotkeyReset = 103;
constexpr int kHotkeyToggle = 104;

// Tray menu command IDs
constexpr UINT kTrayCmdOpen = 2001;
constexpr UINT kTrayCmdToggle = 2002;
constexpr UINT kTrayCmdPreset100 = 2010;
constexpr UINT kTrayCmdPreset150 = 2011;
constexpr UINT kTrayCmdPreset200 = 2012;
constexpr UINT kTrayCmdPreset300 = 2013;
constexpr UINT kTrayCmdPreset450 = 2014;
constexpr UINT kTrayCmdPreset600 = 2015;
constexpr UINT kTrayCmdExit = 2099;

// Click region IDs
enum ClickId {
    kClickNone = 0,
    kClickPowerToggle = 1,
    kClickStatusBadge = 2,
    kClickTab = 3,
    kClickBoostPreset = 4,
    kClickLimiterMode = 5,
    kClickMasterMute = 6,
    kClickTestSound = 7,
    kClickEqPreset = 8,
    kClickEqReset = 9,
    kClickRefreshMixer = 10,
    kClickSessionMute = 11,
    kClickEngineMode = 12,
    kClickInstallEqApoWinget = 13,
    kClickDownloadEqApo = 14,
    kClickFixPermissions = 15,
    kClickInstallVst = 16,
    kClickOpenConfigurator = 17,
    kClickRefreshStatus = 18,
    kClickToggleUseVst = 19,
    kClickCycleVcInput = 20,
    kClickCycleVcOutput = 21,
    kClickToggleVcRouter = 22,
    kClickDownloadVbCable = 23,
    kClickToggleStartWin = 24,
    kClickToggleMinTray = 25,
    kClickToggleResetExit = 26,
    kClickToggleHotkeys = 27,
    kClickToggleSafeCap = 28,
    kClickOpenWinSound = 29,
};

inline D2D1_COLOR_F rgba(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) {
    return D2D1::ColorF(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

inline D2D1_COLOR_F lerpColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return D2D1::ColorF(
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t);
}

inline bool ptInRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

template <typename T>
void safeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

std::wstring truncateText(const std::wstring& s, size_t maxChars) {
    if (s.size() <= maxChars) return s;
    if (maxChars <= 3) return s.substr(0, maxChars);
    return s.substr(0, maxChars - 1) + L"\u2026";
}

// Color theme palette
const D2D1_COLOR_F kColBg         = rgba(12, 14, 20);
const D2D1_COLOR_F kColCard       = rgba(21, 25, 36);
const D2D1_COLOR_F kColCardHover  = rgba(29, 35, 50);
const D2D1_COLOR_F kColBorder     = rgba(38, 46, 66);
const D2D1_COLOR_F kColText       = rgba(241, 245, 249);
const D2D1_COLOR_F kColTextMuted  = rgba(148, 163, 184);
const D2D1_COLOR_F kColTextDim    = rgba(100, 116, 139);
const D2D1_COLOR_F kColTrackBg    = rgba(30, 36, 52);
const D2D1_COLOR_F kColGreen      = rgba(16, 185, 129);
const D2D1_COLOR_F kColCyan       = rgba(34, 211, 238);
const D2D1_COLOR_F kColBlue       = rgba(56, 189, 248);
const D2D1_COLOR_F kColViolet     = rgba(168, 85, 247);
const D2D1_COLOR_F kColAmber      = rgba(245, 158, 11);
const D2D1_COLOR_F kColRed        = rgba(239, 68, 68);

} // namespace

MainWindow::MainWindow() = default;

MainWindow::~MainWindow() {
    unregisterHotkeys();
    removeTrayIcon();
    wasapi_.stopVirtualCableRouter();
    wasapi_.stopMeter();
    discardRenderTarget();
    safeRelease(fontTitle_);
    safeRelease(fontHero_);
    safeRelease(fontHeading_);
    safeRelease(fontBody_);
    safeRelease(fontBodyBold_);
    safeRelease(fontSmall_);
    safeRelease(fontSmallCenter_);
    safeRelease(fontHeroCenter_);
    safeRelease(dwFactory_);
    safeRelease(d2dFactory_);
}

bool MainWindow::initD2D() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2dFactory_))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dwFactory_)))) {
        return false;
    }

    auto makeFmt = [&](IDWriteTextFormat** out, float size, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING) {
        if (FAILED(dwFactory_->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", out))) {
            return false;
        }
        (*out)->SetTextAlignment(align);
        (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return true;
    };

    return makeFmt(&fontTitle_, 17.5f, DWRITE_FONT_WEIGHT_BOLD) &&
           makeFmt(&fontHero_, 48.0f, DWRITE_FONT_WEIGHT_BOLD) &&
           makeFmt(&fontHeroCenter_, 52.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER) &&
           makeFmt(&fontHeading_, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD) &&
           makeFmt(&fontBody_, 13.0f, DWRITE_FONT_WEIGHT_NORMAL) &&
           makeFmt(&fontBodyBold_, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD) &&
           makeFmt(&fontSmall_, 11.5f, DWRITE_FONT_WEIGHT_NORMAL) &&
           makeFmt(&fontSmallCenter_, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
}

bool MainWindow::ensureRenderTarget() {
    if (rt_) return true;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(std::max<LONG>(1, rc.right - rc.left), std::max<LONG>(1, rc.bottom - rc.top));
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
    props.dpiX = static_cast<float>(dpi_);
    props.dpiY = static_cast<float>(dpi_);
    if (FAILED(d2dFactory_->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(hwnd_, sz), &rt_))) {
        return false;
    }
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    if (FAILED(rt_->CreateSolidColorBrush(kColText, &brush_))) {
        discardRenderTarget();
        return false;
    }
    return true;
}

void MainWindow::discardRenderTarget() {
    safeRelease(brush_);
    safeRelease(rt_);
}

bool MainWindow::create(HINSTANCE hInst, bool startMinimized) {
    hInst_ = hInst;
    loadSettings(settings_);
    if (settings_.safeMaxCap300 && settings_.dsp.boostPercent > 300.0f) {
        settings_.dsp.boostPercent = 300.0f;
    }
    startWithWindows_ = isStartWithWindowsEnabled();

    if (!initD2D()) {
        MessageBoxW(nullptr, L"Failed to initialize Direct2D graphics.", L"SoundUnlocker", MB_ICONERROR);
        return false;
    }

    appIcon_ = static_cast<HICON>(LoadImageW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    HICON smallIcon = static_cast<HICON>(LoadImageW(hInst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR));
    if (!appIcon_) appIcon_ = LoadIconW(nullptr, IDI_APPLICATION);
    if (!smallIcon) smallIcon = appIcon_;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::staticWndProc;
    wc.hInstance = hInst_;
    wc.hIcon = appIcon_;
    wc.hIconSm = smallIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;
    if (!RegisterClassExW(&wc)) return false;

    // Query primary monitor DPI
    HDC screenDc = GetDC(nullptr);
    dpi_ = static_cast<UINT>(GetDeviceCaps(screenDc, LOGPIXELSX));
    ReleaseDC(nullptr, screenDc);
    if (dpi_ < 96) dpi_ = 96;

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr{ 0, 0, static_cast<LONG>(kBaseWidthDip * dpiScale()), static_cast<LONG>(kBaseHeightDip * dpiScale()) };
    AdjustWindowRectEx(&wr, style, FALSE, 0);

    // Position neatly in lower-right work area (or centered if smaller)
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int winW = wr.right - wr.left;
    const int winH = wr.bottom - wr.top;
    int posX = workArea.right - winW - 24;
    int posY = workArea.bottom - winH - 24;
    if (posX < workArea.left) posX = workArea.left + 20;
    if (posY < workArea.top) posY = workArea.top + 20;

    hwnd_ = CreateWindowExW(
        0,
        kWindowClassName,
        L"SoundUnlocker — Windows 600% Audio Booster",
        style,
        posX, posY, winW, winH,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) return false;

    // Enable Windows 10/11 dark titlebar + rounded corners
    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));
    DwmSetWindowAttribute(hwnd_, 19 /* older Win10 dark mode attr */, &darkMode, sizeof(darkMode));
    DWORD cornerPref = 2 /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));

    addTrayIcon();
    if (settings_.globalHotkeys) {
        registerHotkeys();
    }

    // Initialize audio backends
    eqStatus_ = eqApo_.detect();
    refreshDevicesAndSessions();
    wasapi_.startMeter();
    wasapi_.updateDspParams(settings_.dsp);

    // Auto-select smart Virtual Cable defaults if not chosen yet
    if (settings_.vcInputDeviceId.empty()) {
        for (const auto& d : captureDevices_) {
            if (d.isVirtualCable) { settings_.vcInputDeviceId = d.id; break; }
        }
        if (settings_.vcInputDeviceId.empty() && !captureDevices_.empty()) {
            settings_.vcInputDeviceId = captureDevices_[0].id;
        }
    }
    if (settings_.vcOutputDeviceId.empty()) {
        for (const auto& d : renderDevices_) {
            if (!d.isVirtualCable && d.isDefault) { settings_.vcOutputDeviceId = d.id; break; }
        }
        if (settings_.vcOutputDeviceId.empty()) {
            for (const auto& d : renderDevices_) {
                if (!d.isVirtualCable) { settings_.vcOutputDeviceId = d.id; break; }
            }
        }
    }

    if (settings_.engineMode == EngineMode::EqualizerApo && eqStatus_.installed && eqStatus_.configWritable) {
        eqApo_.apply(settings_.dsp, settings_.useVstLimiterInEqApo, &eqApoUsingVst_);
    }

    updateTrayTooltip();
    SetTimer(hwnd_, kTimerRender, 16, nullptr);

    if (!startMinimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    }
    return true;
}

int MainWindow::runMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK MainWindow::staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) return self->handleMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd_, &ps);
            render();
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_SIZE:
            if (rt_) {
                rt_->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
            }
            return 0;

        case WM_TIMER:
            if (wParam == kTimerRender) {
                refreshAudioState();
                if (IsWindowVisible(hwnd_)) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            } else if (wParam == kTimerEqApoFlush) {
                KillTimer(hwnd_, kTimerEqApoFlush);
                if (eqApoDirty_) {
                    eqApoDirty_ = false;
                    if (settings_.engineMode == EngineMode::EqualizerApo) {
                        eqApo_.apply(settings_.dsp, settings_.useVstLimiterInEqApo, &eqApoUsingVst_);
                    }
                    lastEqApoWriteMs_ = GetTickCount64();
                }
            }
            return 0;

        case WM_LBUTTONDOWN: {
            SetCapture(hwnd_);
            onMouseDown(pxToDip(GET_X_LPARAM(lParam)), pxToDip(GET_Y_LPARAM(lParam)));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!trackingMouse_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                trackingMouse_ = true;
            }
            onMouseMove(pxToDip(GET_X_LPARAM(lParam)), pxToDip(GET_Y_LPARAM(lParam)));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSELEAVE: {
            trackingMouse_ = false;
            hoverX_ = -1.0f;
            hoverY_ = -1.0f;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (GetCapture() == hwnd_) ReleaseCapture();
            onMouseUp(pxToDip(GET_X_LPARAM(lParam)), pxToDip(GET_Y_LPARAM(lParam)));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(hwnd_, &pt);
            onMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam), pxToDip(pt.x), pxToDip(pt.y));
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_HOTKEY: {
            const float cap = maxAllowedBoost();
            if (wParam == kHotkeyUp) {
                settings_.dsp.enabled = true;
                settings_.dsp.boostPercent = std::min(cap, settings_.dsp.boostPercent + 25.0f);
                applyAudioParams(true);
            } else if (wParam == kHotkeyDown) {
                settings_.dsp.boostPercent = std::max(0.0f, settings_.dsp.boostPercent - 25.0f);
                applyAudioParams(true);
            } else if (wParam == kHotkeyReset) {
                settings_.dsp.boostPercent = 100.0f;
                applyAudioParams(true);
            } else if (wParam == kHotkeyToggle) {
                settings_.dsp.enabled = !settings_.dsp.enabled;
                applyAudioParams(true);
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_APP_TRAY: {
            const UINT trayMsg = LOWORD(lParam);
            if (trayMsg == WM_LBUTTONUP || trayMsg == WM_LBUTTONDBLCLK) {
                if (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
                    ShowWindow(hwnd_, SW_HIDE);
                } else {
                    showAndFocusWindow();
                }
            } else if (trayMsg == WM_RBUTTONUP || trayMsg == WM_CONTEXTMENU) {
                showTrayMenu();
            }
            return 0;
        }

        case WM_APP_SHOW_WINDOW:
            showAndFocusWindow();
            return 0;

        case WM_COMMAND: {
            const UINT cmd = LOWORD(wParam);
            if (cmd == kTrayCmdOpen) {
                showAndFocusWindow();
            } else if (cmd == kTrayCmdToggle) {
                settings_.dsp.enabled = !settings_.dsp.enabled;
                applyAudioParams(true);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (cmd >= kTrayCmdPreset100 && cmd <= kTrayCmdPreset600) {
                static const float kVals[] = { 100.f, 150.f, 200.f, 300.f, 450.f, 600.f };
                settings_.dsp.enabled = true;
                settings_.dsp.boostPercent = std::min(maxAllowedBoost(), kVals[cmd - kTrayCmdPreset100]);
                applyAudioParams(true);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else if (cmd == kTrayCmdExit) {
                exiting_ = true;
                DestroyWindow(hwnd_);
            }
            return 0;
        }

        case WM_CLOSE:
            if (!exiting_ && settings_.minimizeToTray) {
                ShowWindow(hwnd_, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd_, kTimerRender);
            KillTimer(hwnd_, kTimerEqApoFlush);
            saveSettings(settings_);
            if (settings_.resetOnExit && eqStatus_.installed && eqStatus_.configWritable) {
                eqApo_.deactivate();
            }
            wasapi_.stopVirtualCableRouter();
            wasapi_.stopMeter();
            removeTrayIcon();
            unregisterHotkeys();
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

void MainWindow::showAndFocusWindow() {
    eqStatus_ = eqApo_.detect();
    refreshDevicesAndSessions();
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::addTrayIcon() {
    if (trayAdded_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = appIcon_;
    wcscpy_s(nid.szTip, L"SoundUnlocker — 100%");
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        trayAdded_ = true;
    }
}

void MainWindow::removeTrayIcon() {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void MainWindow::updateTrayTooltip() {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_TIP;
    wchar_t tip[128];
    if (!settings_.dsp.enabled) {
        swprintf_s(tip, L"SoundUnlocker — Bypassed (100%%)");
    } else {
        swprintf_s(tip, L"SoundUnlocker — %.0f%% (%+.1f dB)", settings_.dsp.boostPercent, boostPercentToDb(settings_.dsp.boostPercent));
    }
    wcscpy_s(nid.szTip, tip);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void MainWindow::showTrayMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING | (settings_.dsp.enabled ? MF_CHECKED : 0), kTrayCmdToggle,
        settings_.dsp.enabled ? L"Boost Enabled (Click to Bypass)" : L"Boost Bypassed (Click to Enable)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    struct PresetItem { UINT id; float pct; const wchar_t* label; };
    const PresetItem items[] = {
        { kTrayCmdPreset100, 100.f, L"100%  (Normal Windows)" },
        { kTrayCmdPreset150, 150.f, L"150%  (+3.5 dB)" },
        { kTrayCmdPreset200, 200.f, L"200%  (+6.0 dB)" },
        { kTrayCmdPreset300, 300.f, L"300%  (+9.5 dB)" },
        { kTrayCmdPreset450, 450.f, L"450%  (+13.1 dB)" },
        { kTrayCmdPreset600, 600.f, L"600%  (+15.6 dB MAX)" },
    };
    const float cap = maxAllowedBoost();
    for (const auto& it : items) {
        UINT flags = MF_STRING;
        if (it.pct > cap + 0.1f) flags |= MF_GRAYED;
        if (std::fabs(settings_.dsp.boostPercent - it.pct) < 2.0f) flags |= MF_CHECKED;
        AppendMenuW(menu, flags, it.id, it.label);
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayCmdOpen, L"Open SoundUnlocker");
    AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void MainWindow::registerHotkeys() {
    RegisterHotKey(hwnd_, kHotkeyUp, MOD_CONTROL | MOD_ALT, VK_UP);
    RegisterHotKey(hwnd_, kHotkeyDown, MOD_CONTROL | MOD_ALT, VK_DOWN);
    RegisterHotKey(hwnd_, kHotkeyReset, MOD_CONTROL | MOD_ALT, '0');
    RegisterHotKey(hwnd_, kHotkeyToggle, MOD_CONTROL | MOD_ALT, 'B');
}

void MainWindow::unregisterHotkeys() {
    UnregisterHotKey(hwnd_, kHotkeyUp);
    UnregisterHotKey(hwnd_, kHotkeyDown);
    UnregisterHotKey(hwnd_, kHotkeyReset);
    UnregisterHotKey(hwnd_, kHotkeyToggle);
}

void MainWindow::scheduleEqApoFlush() {
    eqApoDirty_ = true;
    const ULONGLONG now = GetTickCount64();
    if (now - lastEqApoWriteMs_ >= 85) {
        eqApoDirty_ = false;
        eqApo_.apply(settings_.dsp, settings_.useVstLimiterInEqApo, &eqApoUsingVst_);
        lastEqApoWriteMs_ = now;
    } else {
        SetTimer(hwnd_, kTimerEqApoFlush, 80, nullptr);
    }
}

void MainWindow::applyAudioParams(bool immediateEqApo) {
    settings_.dsp.boostPercent = std::clamp(settings_.dsp.boostPercent, 0.0f, maxAllowedBoost());
    wasapi_.updateDspParams(settings_.dsp);

    if (settings_.engineMode == EngineMode::EqualizerApo) {
        if (immediateEqApo) {
            KillTimer(hwnd_, kTimerEqApoFlush);
            eqApoDirty_ = false;
            eqApo_.apply(settings_.dsp, settings_.useVstLimiterInEqApo, &eqApoUsingVst_);
            lastEqApoWriteMs_ = GetTickCount64();
        } else {
            scheduleEqApoFlush();
        }
    }

    updateTrayTooltip();
    if (immediateEqApo) {
        saveSettings(settings_);
    }
}

void MainWindow::refreshDevicesAndSessions() {
    captureDevices_ = wasapi_.listCaptureDevices();
    renderDevices_ = wasapi_.listRenderDevices();
    sessions_ = wasapi_.listAudioSessions();
    wasapi_.getMasterVolume(masterVol01_, masterMuted_);
}

void MainWindow::refreshAudioState() {
    LiveMeterSnapshot snap = wasapi_.getMeterSnapshot();

    // Smooth visual VU ballistics (instant rise, silky decay)
    smoothPeakL_ = (snap.peakL > smoothPeakL_) ? snap.peakL : (smoothPeakL_ * 0.86f);
    smoothPeakR_ = (snap.peakR > smoothPeakR_) ? snap.peakR : (smoothPeakR_ * 0.86f);
    holdPeakL_ = (snap.peakL > holdPeakL_) ? snap.peakL : std::max(0.0f, holdPeakL_ - 0.012f);
    holdPeakR_ = (snap.peakR > holdPeakR_) ? snap.peakR : std::max(0.0f, holdPeakR_ - 0.012f);
    smoothGrDb_ = (snap.gainReductionDb < smoothGrDb_) ? snap.gainReductionDb : (smoothGrDb_ * 0.88f);
    liveClipping_ = snap.clipping;
    if (!snap.activeDefaultDevice.empty()) {
        activeDeviceName_ = snap.activeDefaultDevice;
    }

    // Periodically sync Windows master volume & per-app mixer (~2x/sec)
    if (++tickCounter_ >= 30) {
        tickCounter_ = 0;
        if (dragTarget_ != DragTarget::MasterVolSlider) {
            wasapi_.getMasterVolume(masterVol01_, masterMuted_);
        }
        if (activeTab_ == 1 && dragTarget_ != DragTarget::AppSessionSlider) {
            sessions_ = wasapi_.listAudioSessions();
        }
    }
}

D2D1_COLOR_F MainWindow::getBoostAccentColor(float pct) const {
    if (!settings_.dsp.enabled) return kColTextDim;
    if (pct <= 100.0f) return kColCyan;
    if (pct <= 250.0f) return lerpColor(kColCyan, kColViolet, (pct - 100.0f) / 150.0f);
    if (pct <= 450.0f) return lerpColor(kColViolet, kColAmber, (pct - 250.0f) / 200.0f);
    return lerpColor(kColAmber, kColRed, (pct - 450.0f) / 150.0f);
}

void MainWindow::drawCard(const D2D1_RECT_F& r, float radius) {
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, radius, radius);
    brush_->SetColor(kColCard);
    rt_->FillRoundedRectangle(rr, brush_);
    brush_->SetColor(kColBorder);
    rt_->DrawRoundedRectangle(rr, brush_, 1.0f);
}

void MainWindow::drawText(const std::wstring& text, const D2D1_RECT_F& r, IDWriteTextFormat* fmt, const D2D1_COLOR_F& color) {
    brush_->SetColor(color);
    rt_->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmt, r, brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void MainWindow::drawPillButton(const D2D1_RECT_F& r, const std::wstring& label, bool active, bool accent, int id, int param, bool disabled) {
    const bool hovered = !disabled && ptInRect(r, hoverX_, hoverY_);
    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 8.0f, 8.0f);

    D2D1_COLOR_F fill = kColTrackBg;
    D2D1_COLOR_F border = kColBorder;
    D2D1_COLOR_F txt = kColTextMuted;

    if (disabled) {
        fill = rgba(22, 26, 36);
        border = rgba(30, 36, 50);
        txt = rgba(70, 82, 102);
    } else if (active) {
        D2D1_COLOR_F ac = accent ? getBoostAccentColor(settings_.dsp.boostPercent) : kColBlue;
        fill = D2D1::ColorF(ac.r, ac.g, ac.b, 0.22f);
        border = ac;
        txt = kColText;
    } else if (hovered) {
        fill = kColCardHover;
        border = rgba(72, 86, 118);
        txt = kColText;
    }

    brush_->SetColor(fill);
    rt_->FillRoundedRectangle(rr, brush_);
    brush_->SetColor(border);
    rt_->DrawRoundedRectangle(rr, brush_, active ? 1.4f : 1.0f);
    drawText(label, r, fontSmallCenter_, txt);

    if (!disabled && id != kClickNone) {
        clickRegions_.push_back({ r, id, param });
    }
}

void MainWindow::drawToggleSwitch(float x, float y, bool on, int id, int param) {
    const D2D1_RECT_F r = D2D1::RectF(x, y, x + 42.0f, y + 22.0f);
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 11.0f, 11.0f);
    brush_->SetColor(on ? kColGreen : rgba(48, 56, 76));
    rt_->FillRoundedRectangle(rr, brush_);

    const float knobX = on ? (x + 31.0f) : (x + 11.0f);
    brush_->SetColor(kColText);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(knobX, y + 11.0f), 8.0f, 8.0f), brush_);

    clickRegions_.push_back({ r, id, param });
}

void MainWindow::drawHorizontalSlider(
    const D2D1_RECT_F& trackRect,
    float normVal,
    const D2D1_COLOR_F& accentColor,
    bool drawUnityNotch,
    float unityNorm,
    const D2D1_COLOR_F* gradientEnd) {

    normVal = std::clamp(normVal, 0.0f, 1.0f);
    const float midY = (trackRect.top + trackRect.bottom) * 0.5f;
    const float trackH = 7.0f;
    const float w = trackRect.right - trackRect.left;

    // Track background
    D2D1_RECT_F bg = D2D1::RectF(trackRect.left, midY - trackH * 0.5f, trackRect.right, midY + trackH * 0.5f);
    brush_->SetColor(kColTrackBg);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(bg, 3.5f, 3.5f), brush_);

    // Active fill
    const float fillW = std::max(0.0f, w * normVal);
    if (fillW > 1.0f) {
        D2D1_RECT_F fill = D2D1::RectF(trackRect.left, bg.top, trackRect.left + fillW, bg.bottom);
        if (gradientEnd) {
            D2D1_GRADIENT_STOP stops[2] = {
                { 0.0f, accentColor },
                { 1.0f, *gradientEnd }
            };
            ID2D1GradientStopCollection* stopCol = nullptr;
            ID2D1LinearGradientBrush* gradBrush = nullptr;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, &stopCol))) {
                if (SUCCEEDED(rt_->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(trackRect.left, midY), D2D1::Point2F(trackRect.right, midY)),
                        stopCol,
                        &gradBrush))) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(fill, 3.5f, 3.5f), gradBrush);
                    gradBrush->Release();
                }
                stopCol->Release();
            }
        } else {
            brush_->SetColor(accentColor);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(fill, 3.5f, 3.5f), brush_);
        }
    }

    // Unity detent notch (e.g. 100% on Boost slider or 0 dB on EQ slider)
    if (drawUnityNotch) {
        const float nx = trackRect.left + w * std::clamp(unityNorm, 0.0f, 1.0f);
        brush_->SetColor(rgba(226, 232, 240, 0.55f));
        rt_->DrawLine(D2D1::Point2F(nx, midY - 8.5f), D2D1::Point2F(nx, midY + 8.5f), brush_, 1.5f);
    }

    // Glowing thumb
    const float thumbX = trackRect.left + fillW;
    D2D1_COLOR_F thumbColor = gradientEnd ? lerpColor(accentColor, *gradientEnd, normVal) : accentColor;
    brush_->SetColor(D2D1::ColorF(thumbColor.r, thumbColor.g, thumbColor.b, 0.25f));
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, midY), 12.5f, 12.5f), brush_);

    brush_->SetColor(kColText);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, midY), 8.0f, 8.0f), brush_);

    brush_->SetColor(thumbColor);
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, midY), 8.0f, 8.0f), brush_, 2.2f);
}

void MainWindow::drawHeader(float w) {
    // Emblem circle
    const D2D1_COLOR_F accent = getBoostAccentColor(settings_.dsp.boostPercent);
    brush_->SetColor(D2D1::ColorF(accent.r, accent.g, accent.b, 0.18f));
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(34.0f, 32.0f), 17.0f, 17.0f), brush_);
    brush_->SetColor(accent);
    rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(34.0f, 32.0f), 17.0f, 17.0f), brush_, 1.6f);

    // Mini speaker + waves icon inside emblem
    brush_->SetColor(kColText);
    rt_->FillRectangle(D2D1::RectF(25.0f, 29.0f, 29.0f, 35.0f), brush_);
    D2D1_POINT_2F tri[3] = { {29.f, 29.f}, {35.f, 24.f}, {35.f, 40.f} };
    rt_->DrawLine(tri[0], tri[1], brush_, 1.8f);
    rt_->DrawLine(tri[1], tri[2], brush_, 1.8f);
    rt_->DrawLine(D2D1::Point2F(29.f, 35.f), tri[2], brush_, 1.8f);
    brush_->SetColor(accent);
    rt_->DrawLine(D2D1::Point2F(38.5f, 28.0f), D2D1::Point2F(40.5f, 32.0f), brush_, 1.7f);
    rt_->DrawLine(D2D1::Point2F(40.5f, 32.0f), D2D1::Point2F(38.5f, 36.0f), brush_, 1.7f);

    // Title
    drawText(L"SoundUnlocker", D2D1::RectF(60.0f, 12.0f, 260.0f, 34.0f), fontTitle_, kColText);

    // Live Engine Status Pill (clickable -> Engine tab)
    std::wstring statusText;
    D2D1_COLOR_F dotColor = kColAmber;
    if (settings_.engineMode == EngineMode::VirtualCable) {
        if (wasapi_.isVirtualCableRouterRunning()) {
            statusText = L"System Boost Active (Virtual Cable)";
            dotColor = kColCyan;
        } else {
            statusText = L"Virtual Cable Stopped \u2022 Click to Start";
            dotColor = kColAmber;
        }
    } else {
        if (eqStatus_.installed && eqStatus_.configWritable && eqStatus_.devicesConfigured) {
            statusText = eqApoUsingVst_
                ? L"System Boost Ready (EQ APO + Limiter)"
                : L"System Boost Ready (Equalizer APO)";
            dotColor = kColGreen;
        } else if (eqStatus_.installed) {
            statusText = L"EQ APO Needs Config \u2022 Click Setup";
            dotColor = kColAmber;
        } else {
            statusText = L"Setup Required for >100% \u2022 Click Here";
            dotColor = kColAmber;
        }
    }

    D2D1_RECT_F badgeRect = D2D1::RectF(59.0f, 35.0f, w - 102.0f, 54.0f);
    brush_->SetColor(dotColor);
    rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(65.0f, 44.5f), 3.6f, 3.6f), brush_);
    drawText(statusText, D2D1::RectF(74.0f, 35.0f, w - 102.0f, 54.0f), fontSmall_, dotColor);
    clickRegions_.push_back({ badgeRect, kClickStatusBadge, 0 });

    // Master Power Pill Button (top-right)
    D2D1_RECT_F pwrRect = D2D1::RectF(w - 92.0f, 16.0f, w - 18.0f, 48.0f);
    const bool pwrOn = settings_.dsp.enabled;
    const bool pwrHover = ptInRect(pwrRect, hoverX_, hoverY_);
    D2D1_ROUNDED_RECT pwrRR = D2D1::RoundedRect(pwrRect, 16.0f, 16.0f);
    brush_->SetColor(pwrOn
        ? D2D1::ColorF(accent.r, accent.g, accent.b, pwrHover ? 0.34f : 0.24f)
        : (pwrHover ? kColCardHover : kColTrackBg));
    rt_->FillRoundedRectangle(pwrRR, brush_);
    brush_->SetColor(pwrOn ? accent : kColBorder);
    rt_->DrawRoundedRectangle(pwrRR, brush_, 1.5f);
    drawText(pwrOn ? L"BOOST ON" : L"BYPASS", pwrRect, fontSmallCenter_, pwrOn ? kColText : kColTextMuted);
    clickRegions_.push_back({ pwrRect, kClickPowerToggle, 0 });
}

void MainWindow::drawTabs(float w) {
    const D2D1_RECT_F bar = D2D1::RectF(18.0f, 64.0f, w - 18.0f, 98.0f);
    brush_->SetColor(kColCard);
    rt_->FillRoundedRectangle(D2D1::RoundedRect(bar, 10.0f, 10.0f), brush_);
    brush_->SetColor(kColBorder);
    rt_->DrawRoundedRectangle(D2D1::RoundedRect(bar, 10.0f, 10.0f), brush_, 1.0f);

    static const wchar_t* kTabNames[3] = { L"Boost", L"EQ & Mixer", L"Engine & Setup" };
    const float innerW = (bar.right - bar.left - 8.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F tr = D2D1::RectF(
            bar.left + 4.0f + i * innerW,
            bar.top + 4.0f,
            bar.left + 4.0f + (i + 1) * innerW,
            bar.bottom - 4.0f);
        const bool sel = (activeTab_ == i);
        const bool hov = ptInRect(tr, hoverX_, hoverY_);
        if (sel || hov) {
            brush_->SetColor(sel ? rgba(36, 45, 68) : rgba(28, 34, 50));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(tr, 7.0f, 7.0f), brush_);
        }
        drawText(kTabNames[i], tr, fontSmallCenter_, sel ? kColText : kColTextMuted);
        clickRegions_.push_back({ tr, kClickTab, i });
    }
}

void MainWindow::drawBoostTab(float w, float /*h*/) {
    const float pad = 18.0f;
    const float cardW = w - pad * 2.0f;
    const float maxCap = maxAllowedBoost();
    const D2D1_COLOR_F accent = getBoostAccentColor(settings_.dsp.boostPercent);

    // 1. HERO BOOST CARD
    const D2D1_RECT_F heroCard = D2D1::RectF(pad, 110.0f, w - pad, 340.0f);
    drawCard(heroCard);

    drawText(L"SYSTEM VOLUME BOOST", D2D1::RectF(pad + 16.0f, 120.0f, pad + 210.0f, 140.0f), fontHeading_, kColTextMuted);

    // dB readout pill top-right of card
    wchar_t dbStr[32];
    const float dbVal = settings_.dsp.enabled ? boostPercentToDb(settings_.dsp.boostPercent) : 0.0f;
    if (settings_.dsp.enabled && settings_.dsp.boostPercent < 1.0f) {
        swprintf_s(dbStr, L"MUTED");
    } else {
        swprintf_s(dbStr, L"%+.1f dB", dbVal);
    }
    D2D1_RECT_F dbPill = D2D1::RectF(w - pad - 92.0f, 119.0f, w - pad - 14.0f, 142.0f);
    brush_->SetColor(D2D1::ColorF(accent.r, accent.g, accent.b, 0.16f));
    rt_->FillRoundedRectangle(D2D1::RoundedRect(dbPill, 7.0f, 7.0f), brush_);
    drawText(dbStr, dbPill, fontSmallCenter_, accent);

    // Giant percentage display
    wchar_t pctStr[32];
    swprintf_s(pctStr, L"%.0f%%", settings_.dsp.boostPercent);
    drawText(pctStr, D2D1::RectF(pad, 144.0f, w - pad, 204.0f), fontHeroCenter_, settings_.dsp.enabled ? kColText : kColTextDim);

    // Subtitle
    std::wstring sub;
    if (!settings_.dsp.enabled) sub = L"Boost bypassed \u2014 playing at normal 100%";
    else if (settings_.dsp.boostPercent <= 100.5f) sub = L"Standard Windows level (slide right to unlock)";
    else if (settings_.dsp.boostPercent <= 300.0f) sub = L"Unlocked boost \u2014 clean & loud";
    else sub = L"High boost \u2014 keep Safe Limiter on to protect speakers";
    drawText(sub, D2D1::RectF(pad + 12.0f, 206.0f, w - pad - 12.0f, 224.0f), fontSmallCenter_, kColTextMuted);

    // Main 0% - 600% Boost Slider
    boostSliderRect_ = D2D1::RectF(pad + 20.0f, 238.0f, w - pad - 20.0f, 266.0f);
    const D2D1_COLOR_F gradEnd = (maxCap > 350.0f) ? kColRed : kColViolet;
    drawHorizontalSlider(boostSliderRect_, settings_.dsp.boostPercent / maxCap, kColCyan, true, 100.0f / maxCap, &gradEnd);

    // Scale labels under slider
    drawText(L"0%", D2D1::RectF(boostSliderRect_.left, 266.0f, boostSliderRect_.left + 32.0f, 281.0f), fontSmall_, kColTextDim);
    const float x100 = boostSliderRect_.left + (boostSliderRect_.right - boostSliderRect_.left) * (100.0f / maxCap);
    drawText(L"100%", D2D1::RectF(x100 - 18.0f, 266.0f, x100 + 24.0f, 281.0f), fontSmall_, kColTextMuted);
    wchar_t maxLbl[16];
    swprintf_s(maxLbl, L"%.0f%%", maxCap);
    drawText(maxLbl, D2D1::RectF(boostSliderRect_.right - 34.0f, 266.0f, boostSliderRect_.right + 6.0f, 281.0f), fontSmall_, kColTextDim);

    // Quick preset buttons (100% .. 600%)
    static const int kPresets[6] = { 100, 150, 200, 300, 450, 600 };
    const float btnGap = 6.0f;
    const float btnW = (cardW - 32.0f - btnGap * 5.0f) / 6.0f;
    for (int i = 0; i < 6; ++i) {
        D2D1_RECT_F br = D2D1::RectF(
            pad + 16.0f + i * (btnW + btnGap),
            292.0f,
            pad + 16.0f + i * (btnW + btnGap) + btnW,
            324.0f);
        wchar_t lbl[16];
        swprintf_s(lbl, L"%d%%", kPresets[i]);
        const bool disabled = (kPresets[i] > static_cast<int>(maxCap));
        const bool active = settings_.dsp.enabled && std::fabs(settings_.dsp.boostPercent - static_cast<float>(kPresets[i])) < 2.0f;
        drawPillButton(br, lbl, active, true, kClickBoostPreset, kPresets[i], disabled);
    }

    // 2. LIVE STEREO METER & ANTI-CLIP PROTECTION CARD
    const D2D1_RECT_F meterCard = D2D1::RectF(pad, 352.0f, w - pad, 502.0f);
    drawCard(meterCard);

    drawText(L"LIVE OUTPUT METER & LIMITER", D2D1::RectF(pad + 16.0f, 362.0f, pad + 240.0f, 382.0f), fontHeading_, kColTextMuted);

    // Right status indicator (GR / CLIP / CLEAN)
    std::wstring meterBadge = L"CLEAN";
    D2D1_COLOR_F badgeCol = kColGreen;
    if (liveClipping_ && settings_.dsp.limiterMode == LimiterMode::Raw) {
        meterBadge = L"CLIPPING!";
        badgeCol = kColRed;
    } else if (smoothGrDb_ < -0.4f) {
        wchar_t gr[32];
        swprintf_s(gr, L"LIMIT %+.1f dB", smoothGrDb_);
        meterBadge = gr;
        badgeCol = kColAmber;
    }
    drawText(meterBadge, D2D1::RectF(w - pad - 120.0f, 362.0f, w - pad - 16.0f, 382.0f), fontSmallCenter_, badgeCol);

    // Dual segmented stereo VU bars (L / R)
    auto drawVuChannel = [&](const wchar_t* chLabel, float y, float level, float hold) {
        drawText(chLabel, D2D1::RectF(pad + 16.0f, y - 2.0f, pad + 32.0f, y + 14.0f), fontSmall_, kColTextMuted);
        const float barLeft = pad + 34.0f;
        const float barRight = w - pad - 16.0f;
        const int segs = 32;
        const float segGap = 2.0f;
        const float segW = (barRight - barLeft - segGap * (segs - 1)) / segs;

        // Convert linear peak to pleasant perceptual bar fraction (0..1.05)
        const float dispLevel = std::clamp(std::sqrt(std::max(0.0f, level)), 0.0f, 1.0f);
        const float dispHold = std::clamp(std::sqrt(std::max(0.0f, hold)), 0.0f, 1.0f);
        const int litSegs = static_cast<int>(dispLevel * segs + 0.5f);
        const int holdSeg = static_cast<int>(dispHold * segs) - 1;

        for (int s = 0; s < segs; ++s) {
            const float sx = barLeft + s * (segW + segGap);
            const D2D1_RECT_F sr = D2D1::RectF(sx, y, sx + segW, y + 12.0f);
            D2D1_COLOR_F segCol = kColGreen;
            if (s >= segs - 4) segCol = kColRed;
            else if (s >= segs - 10) segCol = kColAmber;
            else if (s >= segs - 18) segCol = kColCyan;

            if (s < litSegs || s == holdSeg) {
                brush_->SetColor(segCol);
            } else {
                brush_->SetColor(D2D1::ColorF(segCol.r, segCol.g, segCol.b, 0.13f));
            }
            rt_->FillRoundedRectangle(D2D1::RoundedRect(sr, 2.0f, 2.0f), brush_);
        }
    };

    drawVuChannel(L"L", 390.0f, smoothPeakL_, holdPeakL_);
    drawVuChannel(L"R", 410.0f, smoothPeakR_, holdPeakR_);

    // Anti-Clip Limiter Mode Selector
    drawText(L"ANTI-CLIP PROTECTION", D2D1::RectF(pad + 16.0f, 434.0f, pad + 210.0f, 452.0f), fontHeading_, kColTextDim);
    const float modeW = (cardW - 32.0f - 12.0f) / 3.0f;
    struct LimOpt { LimiterMode mode; const wchar_t* label; };
    const LimOpt limOpts[3] = {
        { LimiterMode::SafeLimiter, L"Safe Limiter" },
        { LimiterMode::SoftClip,    L"Soft Clip" },
        { LimiterMode::Raw,         L"Raw Boost" },
    };
    for (int i = 0; i < 3; ++i) {
        D2D1_RECT_F lr = D2D1::RectF(
            pad + 16.0f + i * (modeW + 6.0f),
            456.0f,
            pad + 16.0f + i * (modeW + 6.0f) + modeW,
            488.0f);
        drawPillButton(lr, limOpts[i].label, settings_.dsp.limiterMode == limOpts[i].mode, false, kClickLimiterMode, static_cast<int>(limOpts[i].mode));
    }

    // 3. WINDOWS MASTER VOLUME & OUTPUT DEVICE CARD
    const D2D1_RECT_F winCard = D2D1::RectF(pad, 514.0f, w - pad, 658.0f);
    drawCard(winCard);

    drawText(L"WINDOWS OUTPUT & MASTER", D2D1::RectF(pad + 16.0f, 524.0f, pad + 240.0f, 542.0f), fontHeading_, kColTextMuted);

    // Test Sound button top-right
    D2D1_RECT_F testBtn = D2D1::RectF(w - pad - 116.0f, 522.0f, w - pad - 14.0f, 548.0f);
    drawPillButton(testBtn, wasapi_.isTestSoundPlaying() ? L"Playing..." : L"\u25B6 Test Boost", wasapi_.isTestSoundPlaying(), true, kClickTestSound, 0);

    // Active playback device name
    drawText(L"Device: " + truncateText(activeDeviceName_, 40), D2D1::RectF(pad + 16.0f, 550.0f, w - pad - 16.0f, 570.0f), fontBody_, kColText);

    // Mute button + Windows 0-100% slider
    D2D1_RECT_F muteBtn = D2D1::RectF(pad + 16.0f, 582.0f, pad + 68.0f, 610.0f);
    drawPillButton(muteBtn, masterMuted_ ? L"MUTED" : L"VOL", masterMuted_, false, kClickMasterMute, 0);

    masterSliderRect_ = D2D1::RectF(pad + 80.0f, 584.0f, w - pad - 62.0f, 608.0f);
    drawHorizontalSlider(masterSliderRect_, masterMuted_ ? 0.0f : masterVol01_, masterMuted_ ? kColRed : kColBlue, false, 1.0f);

    wchar_t mvStr[16];
    swprintf_s(mvStr, L"%.0f%%", masterVol01_ * 100.0f);
    drawText(mvStr, D2D1::RectF(w - pad - 54.0f, 584.0f, w - pad - 12.0f, 608.0f), fontBodyBold_, masterMuted_ ? kColRed : kColText);

    // Hotkey footer hint
    drawText(L"Hotkeys: Ctrl+Alt+\u2191/\u2193 boost   \u2022   Ctrl+Alt+0 reset   \u2022   Ctrl+Alt+B toggle",
        D2D1::RectF(pad + 12.0f, 624.0f, w - pad - 12.0f, 646.0f), fontSmallCenter_, kColTextDim);
}

void MainWindow::drawEqMixerTab(float w, float /*h*/) {
    const float pad = 18.0f;
    const float cardW = w - pad * 2.0f;

    // 1. 3-BAND EQUALIZER CARD
    const D2D1_RECT_F eqCard = D2D1::RectF(pad, 110.0f, w - pad, 344.0f);
    drawCard(eqCard);

    drawText(L"3-BAND MUSICAL EQUALIZER", D2D1::RectF(pad + 16.0f, 120.0f, pad + 240.0f, 140.0f), fontHeading_, kColTextMuted);
    drawPillButton(D2D1::RectF(w - pad - 92.0f, 118.0f, w - pad - 14.0f, 144.0f), L"Reset Flat", false, false, kClickEqReset, 0);

    // 6 EQ preset buttons
    const float pGap = 6.0f;
    const float pW = (cardW - 32.0f - pGap * 5.0f) / 6.0f;
    for (int i = 0; i < 6; ++i) {
        const auto& pv = getEqPresetValues(static_cast<EqPreset>(i));
        D2D1_RECT_F pr = D2D1::RectF(pad + 16.0f + i * (pW + pGap), 152.0f, pad + 16.0f + i * (pW + pGap) + pW, 182.0f);
        drawPillButton(pr, pv.name, static_cast<int>(settings_.eqPreset) == i, false, kClickEqPreset, i);
    }

    auto drawEqBand = [&](const wchar_t* title, float dbVal, float y, D2D1_RECT_F& outRect, const D2D1_COLOR_F& col) {
        drawText(title, D2D1::RectF(pad + 16.0f, y, pad + 140.0f, y + 20.0f), fontBody_, kColText);
        wchar_t valStr[24];
        swprintf_s(valStr, L"%+.1f dB", dbVal);
        drawText(valStr, D2D1::RectF(w - pad - 76.0f, y, w - pad - 14.0f, y + 20.0f), fontSmallCenter_, std::fabs(dbVal) > 0.05f ? col : kColTextMuted);
        outRect = D2D1::RectF(pad + 18.0f, y + 22.0f, w - pad - 18.0f, y + 44.0f);
        drawHorizontalSlider(outRect, (dbVal + 12.0f) / 24.0f, col, true, 0.5f);
    };

    drawEqBand(L"Bass (110 Hz)", settings_.dsp.bassDb, 194.0f, eqBassRect_, kColViolet);
    drawEqBand(L"Vocal / Mid (1.8 kHz)", settings_.dsp.midDb, 244.0f, eqMidRect_, kColBlue);
    drawEqBand(L"Treble / Clarity (7.5 kHz)", settings_.dsp.trebleDb, 294.0f, eqTrebleRect_, kColCyan);

    // 2. PER-APP WINDOWS VOLUME MIXER CARD
    const D2D1_RECT_F mixCard = D2D1::RectF(pad, 356.0f, w - pad, 658.0f);
    drawCard(mixCard);

    drawText(L"PER-APP VOLUME MIXER", D2D1::RectF(pad + 16.0f, 366.0f, pad + 220.0f, 386.0f), fontHeading_, kColTextMuted);
    drawPillButton(D2D1::RectF(w - pad - 86.0f, 364.0f, w - pad - 14.0f, 390.0f), L"Refresh", false, false, kClickRefreshMixer, 0);

    sessionSliderRects_.clear();
    if (sessions_.empty()) {
        drawText(L"No active audio apps detected right now.\nPlay music in Spotify, Chrome, or a game to mix apps here.",
            D2D1::RectF(pad + 16.0f, 460.0f, w - pad - 16.0f, 540.0f), fontSmallCenter_, kColTextDim);
        return;
    }

    const int maxRows = 5;
    const int maxScroll = std::max(0, static_cast<int>(sessions_.size()) - maxRows);
    mixerScrollOffset_ = std::clamp(mixerScrollOffset_, 0, maxScroll);

    const float rowH = 50.0f;
    float y = 398.0f;
    for (int i = mixerScrollOffset_; i < static_cast<int>(sessions_.size()) && (i - mixerScrollOffset_) < maxRows; ++i) {
        const auto& s = sessions_[i];
        D2D1_RECT_F rowBg = D2D1::RectF(pad + 12.0f, y, w - pad - 12.0f, y + rowH - 6.0f);
        brush_->SetColor(rgba(16, 20, 30));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rowBg, 8.0f, 8.0f), brush_);

        // Activity indicator dot
        brush_->SetColor(s.peak > 0.005f ? kColGreen : rgba(58, 68, 92));
        rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(pad + 24.0f, y + 14.0f), 3.5f, 3.5f), brush_);

        drawText(truncateText(s.displayName, 26), D2D1::RectF(pad + 34.0f, y + 4.0f, w - pad - 92.0f, y + 23.0f), fontBodyBold_, kColText);

        wchar_t vp[16];
        swprintf_s(vp, L"%.0f%%", s.volume01 * 100.0f);
        drawText(vp, D2D1::RectF(w - pad - 88.0f, y + 4.0f, w - pad - 48.0f, y + 23.0f), fontSmallCenter_, s.muted ? kColRed : kColTextMuted);

        drawPillButton(D2D1::RectF(w - pad - 44.0f, y + 4.0f, w - pad - 18.0f, y + 23.0f),
            s.muted ? L"X" : L"M", s.muted, false, kClickSessionMute, i);

        D2D1_RECT_F sRect = D2D1::RectF(pad + 22.0f, y + 23.0f, w - pad - 22.0f, y + 41.0f);
        drawHorizontalSlider(sRect, s.muted ? 0.0f : s.volume01, s.muted ? kColRed : kColCyan, false, 1.0f);
        sessionSliderRects_.push_back(sRect);

        y += rowH;
    }

    if (maxScroll > 0) {
        wchar_t sc[48];
        swprintf_s(sc, L"Scroll mouse wheel (%d-%d of %zu apps)",
            mixerScrollOffset_ + 1,
            std::min<int>(mixerScrollOffset_ + maxRows, static_cast<int>(sessions_.size())),
            sessions_.size());
        drawText(sc, D2D1::RectF(pad + 16.0f, 641.0f, w - pad - 16.0f, 656.0f), fontSmallCenter_, kColTextDim);
    }
}

void MainWindow::drawEngineTab(float w, float /*h*/) {
    const float pad = 18.0f;
    const float cardW = w - pad * 2.0f;

    // 1. ENGINE MODE SELECTOR
    const D2D1_RECT_F modeCard = D2D1::RectF(pad, 110.0f, w - pad, 178.0f);
    drawCard(modeCard);
    drawText(L"SYSTEM-WIDE BOOST ENGINE", D2D1::RectF(pad + 16.0f, 118.0f, pad + 260.0f, 134.0f), fontHeading_, kColTextMuted);

    const float halfW = (cardW - 38.0f) * 0.5f;
    drawPillButton(D2D1::RectF(pad + 16.0f, 138.0f, pad + 16.0f + halfW, 168.0f),
        L"Equalizer APO (0ms)", settings_.engineMode == EngineMode::EqualizerApo, false, kClickEngineMode, 0);
    drawPillButton(D2D1::RectF(pad + 22.0f + halfW, 138.0f, w - pad - 16.0f, 168.0f),
        L"Virtual Cable (WASAPI)", settings_.engineMode == EngineMode::VirtualCable, false, kClickEngineMode, 1);

    // 2. ENGINE CONFIGURATION CARD
    const D2D1_RECT_F cfgCard = D2D1::RectF(pad, 188.0f, w - pad, 462.0f);
    drawCard(cfgCard);

    if (settings_.engineMode == EngineMode::EqualizerApo) {
        drawText(L"EQUALIZER APO SETUP CHECKLIST", D2D1::RectF(pad + 16.0f, 198.0f, pad + 260.0f, 216.0f), fontHeading_, kColTextMuted);
        drawPillButton(D2D1::RectF(w - pad - 86.0f, 196.0f, w - pad - 14.0f, 220.0f), L"Re-check", false, false, kClickRefreshStatus, 0);

        auto drawCheckRow = [&](float y, bool ok, const std::wstring& title, const std::wstring& sub, const std::wstring& btnLabel, int btnId) {
            brush_->SetColor(ok ? kColGreen : kColAmber);
            rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(pad + 24.0f, y + 14.0f), 6.0f, 6.0f), brush_);
            drawText(title, D2D1::RectF(pad + 38.0f, y, w - pad - 128.0f, y + 18.0f), fontBodyBold_, kColText);
            drawText(sub, D2D1::RectF(pad + 38.0f, y + 17.0f, w - pad - 128.0f, y + 33.0f), fontSmall_, kColTextMuted);
            if (!btnLabel.empty()) {
                drawPillButton(D2D1::RectF(w - pad - 122.0f, y + 3.0f, w - pad - 14.0f, y + 30.0f), btnLabel, false, !ok, btnId, 0);
            }
        };

        drawCheckRow(228.0f, eqStatus_.installed,
            L"1. Equalizer APO Driver",
            eqStatus_.installed ? L"Installed on this PC" : L"Required once to boost all Windows apps",
            eqStatus_.installed ? L"Download" : L"Install Now",
            eqStatus_.installed ? kClickDownloadEqApo : kClickInstallEqApoWinget);

        drawCheckRow(272.0f, eqStatus_.configWritable,
            L"2. Live Config Access",
            eqStatus_.configWritable ? L"Writable without admin prompts" : L"Grant Users write access to config folder",
            eqStatus_.configWritable ? L"Ready" : L"Fix Access",
            kClickFixPermissions);

        drawCheckRow(316.0f, eqStatus_.vstPluginInstalled,
            L"3. Anti-Clip Limiter VST",
            eqStatus_.vstPluginInstalled ? L"SoundUnlockerDSP.dll installed" : L"Adds 600% lookahead anti-clip protection",
            eqStatus_.vstPluginInstalled ? L"Update VST" : L"Install VST",
            kClickInstallVst);

        wchar_t devSub[64];
        if (eqStatus_.devicesConfigured) {
            swprintf_s(devSub, L"Enabled on %d audio device(s)", eqStatus_.configuredDeviceCount);
        } else {
            swprintf_s(devSub, L"Check your Speakers/Headphones in Configurator");
        }
        drawCheckRow(360.0f, eqStatus_.devicesConfigured,
            L"4. Playback Devices",
            devSub,
            L"Configure",
            kClickOpenConfigurator);

        // Toggle for VST Limiter in EQ APO
        drawText(L"Use SoundUnlockerDSP Limiter VST (recommended)", D2D1::RectF(pad + 16.0f, 412.0f, w - pad - 70.0f, 434.0f), fontSmall_, kColText);
        drawToggleSwitch(w - pad - 58.0f, 412.0f, settings_.useVstLimiterInEqApo, kClickToggleUseVst, 0);

        drawText(L"Tip: After ticking your speakers in Configurator, restart PC or audio service once.",
            D2D1::RectF(pad + 16.0f, 438.0f, w - pad - 16.0f, 456.0f), fontSmall_, kColTextDim);
    } else {
        drawText(L"VIRTUAL CABLE DIRECT WASAPI ROUTER", D2D1::RectF(pad + 16.0f, 198.0f, pad + 290.0f, 216.0f), fontHeading_, kColTextMuted);
        drawPillButton(D2D1::RectF(w - pad - 114.0f, 196.0f, w - pad - 14.0f, 220.0f), L"Get VB-Cable", false, false, kClickDownloadVbCable, 0);

        drawText(L"Set Windows default playback to 'CABLE Input', then route below:",
            D2D1::RectF(pad + 16.0f, 224.0f, w - pad - 16.0f, 242.0f), fontSmall_, kColTextMuted);

        auto findDevName = [](const std::vector<AudioDeviceInfo>& list, const std::wstring& id) -> std::wstring {
            for (const auto& d : list) if (d.id == id) return d.name;
            return list.empty() ? L"(None detected)" : list[0].name;
        };

        drawText(L"Capture From (Virtual Cable Output):", D2D1::RectF(pad + 16.0f, 244.0f, w - pad - 16.0f, 260.0f), fontSmall_, kColTextDim);
        drawPillButton(D2D1::RectF(pad + 16.0f, 262.0f, w - pad - 16.0f, 290.0f),
            L"\u25BE  " + truncateText(findDevName(captureDevices_, settings_.vcInputDeviceId), 42),
            false, false, kClickCycleVcInput, 0);

        drawText(L"Boost & Play To (Your Headphones / Speakers):", D2D1::RectF(pad + 16.0f, 298.0f, w - pad - 16.0f, 314.0f), fontSmall_, kColTextDim);
        drawPillButton(D2D1::RectF(pad + 16.0f, 316.0f, w - pad - 16.0f, 344.0f),
            L"\u25BE  " + truncateText(findDevName(renderDevices_, settings_.vcOutputDeviceId), 42),
            false, false, kClickCycleVcOutput, 0);

        const bool running = wasapi_.isVirtualCableRouterRunning();
        drawPillButton(D2D1::RectF(pad + 16.0f, 356.0f, w - pad - 16.0f, 390.0f),
            running ? L"\u25A0  Stop Virtual Cable Boost Engine" : L"\u25B6  Start Virtual Cable Boost Engine",
            running, true, kClickToggleVcRouter, 0);

        std::wstring st = wasapi_.getRouterStatusText();
        if (st.empty()) st = L"Ready \u2014 click device selectors above to cycle devices.";
        drawText(truncateText(st, 56), D2D1::RectF(pad + 16.0f, 396.0f, w - pad - 16.0f, 416.0f), fontSmallCenter_, running ? kColCyan : kColTextMuted);

        drawPillButton(D2D1::RectF(pad + 16.0f, 424.0f, pad + 186.0f, 450.0f), L"Windows Sound Settings", false, false, kClickOpenWinSound, 0);
    }

    // 3. APP PREFERENCES CARD
    const D2D1_RECT_F prefCard = D2D1::RectF(pad, 474.0f, w - pad, 658.0f);
    drawCard(prefCard);
    drawText(L"PREFERENCES & SAFETY", D2D1::RectF(pad + 16.0f, 484.0f, pad + 220.0f, 502.0f), fontHeading_, kColTextMuted);

    auto drawPrefRow = [&](float y, const wchar_t* label, bool val, int id) {
        drawText(label, D2D1::RectF(pad + 16.0f, y, w - pad - 72.0f, y + 24.0f), fontBody_, kColText);
        drawToggleSwitch(w - pad - 58.0f, y + 1.0f, val, id, 0);
    };

    drawPrefRow(508.0f, L"Start with Windows (minimized to tray)", startWithWindows_, kClickToggleStartWin);
    drawPrefRow(538.0f, L"Minimize to system tray when closed", settings_.minimizeToTray, kClickToggleMinTray);
    drawPrefRow(568.0f, L"Reset boost to 100% on full Exit", settings_.resetOnExit, kClickToggleResetExit);
    drawPrefRow(598.0f, L"Global hotkeys (Ctrl+Alt+\u2191/\u2193/0/B)", settings_.globalHotkeys, kClickToggleHotkeys);
    drawPrefRow(628.0f, L"Ear safety cap (limit slider to 300%)", settings_.safeMaxCap300, kClickToggleSafeCap);
}

void MainWindow::render() {
    if (!ensureRenderTarget()) return;

    rt_->BeginDraw();
    rt_->Clear(kColBg);
    clickRegions_.clear();

    const D2D1_SIZE_F sz = rt_->GetSize();
    const float w = sz.width;
    const float h = sz.height;

    drawHeader(w);
    drawTabs(w);

    if (activeTab_ == 0) drawBoostTab(w, h);
    else if (activeTab_ == 1) drawEqMixerTab(w, h);
    else drawEngineTab(w, h);

    // Optional transient toast notice at very bottom
    const ULONGLONG now = GetTickCount64();
    if (!statusNotice_.empty() && now < statusNoticeUntilMs_) {
        D2D1_RECT_F toast = D2D1::RectF(18.0f, h - 32.0f, w - 18.0f, h - 8.0f);
        brush_->SetColor(rgba(28, 36, 54, 0.96f));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(toast, 8.0f, 8.0f), brush_);
        brush_->SetColor(kColCyan);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(toast, 8.0f, 8.0f), brush_, 1.0f);
        drawText(truncateText(statusNotice_, 64), toast, fontSmallCenter_, kColText);
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        discardRenderTarget();
    }
}

void MainWindow::updateDrag(float x) {
    auto normFromRect = [&](const D2D1_RECT_F& r) {
        float w = std::max(1.0f, r.right - r.left);
        return std::clamp((x - r.left) / w, 0.0f, 1.0f);
    };

    switch (dragTarget_) {
        case DragTarget::BoostSlider: {
            float pct = normFromRect(boostSliderRect_) * maxAllowedBoost();
            // Magnetic detent near 100% unity so users hit 100% cleanly
            if (std::fabs(pct - 100.0f) < 4.5f) pct = 100.0f;
            settings_.dsp.boostPercent = std::round(pct);
            if (!settings_.dsp.enabled) settings_.dsp.enabled = true;
            applyAudioParams(false);
            break;
        }
        case DragTarget::MasterVolSlider: {
            masterVol01_ = normFromRect(masterSliderRect_);
            if (masterMuted_ && masterVol01_ > 0.01f) {
                masterMuted_ = false;
                wasapi_.setMasterMute(false);
            }
            wasapi_.setMasterVolume(masterVol01_);
            break;
        }
        case DragTarget::EqBassSlider: {
            float db = normFromRect(eqBassRect_) * 24.0f - 12.0f;
            if (std::fabs(db) < 0.4f) db = 0.0f;
            settings_.dsp.bassDb = std::round(db * 2.0f) * 0.5f;
            settings_.eqPreset = EqPreset::Custom;
            applyAudioParams(false);
            break;
        }
        case DragTarget::EqMidSlider: {
            float db = normFromRect(eqMidRect_) * 24.0f - 12.0f;
            if (std::fabs(db) < 0.4f) db = 0.0f;
            settings_.dsp.midDb = std::round(db * 2.0f) * 0.5f;
            settings_.eqPreset = EqPreset::Custom;
            applyAudioParams(false);
            break;
        }
        case DragTarget::EqTrebleSlider: {
            float db = normFromRect(eqTrebleRect_) * 24.0f - 12.0f;
            if (std::fabs(db) < 0.4f) db = 0.0f;
            settings_.dsp.trebleDb = std::round(db * 2.0f) * 0.5f;
            settings_.eqPreset = EqPreset::Custom;
            applyAudioParams(false);
            break;
        }
        case DragTarget::AppSessionSlider: {
            const int rowIdx = dragSessionIdx_ - mixerScrollOffset_;
            if (dragSessionIdx_ >= 0 && dragSessionIdx_ < static_cast<int>(sessions_.size()) &&
                rowIdx >= 0 && rowIdx < static_cast<int>(sessionSliderRects_.size())) {
                float v = normFromRect(sessionSliderRects_[rowIdx]);
                sessions_[dragSessionIdx_].volume01 = v;
                if (sessions_[dragSessionIdx_].muted && v > 0.01f) {
                    sessions_[dragSessionIdx_].muted = false;
                    wasapi_.setSessionMute(sessions_[dragSessionIdx_].pid, sessions_[dragSessionIdx_].sessionId, false);
                }
                wasapi_.setSessionVolume(sessions_[dragSessionIdx_].pid, sessions_[dragSessionIdx_].sessionId, v);
            }
            break;
        }
        default:
            break;
    }
}

void MainWindow::onMouseDown(float x, float y) {
    hoverX_ = x;
    hoverY_ = y;

    // Check interactive sliders first
    if (activeTab_ == 0) {
        if (ptInRect(boostSliderRect_, x, y)) {
            dragTarget_ = DragTarget::BoostSlider;
            updateDrag(x);
            return;
        }
        if (ptInRect(masterSliderRect_, x, y)) {
            dragTarget_ = DragTarget::MasterVolSlider;
            updateDrag(x);
            return;
        }
    } else if (activeTab_ == 1) {
        if (ptInRect(eqBassRect_, x, y)) {
            dragTarget_ = DragTarget::EqBassSlider;
            updateDrag(x);
            return;
        }
        if (ptInRect(eqMidRect_, x, y)) {
            dragTarget_ = DragTarget::EqMidSlider;
            updateDrag(x);
            return;
        }
        if (ptInRect(eqTrebleRect_, x, y)) {
            dragTarget_ = DragTarget::EqTrebleSlider;
            updateDrag(x);
            return;
        }
        for (size_t i = 0; i < sessionSliderRects_.size(); ++i) {
            if (ptInRect(sessionSliderRects_[i], x, y)) {
                dragTarget_ = DragTarget::AppSessionSlider;
                dragSessionIdx_ = mixerScrollOffset_ + static_cast<int>(i);
                updateDrag(x);
                return;
            }
        }
    }

    // Check click regions (reverse order so topmost wins)
    for (auto it = clickRegions_.rbegin(); it != clickRegions_.rend(); ++it) {
        if (ptInRect(it->rect, x, y)) {
            handleClick(it->id, it->param);
            return;
        }
    }
}

void MainWindow::onMouseMove(float x, float y) {
    hoverX_ = x;
    hoverY_ = y;
    if (dragTarget_ != DragTarget::None) {
        updateDrag(x);
    }
}

void MainWindow::onMouseUp(float /*x*/, float /*y*/) {
    if (dragTarget_ == DragTarget::BoostSlider ||
        dragTarget_ == DragTarget::EqBassSlider ||
        dragTarget_ == DragTarget::EqMidSlider ||
        dragTarget_ == DragTarget::EqTrebleSlider) {
        applyAudioParams(true);
    }
    dragTarget_ = DragTarget::None;
    dragSessionIdx_ = -1;
}

void MainWindow::onMouseWheel(int delta, float /*x*/, float y) {
    const int step = (delta > 0) ? 1 : -1;
    if (activeTab_ == 0 && y >= 110.0f && y <= 345.0f) {
        settings_.dsp.enabled = true;
        settings_.dsp.boostPercent = std::clamp(settings_.dsp.boostPercent + step * 10.0f, 0.0f, maxAllowedBoost());
        applyAudioParams(true);
    } else if (activeTab_ == 1 && y >= 356.0f) {
        const int maxScroll = std::max(0, static_cast<int>(sessions_.size()) - 5);
        mixerScrollOffset_ = std::clamp(mixerScrollOffset_ - step, 0, maxScroll);
    }
}

void MainWindow::handleClick(int id, int param) {
    auto toast = [&](const std::wstring& msg) {
        statusNotice_ = msg;
        statusNoticeUntilMs_ = GetTickCount64() + 3600;
    };

    switch (id) {
        case kClickPowerToggle:
            settings_.dsp.enabled = !settings_.dsp.enabled;
            applyAudioParams(true);
            break;

        case kClickStatusBadge:
            activeTab_ = 2;
            eqStatus_ = eqApo_.detect();
            refreshDevicesAndSessions();
            break;

        case kClickTab:
            activeTab_ = std::clamp(param, 0, 2);
            if (activeTab_ == 1 || activeTab_ == 2) {
                eqStatus_ = eqApo_.detect();
                refreshDevicesAndSessions();
            }
            break;

        case kClickBoostPreset:
            settings_.dsp.enabled = true;
            settings_.dsp.boostPercent = std::min(maxAllowedBoost(), static_cast<float>(param));
            applyAudioParams(true);
            break;

        case kClickLimiterMode:
            settings_.dsp.limiterMode = static_cast<LimiterMode>(std::clamp(param, 0, 2));
            applyAudioParams(true);
            break;

        case kClickMasterMute:
            masterMuted_ = !masterMuted_;
            wasapi_.setMasterMute(masterMuted_);
            break;

        case kClickTestSound: {
            // If system boost isn't active yet, apply our local DSP so the user hears the exact 600% + Limiter effect right away!
            const bool systemActive =
                (settings_.engineMode == EngineMode::EqualizerApo && eqStatus_.installed && eqStatus_.configWritable && eqStatus_.devicesConfigured) ||
                (settings_.engineMode == EngineMode::VirtualCable && wasapi_.isVirtualCableRouterRunning());
            wasapi_.playTestSound(settings_.dsp, !systemActive);
            toast(systemActive
                ? L"Playing test chord through active system boost..."
                : L"Previewing local DSP boost (complete Engine Setup for all Windows apps)");
            break;
        }

        case kClickEqPreset: {
            settings_.eqPreset = static_cast<EqPreset>(std::clamp(param, 0, 5));
            const auto& pv = getEqPresetValues(settings_.eqPreset);
            settings_.dsp.bassDb = pv.bassDb;
            settings_.dsp.midDb = pv.midDb;
            settings_.dsp.trebleDb = pv.trebleDb;
            if (settings_.eqPreset == EqPreset::Night) {
                settings_.dsp.limiterMode = LimiterMode::SafeLimiter;
            }
            applyAudioParams(true);
            break;
        }

        case kClickEqReset:
            settings_.eqPreset = EqPreset::Flat;
            settings_.dsp.bassDb = 0.0f;
            settings_.dsp.midDb = 0.0f;
            settings_.dsp.trebleDb = 0.0f;
            applyAudioParams(true);
            break;

        case kClickRefreshMixer:
            sessions_ = wasapi_.listAudioSessions();
            toast(L"Refreshed active audio applications.");
            break;

        case kClickSessionMute:
            if (param >= 0 && param < static_cast<int>(sessions_.size())) {
                sessions_[param].muted = !sessions_[param].muted;
                wasapi_.setSessionMute(sessions_[param].pid, sessions_[param].sessionId, sessions_[param].muted);
            }
            break;

        case kClickEngineMode:
            settings_.engineMode = (param == 1) ? EngineMode::VirtualCable : EngineMode::EqualizerApo;
            if (settings_.engineMode == EngineMode::EqualizerApo) {
                wasapi_.stopVirtualCableRouter();
                eqStatus_ = eqApo_.detect();
                applyAudioParams(true);
            } else {
                if (eqStatus_.installed && eqStatus_.configWritable) {
                    eqApo_.deactivate();
                }
                refreshDevicesAndSessions();
            }
            saveSettings(settings_);
            break;

        case kClickInstallEqApoWinget:
            if (eqApo_.runSetupHelper(L"InstallAll")) {
                toast(L"Launched Equalizer APO installer helper — click Re-check when done.");
            } else {
                ShellExecuteW(nullptr, L"open", L"https://sourceforge.net/projects/equalizerapo/files/latest/download", nullptr, nullptr, SW_SHOWNORMAL);
                toast(L"Opened Equalizer APO official download page.");
            }
            break;

        case kClickDownloadEqApo:
            ShellExecuteW(nullptr, L"open", L"https://sourceforge.net/projects/equalizerapo/", nullptr, nullptr, SW_SHOWNORMAL);
            toast(L"Opened Equalizer APO project page.");
            break;

        case kClickFixPermissions:
            if (eqApo_.runSetupHelper(L"FixPermissions")) {
                toast(L"Running permission helper — click Re-check in a moment.");
            } else {
                toast(eqApo_.status().lastError);
            }
            break;

        case kClickInstallVst:
            if (eqApo_.runSetupHelper(L"InstallVst")) {
                toast(L"Installing SoundUnlockerDSP.dll into Equalizer APO VSTPlugins...");
            } else {
                toast(eqApo_.status().lastError);
            }
            break;

        case kClickOpenConfigurator:
            if (!eqApo_.launchConfigurator()) {
                toast(L"Install Equalizer APO first, then open Configurator.");
            } else {
                toast(L"Check your Headphones/Speakers in Configurator, then click Re-check.");
            }
            break;

        case kClickRefreshStatus:
            eqStatus_ = eqApo_.detect();
            refreshDevicesAndSessions();
            if (eqStatus_.installed && eqStatus_.configWritable) {
                applyAudioParams(true);
            }
            toast(eqStatus_.installed ? L"Status updated!" : L"Equalizer APO not detected yet.");
            break;

        case kClickToggleUseVst:
            settings_.useVstLimiterInEqApo = !settings_.useVstLimiterInEqApo;
            applyAudioParams(true);
            break;

        case kClickCycleVcInput:
            if (!captureDevices_.empty()) {
                size_t next = 0;
                for (size_t i = 0; i < captureDevices_.size(); ++i) {
                    if (captureDevices_[i].id == settings_.vcInputDeviceId) {
                        next = (i + 1) % captureDevices_.size();
                        break;
                    }
                }
                settings_.vcInputDeviceId = captureDevices_[next].id;
                saveSettings(settings_);
            }
            break;

        case kClickCycleVcOutput:
            if (!renderDevices_.empty()) {
                size_t next = 0;
                for (size_t i = 0; i < renderDevices_.size(); ++i) {
                    if (renderDevices_[i].id == settings_.vcOutputDeviceId) {
                        next = (i + 1) % renderDevices_.size();
                        break;
                    }
                }
                settings_.vcOutputDeviceId = renderDevices_[next].id;
                saveSettings(settings_);
            }
            break;

        case kClickToggleVcRouter:
            if (wasapi_.isVirtualCableRouterRunning()) {
                wasapi_.stopVirtualCableRouter();
                toast(L"Virtual Cable router stopped.");
            } else {
                wasapi_.updateDspParams(settings_.dsp);
                std::wstring err;
                if (wasapi_.startVirtualCableRouter(settings_.vcInputDeviceId, settings_.vcOutputDeviceId, err)) {
                    toast(L"Virtual Cable boost active!");
                } else {
                    toast(err);
                }
            }
            break;

        case kClickDownloadVbCable:
            ShellExecuteW(nullptr, L"open", L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL);
            toast(L"Opened VB-Cable official download page.");
            break;

        case kClickOpenWinSound:
            ShellExecuteW(nullptr, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
            break;

        case kClickToggleStartWin:
            startWithWindows_ = !startWithWindows_;
            setStartWithWindowsEnabled(startWithWindows_);
            startWithWindows_ = isStartWithWindowsEnabled();
            break;

        case kClickToggleMinTray:
            settings_.minimizeToTray = !settings_.minimizeToTray;
            saveSettings(settings_);
            break;

        case kClickToggleResetExit:
            settings_.resetOnExit = !settings_.resetOnExit;
            saveSettings(settings_);
            break;

        case kClickToggleHotkeys:
            settings_.globalHotkeys = !settings_.globalHotkeys;
            if (settings_.globalHotkeys) registerHotkeys();
            else unregisterHotkeys();
            saveSettings(settings_);
            break;

        case kClickToggleSafeCap:
            settings_.safeMaxCap300 = !settings_.safeMaxCap300;
            if (settings_.safeMaxCap300 && settings_.dsp.boostPercent > 300.0f) {
                settings_.dsp.boostPercent = 300.0f;
            }
            applyAudioParams(true);
            break;

        default:
            break;
    }
}

} // namespace soundunlocker
