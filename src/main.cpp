#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include "ui/main_window.hpp"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

int runSelfTest() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    soundunlocker::WasapiEngine engine;
    auto renders = engine.listRenderDevices();
    auto captures = engine.listCaptureDevices();
    soundunlocker::EqApoBackend eq;
    auto st = eq.detect();

    soundunlocker::AppSettings settings;
    soundunlocker::loadSettings(settings);

    std::printf(
        "SoundUnlocker self-test OK: render_devices=%zu capture_devices=%zu eqapo_installed=%d\n",
        renders.size(),
        captures.size(),
        st.installed ? 1 : 0);

    CoUninitialize();
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrev*/, LPWSTR lpCmdLine, int /*nCmdShow*/) {
    std::wstring cmdLine = lpCmdLine ? lpCmdLine : L"";
    if (cmdLine.find(L"--self-test") != std::wstring::npos) {
        return runSelfTest();
    }

    // Per-monitor DPI awareness (Windows 10/11 crisp scaling)
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetDpiCtxFn>(reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (fn) {
            fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        } else {
            SetProcessDPIAware();
        }
    }

    // Single-instance check: focus existing window if already running
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\SoundUnlocker_SingleInstance_v1");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(soundunlocker::MainWindow::kWindowClassName, nullptr);
        if (existing) {
            PostMessageW(existing, soundunlocker::WM_APP_SHOW_WINDOW, 0, 0);
        }
        CloseHandle(hMutex);
        return 0;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool startMinimized = (cmdLine.find(L"--minimized") != std::wstring::npos);

    int exitCode = 0;
    {
        soundunlocker::MainWindow win;
        if (win.create(hInstance, startMinimized)) {
            exitCode = win.runMessageLoop();
        } else {
            exitCode = 1;
        }
    }

    if (SUCCEEDED(hr)) {
        CoUninitialize();
    }
    if (hMutex) {
        ReleaseMutex(hMutex);
        CloseHandle(hMutex);
    }
    return exitCode;
}
