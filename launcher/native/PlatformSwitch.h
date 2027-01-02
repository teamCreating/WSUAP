#pragma once
#include <filesystem>
#include <string>
#include <windows.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>

// Both platforms own their UI thread, session lifetime and native resources.
// Only the two library windows participate. Never activate a guest by title.
namespace wsuap_platform {
namespace fs = std::filesystem;
using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
enum class Platform { ios, mac };
inline constexpr wchar_t iosWindow[] = L"WSUAP.Platform.iOS";

inline fs::path executable() {
    std::wstring text(32768, L'\0');
    auto size = GetModuleFileNameW(nullptr, text.data(), DWORD(text.size()));
    check_bool(size && size < text.size());
    text.resize(size);
    return text;
}

inline HWND libraryWindow(fs::path const &target, bool ios) {
    HWND window{};
    while ((window = FindWindowExW(nullptr, window, nullptr, nullptr))) {
        if (ios && !GetPropW(window, iosWindow))
            continue;
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        winrt::handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        std::wstring path(32768, L'\0');
        DWORD length = DWORD(path.size());
        if (!process || !QueryFullProcessImageNameW(process.get(), 0, path.data(), &length))
            continue;
        path.resize(length);
        std::error_code ec;
        if (_wcsicmp(target.filename().c_str(), fs::path(path).filename().c_str()) ||
            !fs::equivalent(target, path, ec))
            continue;
        return window;
    }
    return nullptr;
}

inline bool macRunning(fs::path const &bin) {
    auto dir = bin / L"wsmyushu";
    return libraryWindow(dir / L"Wsm.Launcher.exe", false) || libraryWindow(dir / L"Wsm.Guest.exe", false);
}

inline void open(Platform platform, fs::path const &file) {
    // WSM's LauncherChannel forwards activation to the correct library, even
    // when it lives in the system tray. Do not bypass that session protocol.
    if (platform == Platform::ios) {
        if (auto window = libraryWindow(file, true)) {
            if (IsIconic(window))
                ShowWindowAsync(window, SW_RESTORE);
            auto popup = GetLastActivePopup(window);
            SetForegroundWindow(popup && IsWindowVisible(popup) ? popup : window);
            return;
        }
    }
    STARTUPINFOW info{};
    info.cb = sizeof(info);
    PROCESS_INFORMATION child{};
    check_bool(CreateProcessW(file.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr,
                              file.parent_path().c_str(), &info, &child));
    AllowSetForegroundWindow(child.dwProcessId);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
}

inline StackPanel picker(HWND owner, Platform active) {
    auto dir = executable().parent_path();
    auto other = active == Platform::ios ? dir / L"wsmyushu/Wsm.Launcher.exe"
                                         : dir.parent_path() / L"WSUAP.Launcher.exe";
    StackPanel panel;
    panel.Orientation(Orientation::Horizontal);
    panel.Spacing(4);
    if (active == Platform::ios) {
        SetPropW(owner, iosWindow, reinterpret_cast<HANDLE>(1));
        std::error_code ec;
        if (!fs::is_regular_file(other, ec))
            return panel; // Standalone iOS build.
    }
    for (auto platform : {Platform::ios, Platform::mac}) {
        bool ios = platform == Platform::ios;
        Primitives::ToggleButton tab;
        tab.Content(box_value(hstring(ios ? L"iOS" : L"macOS (WSM)")));
        tab.Padding({12, 4, 12, 4});
        tab.IsChecked(platform == active);
        tab.IsTabStop(platform != active);
        tab.IsHitTestVisible(platform != active);
        Automation::AutomationProperties::SetAutomationId(tab, ios ? L"PlatformIOS" : L"PlatformMac");
        if (platform != active) {
            tab.Click([owner, platform, other](auto const &sender, auto &&) {
                sender.template as<Primitives::ToggleButton>().IsChecked(false);
                try {
                    open(platform, other);
                } catch (hresult_error const &error) {
                    MessageBoxW(owner, error.message().c_str(), other.filename().c_str(), MB_OK | MB_ICONERROR);
                }
            });
        }
        panel.Children().Append(tab);
    }
    return panel;
}
} // namespace wsuap_platform
