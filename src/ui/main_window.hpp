#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>

#include "../audio/eqapo_backend.hpp"
#include "../audio/wasapi_engine.hpp"
#include "../core/settings.hpp"

#include <string>
#include <vector>

namespace soundunlocker {

constexpr UINT WM_APP_TRAY = WM_APP + 1;
constexpr UINT WM_APP_SHOW_WINDOW = WM_APP + 2;

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool create(HINSTANCE hInst, bool startMinimized);
    int runMessageLoop();

    static constexpr const wchar_t* kWindowClassName = L"SoundUnlockerMainWnd";

private:
    enum class DragTarget {
        None,
        BoostSlider,
        MasterVolSlider,
        EqBassSlider,
        EqMidSlider,
        EqTrebleSlider,
        AppSessionSlider,
    };

    struct ClickRegion {
        D2D1_RECT_F rect{};
        int id = 0;
        int param = 0;
    };

    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    // D2D lifecycle
    bool initD2D();
    bool ensureRenderTarget();
    void discardRenderTarget();
    void render();

    // Drawing helpers
    void drawHeader(float w);
    void drawTabs(float w);
    void drawBoostTab(float w, float h);
    void drawEqMixerTab(float w, float h);
    void drawEngineTab(float w, float h);

    void drawCard(const D2D1_RECT_F& r, float radius = 12.0f);
    void drawPillButton(const D2D1_RECT_F& r, const std::wstring& label, bool active, bool accent, int id, int param = 0, bool disabled = false);
    void drawToggleSwitch(float x, float y, bool on, int id, int param = 0);
    void drawHorizontalSlider(const D2D1_RECT_F& trackRect, float normVal, const D2D1_COLOR_F& accentColor, bool drawUnityNotch, float unityNorm, const D2D1_COLOR_F* gradientEnd = nullptr);
    void drawText(const std::wstring& text, const D2D1_RECT_F& r, IDWriteTextFormat* fmt, const D2D1_COLOR_F& color);
    D2D1_COLOR_F getBoostAccentColor(float pct) const;

    // Interaction
    void onMouseDown(float x, float y);
    void onMouseMove(float x, float y);
    void onMouseUp(float x, float y);
    void onMouseWheel(int delta, float x, float y);
    void updateDrag(float x);
    void handleClick(int id, int param);

    // Tray & Hotkeys
    void addTrayIcon();
    void removeTrayIcon();
    void updateTrayTooltip();
    void showTrayMenu();
    void registerHotkeys();
    void unregisterHotkeys();
    void showAndFocusWindow();

    // Audio / Engine sync
    void applyAudioParams(bool immediateEqApo);
    void refreshAudioState();
    void refreshDevicesAndSessions();
    void scheduleEqApoFlush();
    float maxAllowedBoost() const { return settings_.safeMaxCap300 ? 300.0f : 600.0f; }

    // DPI helpers
    float dpiScale() const { return dpi_ / 96.0f; }
    float pxToDip(int px) const { return static_cast<float>(px) / dpiScale(); }

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON appIcon_ = nullptr;
    UINT dpi_ = 96;
    bool trayAdded_ = false;
    bool exiting_ = false;

    // Direct2D / DirectWrite resources
    ID2D1Factory* d2dFactory_ = nullptr;
    ID2D1HwndRenderTarget* rt_ = nullptr;
    ID2D1SolidColorBrush* brush_ = nullptr;
    IDWriteFactory* dwFactory_ = nullptr;
    IDWriteTextFormat* fontTitle_ = nullptr;
    IDWriteTextFormat* fontHero_ = nullptr;
    IDWriteTextFormat* fontHeading_ = nullptr;
    IDWriteTextFormat* fontBody_ = nullptr;
    IDWriteTextFormat* fontBodyBold_ = nullptr;
    IDWriteTextFormat* fontSmall_ = nullptr;
    IDWriteTextFormat* fontSmallCenter_ = nullptr;
    IDWriteTextFormat* fontHeroCenter_ = nullptr;

    // App state
    AppSettings settings_{};
    WasapiEngine wasapi_;
    EqApoBackend eqApo_;
    EqApoStatus eqStatus_{};
    bool eqApoUsingVst_ = false;
    bool eqApoDirty_ = false;
    ULONGLONG lastEqApoWriteMs_ = 0;
    bool startWithWindows_ = false;
    bool trackingMouse_ = false;

    // UI state
    int activeTab_ = 0;  // 0 = Boost, 1 = EQ & Mixer, 2 = Engine & Setup
    float hoverX_ = -1.0f;
    float hoverY_ = -1.0f;
    DragTarget dragTarget_ = DragTarget::None;
    int dragSessionIdx_ = -1;
    std::vector<ClickRegion> clickRegions_;

    // Cached slider rects for dragging
    D2D1_RECT_F boostSliderRect_{};
    D2D1_RECT_F masterSliderRect_{};
    D2D1_RECT_F eqBassRect_{};
    D2D1_RECT_F eqMidRect_{};
    D2D1_RECT_F eqTrebleRect_{};
    std::vector<D2D1_RECT_F> sessionSliderRects_;
    int mixerScrollOffset_ = 0;

    // Live audio telemetry (smoothed for butter-smooth 60 FPS UI)
    float smoothPeakL_ = 0.0f;
    float smoothPeakR_ = 0.0f;
    float holdPeakL_ = 0.0f;
    float holdPeakR_ = 0.0f;
    float smoothGrDb_ = 0.0f;
    bool liveClipping_ = false;
    std::wstring activeDeviceName_ = L"Detecting playback device...";

    // Windows master volume & per-app sessions
    float masterVol01_ = 1.0f;
    bool masterMuted_ = false;
    std::vector<AudioSessionInfo> sessions_;
    std::vector<AudioDeviceInfo> captureDevices_;
    std::vector<AudioDeviceInfo> renderDevices_;
    std::wstring statusNotice_;
    ULONGLONG statusNoticeUntilMs_ = 0;
    int tickCounter_ = 0;
};

} // namespace soundunlocker
