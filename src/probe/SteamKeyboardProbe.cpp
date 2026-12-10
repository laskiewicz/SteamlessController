#include "app/SteamKeyboard.h"
#include "steam/SteamController.h"

#include <Windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kProbeClass[] = L"SteamlessKeyboardProbeTarget";
std::wstring g_received;
std::vector<WPARAM> g_receivedKeys;

LRESULT CALLBACK TargetProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_CHAR) {
        g_received.push_back(static_cast<wchar_t>(wParam));
        return 0;
    }
    if (message == WM_KEYDOWN) {
        g_receivedKeys.push_back(wParam);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool Check(bool condition, const char* description) {
    std::printf("  %s  %s\n", condition ? "PASS" : "FAIL", description);
    return condition;
}

void PumpFor(DWORD milliseconds) {
    const ULONGLONG until = GetTickCount64() + milliseconds;
    MSG message{};
    do {
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(1);
    } while (GetTickCount64() < until);
}

std::array<std::uint8_t, 30> EmptyReport() {
    std::array<std::uint8_t, 30> report{};
    report[0] = SteamController::REPORT_STATE;
    return report;
}

void Feed(const std::array<std::uint8_t, 30>& report,
          bool leftClick = false, bool rightClick = false) {
    SteamKeyboard::HandleControllerReport(report.data(), report.size(), leftClick, rightClick);
    PumpFor(35);
}

POINT KeyCenter(HWND hwnd, int row, int col) {
    RECT client{};
    GetClientRect(hwnd, &client);
    const std::vector<std::vector<float>> widths{
        {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
        {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1.4f},
        {1.4f, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
        {1.6f, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1.7f},
        {2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2},
        {1.2f, 6, 1.2f, 1.2f, 1.2f, 1.4f},
    };
    constexpr int outerX = 12;
    constexpr int outerY = 12;
    constexpr int bottom = 12;
    constexpr int rowGap = 6;
    constexpr int keyGap = 4;
    const auto& rowWidths = widths[static_cast<std::size_t>(row)];
    float totalWeight = 0;
    for (float width : rowWidths) totalWeight += width;
    const int available = client.right - outerX * 2
        - keyGap * (static_cast<int>(rowWidths.size()) - 1);
    const float unit = static_cast<float>(available) / totalWeight;
    const int rowHeight = (std::max)(28, static_cast<int>(
        (client.bottom - outerY - bottom - rowGap * (static_cast<int>(widths.size()) - 1))
            / static_cast<int>(widths.size())));

    float before = 0;
    for (int i = 0; i < col; ++i) before += rowWidths[static_cast<std::size_t>(i)];
    const float left = outerX + before * unit + col * keyGap;
    const float width = rowWidths[static_cast<std::size_t>(col)] * unit;
    return {
        static_cast<LONG>(std::lround(left + width / 2.0f)),
        outerY + row * (rowHeight + rowGap) + rowHeight / 2,
    };
}

std::int16_t PadAxisForX(int x, int width, double center) {
    return static_cast<std::int16_t>(std::lround(
        (static_cast<double>(x) / width - center) * 131072.0 / 1.2));
}

std::int16_t PadAxisForY(int y, int height) {
    return static_cast<std::int16_t>(std::lround(
        (0.5 - static_cast<double>(y) / height) * 65536.0 / 1.2));
}

bool CheckText(wchar_t expected, const char* description) {
    const bool match = g_received.size() == 1 && g_received[0] == expected;
    const bool passed = Check(match, description);
    g_received.clear();
    return passed;
}

bool CheckKeyDown(WPARAM expected, const char* description) {
    const bool match = std::find(g_receivedKeys.begin(), g_receivedKeys.end(), expected)
        != g_receivedKeys.end();
    const bool passed = Check(match, description);
    g_receivedKeys.clear();
    return passed;
}

}  // namespace

int main() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool originalCaps = (GetKeyState(VK_CAPITAL) & 1) != 0;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TargetProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kProbeClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        std::puts("Could not register the keyboard probe target window");
        return 1;
    }

    const HWND previousForeground = GetForegroundWindow();
    POINT originalCursor{};
    GetCursorPos(&originalCursor);
    HWND target = CreateWindowExW(0, kProbeClass, L"Steam Keyboard Probe",
        WS_OVERLAPPEDWINDOW, 80, 80, 360, 140, nullptr, nullptr,
        wc.hInstance, nullptr);
    if (!target) {
        std::puts("Could not create the keyboard probe target window");
        return 1;
    }
    ShowWindow(target, SW_SHOW);
    SetForegroundWindow(target);
    SetFocus(target);
    PumpFor(50);

    bool ok = Check(GetForegroundWindow() == target, "probe target receives focus");
    if (ok) ok = Check(SteamKeyboard::Initialize(wc.hInstance, target),
                       "keyboard window initializes");
    if (ok) {
        SteamKeyboard::Toggle();
        PumpFor(50);
        ok &= Check(SteamKeyboard::IsOpen(), "keyboard opens");
        ok &= Check(GetForegroundWindow() == target, "keyboard does not steal focus");
    }

    const HWND keyboard = FindWindowW(L"SteamlessControllerKeyboard", nullptr);
    if (ok && keyboard) {
        auto report = EmptyReport();
        report[2] = SteamController::BTN_A;
        Feed(report);
        Feed(EmptyReport());
        ok &= CheckText(L'g', "A selects the initial home-row key");

        RECT client{};
        GetClientRect(keyboard, &client);
        const POINT g = KeyCenter(keyboard, 3, 5);
        report = EmptyReport();
        report[5] = SteamController::BTN_TP_LT;
        const auto leftX = PadAxisForX(g.x, client.right, 0.25);
        const auto padY = PadAxisForY(g.y, client.bottom);
        std::memcpy(report.data() + 18, &leftX, sizeof(leftX));
        std::memcpy(report.data() + 20, &padY, sizeof(padY));
        Feed(report, true, false);
        Feed(EmptyReport());
        ok &= CheckText(L'g', "left trackpad independently points and selects");

        const POINT h = KeyCenter(keyboard, 3, 6);
        report = EmptyReport();
        report[4] = SteamController::BTN_TP_RT;
        const auto rightX = PadAxisForX(h.x, client.right, 0.75);
        std::memcpy(report.data() + 24, &rightX, sizeof(rightX));
        std::memcpy(report.data() + 26, &padY, sizeof(padY));
        Feed(report, false, true);
        Feed(EmptyReport());
        ok &= CheckText(L'h', "right trackpad has an independent cursor");

        report = EmptyReport();
        report[2] = SteamController::BTN_A;
        report[3] = SteamController::BTN_DPAD_RT;
        Feed(report);
        Feed(EmptyReport());
        ok &= CheckText(L'h', "D-pad navigation happens before A selects");

        const POINT f1 = KeyCenter(keyboard, 0, 0);
        report = EmptyReport();
        report[5] = SteamController::BTN_TP_LT;
        const auto f1X = PadAxisForX(f1.x, client.right, 0.25);
        const auto f1Y = PadAxisForY(f1.y, client.bottom);
        std::memcpy(report.data() + 18, &f1X, sizeof(f1X));
        std::memcpy(report.data() + 20, &f1Y, sizeof(f1Y));
        Feed(report, true, false);
        Feed(EmptyReport());
        ok &= CheckKeyDown(VK_F1, "F1 key sends the F1 virtual key");

        const POINT f12 = KeyCenter(keyboard, 0, 11);
        report = EmptyReport();
        report[4] = SteamController::BTN_TP_RT;
        const auto f12X = PadAxisForX(f12.x, client.right, 0.75);
        const auto f12Y = PadAxisForY(f12.y, client.bottom);
        std::memcpy(report.data() + 24, &f12X, sizeof(f12X));
        std::memcpy(report.data() + 26, &f12Y, sizeof(f12Y));
        Feed(report, false, true);
        Feed(EmptyReport());
        ok &= CheckKeyDown(VK_F12, "F12 key sends the F12 virtual key");

        POINT before{10, 10};
        SetCursorPos(before.x, before.y);
        report = EmptyReport();
        const std::int16_t stickX = 32767;
        std::memcpy(report.data() + 14, &stickX, sizeof(stickX));
        Feed(report);
        POINT after{};
        GetCursorPos(&after);
        ok &= Check(after.x > before.x, "right stick moves the system mouse");
        Feed(EmptyReport());

        SteamKeyboard::Close();
        PumpFor(260);
        ok &= Check(!SteamKeyboard::IsOpen(), "keyboard trigger can explicitly close the overlay");
        SteamKeyboard::Toggle();
        PumpFor(300);
        ok &= Check(SteamKeyboard::IsOpen(), "keyboard can be opened again after closing");
        report = EmptyReport();
        report[5] = SteamController::BTN_LT_FULL;
        Feed(report);
        report[2] = SteamController::BTN_A;
        Feed(report);
        Feed(EmptyReport());
        ok &= CheckText(L'G', "L2 Shift applies to the selected character");

        report = EmptyReport();
        report[3] = SteamController::BTN_LS;
        Feed(report);
        Feed(EmptyReport());
        report = EmptyReport();
        report[2] = SteamController::BTN_A;
        Feed(report);
        Feed(EmptyReport());
        ok &= CheckText(originalCaps ? L'g' : L'G',
                        "L3 toggles system Caps Lock for typed characters");
        report = EmptyReport();
        report[3] = SteamController::BTN_LS;
        Feed(report);
        Feed(EmptyReport());
    } else if (ok) {
        ok &= Check(false, "keyboard window handle is available");
    }

    HWND edit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, 320, 30, target, nullptr, wc.hInstance, nullptr);
    if (edit) {
        SteamKeyboard::Close();
        PumpFor(300);
        SetFocus(edit);
        SteamKeyboard::Toggle();
        PumpFor(50);
        ok &= Check(GetForegroundWindow() == target && GetFocus() == edit,
                    "opening keyboard preserves text-field focus");

        auto report = EmptyReport();
        report[2] = SteamController::BTN_A;
        Feed(report);
        Feed(EmptyReport());
        wchar_t text[8]{};
        GetWindowTextW(edit, text, static_cast<int>(std::size(text)));
        const wchar_t expected = originalCaps ? L'G' : L'g';
        ok &= Check(std::wstring(text) == std::wstring(1, expected),
                    "keyboard types into the still-focused text field");
    } else {
        ok &= Check(false, "text-field focus probe initializes");
    }

    SteamKeyboard::Shutdown();
    if (((GetKeyState(VK_CAPITAL) & 1) != 0) != originalCaps) {
        INPUT caps{};
        caps.type = INPUT_KEYBOARD;
        caps.ki.wVk = VK_CAPITAL;
        SendInput(1, &caps, sizeof(caps));
        caps.ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(1, &caps, sizeof(caps));
    }
    DestroyWindow(target);
    SetCursorPos(originalCursor.x, originalCursor.y);
    if (previousForeground && IsWindow(previousForeground))
        SetForegroundWindow(previousForeground);
    std::printf("%s\n", ok ? "all keyboard checks passed" : "keyboard checks failed");
    return ok ? 0 : 1;
}
