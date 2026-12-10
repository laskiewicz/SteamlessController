#include "SteamKeyboard.h"

#include "EventLog.h"
#include "InputInjection.h"
#include "steam/SteamController.h"
#include "resource.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cwchar>
#include <cstring>
#include <gdiplus.h>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <shlwapi.h>
#include <Windowsx.h>

namespace {

constexpr wchar_t kWindowClass[] = L"SteamlessControllerKeyboard";
constexpr UINT kToggleMessage = WM_APP + 0x60;
constexpr UINT kInputMessage = WM_APP + 0x61;
constexpr UINT kCloseMessage = WM_APP + 0x62;
constexpr UINT_PTR kAnimationTimer = 0x4b;
constexpr UINT kAnimationFrameMs = 15;
constexpr UINT kOpenAnimationMs = 260;
constexpr UINT kCloseAnimationMs = 180;
constexpr int kAnimationSlidePixels = 18;

enum InputBit : std::uint32_t {
    Up       = 1u << 0,
    Down     = 1u << 1,
    Left     = 1u << 2,
    Right    = 1u << 3,
    A        = 1u << 4,
    B        = 1u << 5,
    X        = 1u << 6,
    Y        = 1u << 7,
    LeftStick  = 1u << 8,
    RightStick = 1u << 9,
    LeftTrigger = 1u << 10,
    RightTrigger = 1u << 11,
    LeftPadClick = 1u << 12,
    RightPadClick = 1u << 13,
    Steam      = 1u << 14,
    View       = 1u << 15,
    Start      = 1u << 16,
    LeftGrip   = 1u << 17,
    RightPaddle = 1u << 18,
};

struct TrackpadState {
    std::int16_t x = 0;
    std::int16_t y = 0;
    bool touching = false;
};

TrackpadState UnpackTrackpadState(std::uint64_t packed);

enum class KeyKind {
    Character,
    Function,
    Backspace,
    Tab,
    Caps,
    Enter,
    Shift,
    Emoji,
    Space,
    LeftArrow,
    RightArrow,
    Paste,
    Move,
};

struct Key {
    const wchar_t* label;
    const wchar_t* shifted;
    KeyKind kind;
    float width;
    const wchar_t* capsLabel = nullptr;
    WORD virtualKey = 0;
};

const std::vector<std::vector<Key>> kQwertyKeys = {
    {
        {L"F1", L"", KeyKind::Function, 1, nullptr, VK_F1},
        {L"F2", L"", KeyKind::Function, 1, nullptr, VK_F2},
        {L"F3", L"", KeyKind::Function, 1, nullptr, VK_F3},
        {L"F4", L"", KeyKind::Function, 1, nullptr, VK_F4},
        {L"F5", L"", KeyKind::Function, 1, nullptr, VK_F5},
        {L"F6", L"", KeyKind::Function, 1, nullptr, VK_F6},
        {L"F7", L"", KeyKind::Function, 1, nullptr, VK_F7},
        {L"F8", L"", KeyKind::Function, 1, nullptr, VK_F8},
        {L"F9", L"", KeyKind::Function, 1, nullptr, VK_F9},
        {L"F10", L"", KeyKind::Function, 1, nullptr, VK_F10},
        {L"F11", L"", KeyKind::Function, 1, nullptr, VK_F11},
        {L"F12", L"", KeyKind::Function, 1, nullptr, VK_F12},
    },
    {
        {L"`", L"~", KeyKind::Character, 1}, {L"1", L"!", KeyKind::Character, 1},
        {L"2", L"@", KeyKind::Character, 1}, {L"3", L"#", KeyKind::Character, 1},
        {L"4", L"$", KeyKind::Character, 1}, {L"5", L"%", KeyKind::Character, 1},
        {L"6", L"^", KeyKind::Character, 1}, {L"7", L"&", KeyKind::Character, 1},
        {L"8", L"*", KeyKind::Character, 1}, {L"9", L"(", KeyKind::Character, 1},
        {L"0", L")", KeyKind::Character, 1}, {L"-", L"_", KeyKind::Character, 1},
        {L"=", L"+", KeyKind::Character, 1}, {L"Backspace", L"", KeyKind::Backspace, 1.4f},
    },
    {
        {L"Tab", L"", KeyKind::Tab, 1.4f}, {L"q", L"Q", KeyKind::Character, 1},
        {L"w", L"W", KeyKind::Character, 1}, {L"e", L"E", KeyKind::Character, 1},
        {L"r", L"R", KeyKind::Character, 1}, {L"t", L"T", KeyKind::Character, 1},
        {L"y", L"Y", KeyKind::Character, 1}, {L"u", L"U", KeyKind::Character, 1},
        {L"i", L"I", KeyKind::Character, 1}, {L"o", L"O", KeyKind::Character, 1},
        {L"p", L"P", KeyKind::Character, 1}, {L"[", L"{", KeyKind::Character, 1},
        {L"]", L"}", KeyKind::Character, 1}, {L"\\", L"|", KeyKind::Character, 1},
    },
    {
        {L"Caps", L"", KeyKind::Caps, 1.6f}, {L"a", L"A", KeyKind::Character, 1},
        {L"s", L"S", KeyKind::Character, 1}, {L"d", L"D", KeyKind::Character, 1},
        {L"f", L"F", KeyKind::Character, 1}, {L"g", L"G", KeyKind::Character, 1},
        {L"h", L"H", KeyKind::Character, 1}, {L"j", L"J", KeyKind::Character, 1},
        {L"k", L"K", KeyKind::Character, 1}, {L"l", L"L", KeyKind::Character, 1},
        {L";", L":", KeyKind::Character, 1}, {L"'", L"\"", KeyKind::Character, 1},
        {L"Enter", L"", KeyKind::Enter, 1.7f},
    },
    {
        {L"Shift", L"", KeyKind::Shift, 2.0f}, {L"z", L"Z", KeyKind::Character, 1},
        {L"x", L"X", KeyKind::Character, 1}, {L"c", L"C", KeyKind::Character, 1},
        {L"v", L"V", KeyKind::Character, 1}, {L"b", L"B", KeyKind::Character, 1},
        {L"n", L"N", KeyKind::Character, 1}, {L"m", L"M", KeyKind::Character, 1},
        {L",", L"<", KeyKind::Character, 1}, {L".", L">", KeyKind::Character, 1},
        {L"/", L"?", KeyKind::Character, 1}, {L"Shift", L"", KeyKind::Shift, 2.0f},
    },
    {
        {L"Emoji", L"", KeyKind::Emoji, 1.2f}, {L"Space", L"", KeyKind::Space, 6.0f},
        {L"\x25C0", L"\x25B2", KeyKind::LeftArrow, 1.2f},
        {L"\x25B6", L"\x25BC", KeyKind::RightArrow, 1.2f},
        {L"Paste", L"Copy", KeyKind::Paste, 1.2f},
        {L"Move", L"", KeyKind::Move, 1.4f},
    },
};

constexpr int kNumberRow = 1;
constexpr int kTopLetterRow = 2;
constexpr int kHomeRow = 3;
constexpr int kBottomLetterRow = 4;

std::vector<std::vector<Key>> g_keys = kQwertyKeys;

std::atomic<HWND> g_hwnd{nullptr};
std::atomic<std::uint32_t> g_previousInput{0};
std::atomic<std::uint32_t> g_currentInput{0};
std::atomic<bool> g_isOpen{false};
std::atomic<bool> g_postErrorLogged{false};
std::atomic<bool> g_initErrorLogged{false};
std::atomic<bool> g_paintBufferErrorLogged{false};
std::atomic<bool> g_mouseMoveErrorLogged{false};
std::atomic<bool> g_animationErrorLogged{false};
std::atomic<std::uint64_t> g_leftTrackpadState{0};
std::atomic<std::uint64_t> g_rightTrackpadState{0};
std::atomic<std::uint32_t> g_leftStickState{0};
std::atomic<std::uint32_t> g_rightStickState{0};
TrackpadState g_previousLeftTrackpad;
TrackpadState g_previousRightTrackpad;

int g_cursorRow = kHomeRow;
int g_cursorCol = 5;
int g_position = 0;
bool g_shiftHeld = false;
bool g_shiftLatched = false;
bool g_shiftKeyDown = false;
bool g_caps = false;
bool g_leftTriggerClickRole = false;
bool g_enterKeyDown = false;
bool g_spaceKeyDown = false;
bool g_steamWasPressed = false;
bool g_sawSteamAction = false;
bool g_viewWasPressed = false;
bool g_startWasPressed = false;
bool g_altHeldForTab = false;
bool g_xWasPressed = false;
bool g_mouseDown = false;
bool g_mouseAnchorValid = false;
POINT g_mouseAnchor{};
bool g_sessionInputInitialized = false;
bool g_triggerRoleNeedsInit = true;
int g_mousePressRow = -1;
int g_mousePressCol = -1;
int g_leftHoverRow = -1;
int g_leftHoverCol = -1;
int g_rightHoverRow = -1;
int g_rightHoverCol = -1;
bool g_emojiOpen = false;
std::uint64_t g_nextBackspaceAt = 0;
std::uint64_t g_nextSelectRepeatAt = 0;
std::uint64_t g_nextMouseRepeatAt = 0;
std::uint64_t g_nextLeftClickRepeatAt = 0;
std::uint64_t g_nextRightClickRepeatAt = 0;
std::uint64_t g_nextLeftStickAt = 0;
std::uint64_t g_nextMediaStickAt = 0;
std::uint64_t g_openedAt = 0;
std::uint32_t g_leftStickZone = 0;
std::uint32_t g_mediaStickZone = 0;
std::uint64_t g_lastMouseMoveAt = 0;
double g_mouseAccumX = 0.0;
double g_mouseAccumY = 0.0;
bool g_isClosing = false;
double g_animationFrom = 0.0;
double g_animationTo = 0.0;
double g_animationProgress = 0.0;
ULONGLONG g_animationStartedAt = 0;
RECT g_animationTarget{};

struct Palette {
    COLORREF background;
    COLORREF key;
    COLORREF modifier;
    COLORREF accent;
    COLORREF text;
    COLORREF accentText;
    COLORREF muted;
};

struct ControllerBadgeIcon {
    IStream* stream = nullptr;
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
};

ULONG_PTR g_gdiplusToken = 0;
ControllerBadgeIcon g_xBadgeIcon;
ControllerBadgeIcon g_yBadgeIcon;

void LoadControllerBadgeIcon(HINSTANCE instance, int resourceId,
                             ControllerBadgeIcon& icon, const char* name) {
    HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(resourceId),
                                   MAKEINTRESOURCEW(10));
    if (!resource) {
        EventLog::Write("STEAMKB: %s icon resource was not found (err=%lu)",
                        name, GetLastError());
        return;
    }
    HGLOBAL loaded = LoadResource(instance, resource);
    const DWORD size = SizeofResource(instance, resource);
    const BYTE* bytes = loaded
        ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
    if (!bytes || size == 0) {
        EventLog::Write("STEAMKB: %s icon resource could not be loaded (err=%lu)",
                        name, GetLastError());
        return;
    }
    icon.stream = SHCreateMemStream(bytes, size);
    if (!icon.stream) {
        EventLog::Write("STEAMKB: %s icon stream creation failed (err=%lu)",
                        name, GetLastError());
        return;
    }
    icon.bitmap = std::make_unique<Gdiplus::Bitmap>(icon.stream, FALSE);
    if (!icon.bitmap || icon.bitmap->GetLastStatus() != Gdiplus::Ok) {
        EventLog::Write("STEAMKB: %s icon decode failed", name);
        icon.bitmap.reset();
        icon.stream->Release();
        icon.stream = nullptr;
    }
}

void ReleaseControllerBadgeIcon(ControllerBadgeIcon& icon) {
    icon.bitmap.reset();
    if (icon.stream) {
        icon.stream->Release();
        icon.stream = nullptr;
    }
}

constexpr std::array<Palette, 8> kPalettes{{
    {RGB(0x23, 0x26, 0x2e), RGB(0x0e, 0x14, 0x1b), RGB(0x00, 0x00, 0x00),
     RGB(0x1a, 0x9f, 0xff), RGB(0xff, 0xff, 0xff), RGB(0x0e, 0x14, 0x1b), RGB(0xff, 0xff, 0xff)},
    {RGB(0x01, 0x0f, 0x02), RGB(0x0c, 0x18, 0x0f), RGB(0x10, 0x27, 0x17),
     RGB(0x19, 0xe0, 0x15), RGB(0x19, 0xe0, 0x15), RGB(0x0c, 0x18, 0x0f), RGB(0x0d, 0x62, 0x1a)},
    {RGB(0x02, 0x06, 0x09), RGB(0x04, 0x09, 0x0c), RGB(0x10, 0x22, 0x27),
     RGB(0x45, 0x13, 0x34), RGB(0x15, 0xd4, 0xe0), RGB(0xf1, 0x32, 0x92), RGB(0x0d, 0x57, 0x5d)},
    {RGB(0x3a, 0x07, 0x16), RGB(0x5a, 0x0c, 0x1e), RGB(0x75, 0x0e, 0x25),
     RGB(0xee, 0x19, 0x3c), RGB(0xe9, 0x3d, 0x5a), RGB(0x4e, 0x0b, 0x1a), RGB(0xe9, 0x3d, 0x5a)},
    {RGB(0x16, 0x09, 0x4d), RGB(0x39, 0x0f, 0x7f), RGB(0x4f, 0x04, 0xad),
     RGB(0x95, 0x34, 0xf7), RGB(0xb8, 0x70, 0xff), RGB(0x32, 0x10, 0x55), RGB(0xb8, 0x70, 0xff)},
    {RGB(0x16, 0x37, 0x65), RGB(0x18, 0x47, 0x78), RGB(0x1a, 0x62, 0x9b),
     RGB(0x1b, 0xa0, 0xec), RGB(0x41, 0xb9, 0xfd), RGB(0x09, 0x28, 0x4d), RGB(0x41, 0xb9, 0xfd)},
    {RGB(0x0c, 0x62, 0x63), RGB(0x10, 0x79, 0x72), RGB(0x14, 0x95, 0x84),
     RGB(0x12, 0xfc, 0xc9), RGB(0x12, 0xfc, 0xc9), RGB(0x0f, 0x58, 0x49), RGB(0x14, 0xb7, 0x94)},
    {RGB(0x4b, 0x1d, 0x12), RGB(0x6e, 0x2d, 0x14), RGB(0x89, 0x3d, 0x1b),
     RGB(0xff, 0x7b, 0x2e), RGB(0xff, 0x95, 0x58), RGB(0x5a, 0x2b, 0x10), RGB(0xff, 0x95, 0x58)},
}};

Palette g_palette = kPalettes[0];
SteamKeyboard::Skin g_skin = SteamKeyboard::Skin::DefaultTheme;
SteamKeyboard::SizePreset g_size = SteamKeyboard::SizePreset::Medium;
SteamKeyboard::LayoutPreset g_layout = SteamKeyboard::LayoutPreset::Qwerty;
SteamKeyboard::TransparencyLevel g_transparency = SteamKeyboard::TransparencyLevel::Off;

BYTE WindowAlpha() {
    switch (g_transparency) {
    case SteamKeyboard::TransparencyLevel::Low: return 220;
    case SteamKeyboard::TransparencyLevel::Medium: return 190;
    case SteamKeyboard::TransparencyLevel::High: return 160;
    default: return 255;
    }
}

void ConfigureLayout(SteamKeyboard::LayoutPreset layout) {
    g_layout = layout == SteamKeyboard::LayoutPreset::Azerty
        ? SteamKeyboard::LayoutPreset::Azerty : SteamKeyboard::LayoutPreset::Qwerty;
    g_keys = kQwertyKeys;
    if (g_layout != SteamKeyboard::LayoutPreset::Azerty) return;

    auto replace = [](std::size_t row, std::size_t col,
                      const wchar_t* label, const wchar_t* shifted,
                      const wchar_t* capsLabel = nullptr) {
        g_keys[row][col].label = label;
        g_keys[row][col].shifted = shifted;
        g_keys[row][col].capsLabel = capsLabel;
    };

    replace(kNumberRow, 0, L"\u00b2", L"~");
    const wchar_t* numbers[] = {
        L"&", L"\u00e9", L"\"", L"'", L"(", L"-", L"\u00e8", L"_", L"\u00e7", L"\u00e0",
    };
    const wchar_t* shiftedNumbers[] = {
        L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"0",
    };
    for (std::size_t i = 0; i < std::size(numbers); ++i)
        replace(kNumberRow, i + 1, numbers[i], shiftedNumbers[i]);
    replace(kNumberRow, 11, L")", L"\u00b0");
    replace(kNumberRow, 12, L"=", L"+");

    const wchar_t* firstLetters[] = {
        L"a", L"z", L"e", L"r", L"t", L"y", L"u", L"i", L"o", L"p",
    };
    const wchar_t* shiftedFirstLetters[] = {
        L"A", L"Z", L"E", L"R", L"T", L"Y", L"U", L"I", L"O", L"P",
    };
    for (std::size_t i = 0; i < std::size(firstLetters); ++i)
        replace(kTopLetterRow, i + 1, firstLetters[i], shiftedFirstLetters[i]);
    replace(kTopLetterRow, 11, L"^", L"\u00a8");
    replace(kTopLetterRow, 12, L"$", L"\u00a3");
    replace(kTopLetterRow, 13, L"*", L"\u00b5");

    const wchar_t* secondLetters[] = {
        L"q", L"s", L"d", L"f", L"g", L"h", L"j", L"k", L"l", L"m",
    };
    const wchar_t* shiftedSecondLetters[] = {
        L"Q", L"S", L"D", L"F", L"G", L"H", L"J", L"K", L"L", L"M",
    };
    for (std::size_t i = 0; i < std::size(secondLetters); ++i)
        replace(kHomeRow, i + 1, secondLetters[i], shiftedSecondLetters[i]);
    replace(kHomeRow, 11, L"\u00f9", L"%", L"\u00d9");

    replace(kBottomLetterRow, 1, L"w", L"W");
    replace(kBottomLetterRow, 7, L",", L"?");
    replace(kBottomLetterRow, 8, L";", L".");
    replace(kBottomLetterRow, 9, L":", L"/");
    replace(kBottomLetterRow, 10, L"!", L"\u00a7");
}

void ApplyWindowAlpha(HWND hwnd) {
    const BYTE alpha = static_cast<BYTE>(std::lround(WindowAlpha() * g_animationProgress));
    if (hwnd && !SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA))
        EventLog::Write("STEAMKB: setting keyboard opacity failed (err=%lu)", GetLastError());
}

bool SetKeyboardAlpha(HWND hwnd, BYTE alpha) {
    if (SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA)) return true;
    if (!g_animationErrorLogged.exchange(true))
        EventLog::Write("STEAMKB: keyboard animation opacity failed (err=%lu)", GetLastError());
    return false;
}

COLORREF MixColor(COLORREF from, COLORREF to, int amount) {
    const int inverse = 255 - amount;
    return RGB((GetRValue(from) * inverse + GetRValue(to) * amount) / 255,
               (GetGValue(from) * inverse + GetGValue(to) * amount) / 255,
               (GetBValue(from) * inverse + GetBValue(to) * amount) / 255);
}

bool StartAnimationTimer(HWND hwnd) {
    if (SetTimer(hwnd, kAnimationTimer, kAnimationFrameMs, nullptr)) return true;
    if (!g_animationErrorLogged.exchange(true))
        EventLog::Write("STEAMKB: keyboard animation timer failed (err=%lu)", GetLastError());
    return false;
}

bool ShiftOn() {
    return g_shiftHeld || g_shiftLatched;
}

bool IsLetter(const Key& key) {
    if (key.kind != KeyKind::Character) return false;
    const wchar_t c = key.label[0];
    return (c >= L'a' && c <= L'z') || key.capsLabel != nullptr;
}

void SendKey(WORD key, bool down) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    InputInjection::Send(input, "steam-keyboard");
}

void SetHeldKey(WORD key, bool down, bool& held) {
    if (held == down) return;
    SendKey(key, down);
    held = down;
}

void TapKey(WORD key) {
    SendKey(key, true);
    SendKey(key, false);
}

void TapUnicode(wchar_t value) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wScan = value;
    input.ki.dwFlags = KEYEVENTF_UNICODE;
    InputInjection::Send(input, "steam-keyboard");
    input.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    InputInjection::Send(input, "steam-keyboard");
}

void TapChord(WORD modifier, WORD key) {
    SendKey(modifier, true);
    TapKey(key);
    SendKey(modifier, false);
}

void SetShiftKeyDown(bool down) {
    SetHeldKey(VK_LSHIFT, down, g_shiftKeyDown);
}

void UpdateShiftKey() {
    SetShiftKeyDown(ShiftOn());
}

void TapChordWithoutShift(WORD modifier, WORD key) {
    const bool restoreShift = g_shiftKeyDown;
    if (restoreShift) SetShiftKeyDown(false);
    TapChord(modifier, key);
    if (restoreShift) SetShiftKeyDown(true);
}

bool IsRepeatable(const Key& key) {
    return key.kind == KeyKind::Backspace
        || key.kind == KeyKind::LeftArrow
        || key.kind == KeyKind::RightArrow;
}

bool CapsLockOn() {
    return (GetKeyState(VK_CAPITAL) & 1) != 0;
}

RECT KeyRectangles(HWND hwnd, int rowIndex, std::vector<RECT>* all = nullptr) {
    RECT client{};
    GetClientRect(hwnd, &client);
    constexpr int outerX = 12;
    constexpr int outerY = 12;
    constexpr int bottom = 12;
    constexpr int rowGap = 6;
    constexpr int keyGap = 4;
    const int rowHeight = (std::max)(28, static_cast<int>(
        (client.bottom - outerY - bottom - rowGap * (static_cast<int>(g_keys.size()) - 1))
            / static_cast<int>(g_keys.size())));
    const int y = outerY + rowIndex * (rowHeight + rowGap);
    const auto& row = g_keys[static_cast<std::size_t>(rowIndex)];
    float totalWeight = 0;
    for (const auto& key : row) totalWeight += key.width;
    const int available = client.right - outerX * 2 - keyGap * (static_cast<int>(row.size()) - 1);
    const float unit = static_cast<float>(available) / totalWeight;
    int x = outerX;
    RECT selected{};
    for (std::size_t col = 0; col < row.size(); ++col) {
        const int width = static_cast<int>(std::lround(row[col].width * unit));
        RECT rect{x, y, x + width, y + rowHeight};
        if (all) all->push_back(rect);
        if (static_cast<int>(col) == g_cursorCol) selected = rect;
        x += width + keyGap;
    }
    return selected;
}

std::vector<RECT> RowRectangles(HWND hwnd, int rowIndex) {
    std::vector<RECT> result;
    result.reserve(g_keys[static_cast<std::size_t>(rowIndex)].size());
    KeyRectangles(hwnd, rowIndex, &result);
    return result;
}

POINT TrackpadPoint(HWND hwnd, const TrackpadState& touch, bool left) {
    RECT client{};
    GetClientRect(hwnd, &client);
    const double centerX = left ? 0.25 : 0.75;
    return {
        static_cast<LONG>(std::lround(client.right *
            (centerX + 1.2 * touch.x / 131072.0))),
        static_cast<LONG>(std::lround(client.bottom *
            (0.5 - 1.2 * touch.y / 65536.0))),
    };
}

std::pair<int, int> KeyAtPoint(HWND hwnd, POINT point) {
    constexpr int rowGap = 6;
    constexpr int keyGap = 4;
    int rowIndex = static_cast<int>(g_keys.size()) - 1;
    for (std::size_t row = 0; row < g_keys.size(); ++row) {
        const auto rects = RowRectangles(hwnd, static_cast<int>(row));
        if (!rects.empty() && point.y < rects.front().bottom + rowGap) {
            rowIndex = static_cast<int>(row);
            break;
        }
    }
    const auto rects = RowRectangles(hwnd, rowIndex);
    for (std::size_t col = 0; col < rects.size(); ++col)
        if (point.x < rects[col].right + keyGap)
            return {rowIndex, static_cast<int>(col)};
    return {-1, -1};
}

std::pair<int, int> NearestKeyAtPoint(HWND hwnd, POINT point) {
    int bestRow = -1;
    std::int64_t bestYDistance = LLONG_MAX;
    for (std::size_t row = 0; row < g_keys.size(); ++row) {
        const auto rects = RowRectangles(hwnd, static_cast<int>(row));
        if (rects.empty()) continue;
        const int top = rects.front().top;
        const int bottom = rects.front().bottom;
        const std::int64_t distance = point.y < top ? top - point.y
            : point.y >= bottom ? point.y - bottom + 1 : 0;
        if (distance < bestYDistance) {
            bestYDistance = distance;
            bestRow = static_cast<int>(row);
        }
    }
    if (bestRow < 0) return {-1, -1};

    const auto rects = RowRectangles(hwnd, bestRow);
    int bestCol = 0;
    int bestXDistance = INT_MAX;
    for (std::size_t col = 0; col < rects.size(); ++col) {
        const RECT& rect = rects[col];
        const int center = (rect.left + rect.right) / 2;
        const int distance = std::abs(center - point.x);
        if (PtInRect(&rect, point)) return {bestRow, static_cast<int>(col)};
        if (distance < bestXDistance) {
            bestXDistance = distance;
            bestCol = static_cast<int>(col);
        }
    }
    return {bestRow, bestCol};
}

std::wstring DisplayLabel(const Key& key) {
    if (key.kind == KeyKind::Character) {
        const bool upper = ShiftOn() != (g_caps && IsLetter(key));
        if (upper) {
            if (g_caps && !ShiftOn() && key.capsLabel) return key.capsLabel;
            return key.shifted;
        }
        if (ShiftOn() && IsLetter(key)) return key.label;
    }
    if ((key.kind == KeyKind::LeftArrow || key.kind == KeyKind::RightArrow) && ShiftOn())
        return key.shifted;
    if (key.kind == KeyKind::Paste && ShiftOn())
        return key.shifted;
    return key.label;
}

void Invalidate(HWND hwnd) {
    InvalidateRect(hwnd, nullptr, FALSE);
}

void DrawText(HDC dc, const std::wstring& text, RECT rect, COLORREF color,
              int fontSize, UINT format = DT_CENTER | DT_VCENTER | DT_SINGLELINE) {
    SetTextColor(dc, color);
    HFONT font = CreateFontW(-fontSize, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                             L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, format);
    SelectObject(dc, oldFont);
    DeleteObject(font);
}

void DrawControllerBadge(HDC dc, RECT keyRect, const wchar_t* label,
                         bool active, bool left) {
    if (!label) return;
    const int labelLength = static_cast<int>(std::wcslen(label));
    Gdiplus::Bitmap* icon = nullptr;
    if (std::wcscmp(label, L"X") == 0) icon = g_xBadgeIcon.bitmap.get();
    else if (std::wcscmp(label, L"Y") == 0) icon = g_yBadgeIcon.bitmap.get();
    const int width = icon ? 18 : labelLength == 1 ? 17 : labelLength == 2 ? 22 : 34;
    constexpr int height = 14;
    constexpr int inset = 4;
    const int x = left ? keyRect.left + inset : keyRect.right - inset - width;
    RECT badge{x, keyRect.top + inset, x + width, keyRect.top + inset + height};
    HBRUSH brush = CreateSolidBrush(active ? g_palette.accent : g_palette.modifier);
    HPEN pen = CreatePen(PS_SOLID, 1, active ? g_palette.accent : g_palette.modifier);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, badge.left, badge.top, badge.right, badge.bottom, height, height);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
    if (icon && g_gdiplusToken != 0) {
        Gdiplus::Graphics graphics(dc);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.DrawImage(icon, badge.left + 2, badge.top, height, height);
    } else {
        DrawText(dc, label, badge, active ? g_palette.accentText : g_palette.text, 9);
    }
}

std::wstring ShiftPreviewLabel(const Key& key) {
    if (ShiftOn()) return {};
    if (key.kind == KeyKind::Character && !IsLetter(key)) return key.shifted;
    if (key.kind == KeyKind::LeftArrow || key.kind == KeyKind::RightArrow
        || key.kind == KeyKind::Paste)
        return key.shifted;
    return {};
}

const wchar_t* ControllerHint(const Key& key) {
    switch (key.kind) {
    case KeyKind::Backspace: return L"X";
    case KeyKind::Caps:      return L"L3";
    case KeyKind::Enter:     return L"R2/R3";
    case KeyKind::Shift:     return L"L2";
    case KeyKind::Space:     return L"Y";
    default:                 return nullptr;
    }
}

void Paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC paintDc = BeginPaint(hwnd, &ps);
    RECT client{};
    GetClientRect(hwnd, &client);
    g_caps = CapsLockOn();
    const std::uint32_t input = g_currentInput.load();
    const TrackpadState leftTouch =
        UnpackTrackpadState(g_leftTrackpadState.load(std::memory_order_acquire));
    const TrackpadState rightTouch =
        UnpackTrackpadState(g_rightTrackpadState.load(std::memory_order_acquire));
    const bool anyPadTouched = leftTouch.touching || rightTouch.touching;
    const auto leftCell = leftTouch.touching
        ? KeyAtPoint(hwnd, TrackpadPoint(hwnd, leftTouch, true))
        : std::pair<int, int>{-1, -1};
    const auto rightCell = rightTouch.touching
        ? KeyAtPoint(hwnd, TrackpadPoint(hwnd, rightTouch, false))
        : std::pair<int, int>{-1, -1};
    const bool leftClick = (input & LeftPadClick) != 0
        || ((input & LeftTrigger) != 0 && g_leftTriggerClickRole);
    const bool rightClick = (input & RightPadClick) != 0
        || ((input & RightTrigger) != 0 && rightTouch.touching);
    HDC bufferDc = CreateCompatibleDC(paintDc);
    HBITMAP buffer = bufferDc
        ? CreateCompatibleBitmap(paintDc, client.right, client.bottom) : nullptr;
    HGDIOBJ oldBitmap = buffer && bufferDc ? SelectObject(bufferDc, buffer) : nullptr;
    const bool buffered = oldBitmap && oldBitmap != HGDI_ERROR;
    if (!buffered) {
        if (buffer) DeleteObject(buffer);
        if (bufferDc) DeleteDC(bufferDc);
        if (!g_paintBufferErrorLogged.exchange(true))
            EventLog::Write("STEAMKB: keyboard double-buffer setup failed (err=%lu)", GetLastError());
    }
    HDC dc = buffered ? bufferDc : paintDc;

    HBRUSH background = CreateSolidBrush(g_palette.background);
    FillRect(dc, &client, background);
    DeleteObject(background);

    for (std::size_t rowIndex = 0; rowIndex < g_keys.size(); ++rowIndex) {
        auto rects = RowRectangles(hwnd, static_cast<int>(rowIndex));
        for (std::size_t col = 0; col < rects.size(); ++col) {
            const Key& key = g_keys[rowIndex][col];
            RECT rect = rects[col];
            const bool selected = static_cast<int>(rowIndex) == g_cursorRow
                               && static_cast<int>(col) == g_cursorCol;
            const bool leftHover = leftCell.first == static_cast<int>(rowIndex)
                                && leftCell.second == static_cast<int>(col);
            const bool rightHover = rightCell.first == static_cast<int>(rowIndex)
                                 && rightCell.second == static_cast<int>(col);
            const bool cursorHover = selected && !anyPadTouched;
            const bool mousePressed = g_mouseDown
                && g_mousePressRow == static_cast<int>(rowIndex)
                && g_mousePressCol == static_cast<int>(col);
            const bool aPressed = (input & A) != 0 && selected;
            const bool controllerPressed =
                (key.kind == KeyKind::Shift && ShiftOn())
                || (key.kind == KeyKind::Caps && (input & LeftStick) != 0
                    && (input & Steam) == 0)
                || (key.kind == KeyKind::Backspace && (input & X) != 0
                    && (input & Steam) == 0)
                || (key.kind == KeyKind::Enter && g_enterKeyDown)
                || (key.kind == KeyKind::Space
                    && (input & (Y | RightPaddle)) != 0);
            const bool trackpadPressed =
                (leftClick && leftHover) || (rightClick && rightHover);
            const bool clicked = mousePressed || aPressed || controllerPressed || trackpadPressed;
            const bool hovered = cursorHover || leftHover || rightHover;
            const COLORREF color = clicked ? g_palette.accent
                : hovered ? RGB(0xff, 0xff, 0xff)
                : (key.kind == KeyKind::Character || key.kind == KeyKind::Space
                    ? g_palette.key : g_palette.modifier);
            RECT shadow = rect;
            OffsetRect(&shadow, 0, 3);
            HBRUSH shadowBrush = CreateSolidBrush(MixColor(g_palette.background, RGB(0, 0, 0), 96));
            HPEN shadowPen = CreatePen(PS_SOLID, 1, MixColor(g_palette.background, RGB(0, 0, 0), 96));
            HGDIOBJ oldShadowBrush = SelectObject(dc, shadowBrush);
            HGDIOBJ oldShadowPen = SelectObject(dc, shadowPen);
            RoundRect(dc, shadow.left, shadow.top, shadow.right, shadow.bottom, 10, 10);
            SelectObject(dc, oldShadowBrush);
            SelectObject(dc, oldShadowPen);
            DeleteObject(shadowBrush);
            DeleteObject(shadowPen);

            HBRUSH brush = CreateSolidBrush(color);
            const COLORREF edge = clicked ? color
                : hovered ? RGB(0xff, 0xff, 0xff)
                : MixColor(color, g_palette.text, 38);
            HPEN pen = CreatePen(PS_SOLID, 1, edge);
            HGDIOBJ oldBrush = SelectObject(dc, brush);
            HGDIOBJ oldPen = SelectObject(dc, pen);
            RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, 8, 8);
            HPEN highlightPen = CreatePen(PS_SOLID, 1,
                clicked ? MixColor(color, g_palette.text, 72)
                        : MixColor(color, g_palette.text, 48));
            HGDIOBJ oldHighlightPen = SelectObject(dc, highlightPen);
            MoveToEx(dc, rect.left + 8, rect.top + 1, nullptr);
            LineTo(dc, rect.right - 8, rect.top + 1);
            SelectObject(dc, oldHighlightPen);
            DeleteObject(highlightPen);
            SelectObject(dc, oldBrush);
            SelectObject(dc, oldPen);
            DeleteObject(brush);
            DeleteObject(pen);

            const auto label = DisplayLabel(key);
            const int fontSize = (label.size() > 5) ? 13 : 17;
            const COLORREF textColor = clicked ? g_palette.accentText
                : hovered ? RGB(0x0e, 0x14, 0x1b) : g_palette.text;
            const auto preview = ShiftPreviewLabel(key);
            if (!preview.empty()) {
                RECT previewRect{rect.left, rect.top + 2, rect.right, rect.top + 17};
                DrawText(dc, preview, previewRect,
                         clicked ? MixColor(textColor, g_palette.accentText, 96)
                                 : g_palette.muted, 10);
                RECT labelRect{rect.left, rect.top + 8, rect.right, rect.bottom};
                DrawText(dc, label, labelRect, textColor, fontSize);
            } else {
                DrawText(dc, label, rect, textColor, fontSize);
            }
            DrawControllerBadge(dc, rect, ControllerHint(key), clicked, false);
            if (selected && !anyPadTouched)
                DrawControllerBadge(dc, rect, L"A", aPressed, true);
        }
    }

    auto drawPointer = [&](const TrackpadState& touch, bool left) {
        if (!touch.touching) return;
        const POINT point = TrackpadPoint(hwnd, touch, left);
        HPEN pen = CreatePen(PS_SOLID, 2, g_palette.text);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, point.x - 12, point.y - 12, point.x + 12, point.y + 12);
        Ellipse(dc, point.x - 3, point.y - 3, point.x + 3, point.y + 3);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    };
    drawPointer(leftTouch, true);
    drawPointer(rightTouch, false);

    if (buffered) {
        if (!BitBlt(paintDc, 0, 0, client.right, client.bottom, bufferDc, 0, 0, SRCCOPY) &&
            !g_paintBufferErrorLogged.exchange(true))
            EventLog::Write("STEAMKB: keyboard double-buffer copy failed (err=%lu)", GetLastError());
        SelectObject(bufferDc, oldBitmap);
        DeleteObject(buffer);
        DeleteDC(bufferDc);
    }
    EndPaint(hwnd, &ps);
}

void PlaceWindow(HWND hwnd, bool cycle) {
    RECT work{};
    MONITORINFO info{sizeof(info)};
    HMONITOR monitor = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    if (!GetMonitorInfoW(monitor, &info)) return;
    work = info.rcWork;

    const int margin = 20;
    const int availableWidth = (std::max)(1, static_cast<int>(work.right - work.left) - margin * 2);
    const int availableHeight = (std::max)(1, static_cast<int>(work.bottom - work.top) - margin * 2);
    int width = 1050;
    int height = 380;
    if (g_size == SteamKeyboard::SizePreset::Small) {
        width = static_cast<int>(std::lround(width * 0.7));
        height = static_cast<int>(std::lround(height * 0.7));
    } else if (g_size == SteamKeyboard::SizePreset::Full) {
        width = static_cast<int>(work.right - work.left);
    }
    const int maxWidth = g_size == SteamKeyboard::SizePreset::Full
        ? static_cast<int>(work.right - work.left) : availableWidth;
    width = (std::max)(1, (std::min)(width, maxWidth));
    height = (std::max)(1, (std::min)(height, availableHeight));
    const int left = g_size == SteamKeyboard::SizePreset::Full ? work.left : work.left + margin;
    const int top = work.top + margin;
    const int right = g_size == SteamKeyboard::SizePreset::Full
        ? work.right - width : work.right - margin - width;
    const int bottom = work.bottom - margin - height;
    const std::array<POINT, 6> positions{{
        {work.left + (work.right - work.left - width) / 2, bottom},
        {left, bottom}, {right, bottom},
        {work.left + (work.right - work.left - width) / 2, top},
        {left, top}, {right, top},
    }};
    if (cycle) g_position = (g_position + 1) % static_cast<int>(positions.size());
    else g_position %= static_cast<int>(positions.size());
    SetWindowPos(hwnd, HWND_TOPMOST, positions[static_cast<std::size_t>(g_position)].x,
                 positions[static_cast<std::size_t>(g_position)].y, width, height,
                 SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    GetWindowRect(hwnd, &g_animationTarget);
    g_mouseAnchorValid = false;
}

void FinishHide(HWND hwnd) {
    KillTimer(hwnd, kAnimationTimer);
    SetKeyboardAlpha(hwnd, WindowAlpha());
    ShowWindow(hwnd, SW_HIDE);
    g_animationProgress = 0.0;
    g_isClosing = false;
    g_isOpen.store(false);
}

void FinishShow(HWND hwnd) {
    KillTimer(hwnd, kAnimationTimer);
    if (!SetWindowPos(hwnd, HWND_TOPMOST, g_animationTarget.left, g_animationTarget.top,
                      0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)
        && !g_animationErrorLogged.exchange(true))
        EventLog::Write("STEAMKB: keyboard animation positioning failed (err=%lu)", GetLastError());
    SetKeyboardAlpha(hwnd, WindowAlpha());
    g_animationProgress = 1.0;
    g_isClosing = false;
    Invalidate(hwnd);
}

void AdvanceAnimation(HWND hwnd) {
    const ULONGLONG elapsed = GetTickCount64() - g_animationStartedAt;
    const double duration = g_animationTo > g_animationFrom
        ? kOpenAnimationMs : kCloseAnimationMs;
    const double progress = (std::min)(1.0, elapsed / duration);
    const double eased = 1.0 - std::pow(1.0 - progress, 3.0);
    g_animationProgress = g_animationFrom
        + (g_animationTo - g_animationFrom) * eased;
    const BYTE alpha = static_cast<BYTE>(std::lround(
        WindowAlpha() * g_animationProgress));
    SetKeyboardAlpha(hwnd, alpha);
    const int y = g_animationTarget.top + static_cast<int>(std::lround(
        (1.0 - g_animationProgress) * kAnimationSlidePixels));
    if (!SetWindowPos(hwnd, HWND_TOPMOST, g_animationTarget.left, y, 0, 0,
                      SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER)
        && !g_animationErrorLogged.exchange(true))
        EventLog::Write("STEAMKB: keyboard animation positioning failed (err=%lu)", GetLastError());
    if (progress < 1.0) return;
    if (g_animationTo == 0.0) FinishHide(hwnd);
    else FinishShow(hwnd);
}

void Hide(HWND hwnd) {
    if (!IsWindowVisible(hwnd) || g_isClosing) return;
    g_shiftHeld = false;
    g_shiftLatched = false;
    g_leftTriggerClickRole = false;
    UpdateShiftKey();
    SetHeldKey(VK_RETURN, false, g_enterKeyDown);
    SetHeldKey(VK_SPACE, false, g_spaceKeyDown);
    if (g_altHeldForTab) {
        SendKey(VK_MENU, false);
        g_altHeldForTab = false;
    }
    if (GetCapture() == hwnd) ReleaseCapture();
    g_emojiOpen = false;
    g_leftStickZone = 0;
    g_mediaStickZone = 0;
    g_leftHoverRow = g_leftHoverCol = -1;
    g_rightHoverRow = g_rightHoverCol = -1;
    g_mouseDown = false;
    g_mouseAnchorValid = false;
    g_mousePressRow = g_mousePressCol = -1;
    g_nextBackspaceAt = 0;
    g_nextSelectRepeatAt = 0;
    g_nextMouseRepeatAt = 0;
    g_nextLeftClickRepeatAt = 0;
    g_nextRightClickRepeatAt = 0;
    g_isClosing = true;
    g_animationFrom = g_animationProgress;
    g_animationTo = 0.0;
    g_animationStartedAt = GetTickCount64();
    Invalidate(hwnd);
    if (g_animationFrom <= 0.0 || !StartAnimationTimer(hwnd))
        FinishHide(hwnd);
}

void Show(HWND hwnd) {
    PlaceWindow(hwnd, false);
    g_cursorRow = kHomeRow;
    g_cursorCol = 5;
    g_shiftHeld = false;
    g_shiftLatched = false;
    g_leftTriggerClickRole = false;
    g_emojiOpen = false;
    g_openedAt = GetTickCount64();
    g_sawSteamAction = false;
    g_steamWasPressed = false;
    g_viewWasPressed = false;
    g_startWasPressed = false;
    g_altHeldForTab = false;
    g_xWasPressed = false;
    g_sessionInputInitialized = false;
    g_triggerRoleNeedsInit = true;
    g_leftStickZone = 0;
    g_mediaStickZone = 0;
    g_leftStickState.store(0);
    g_rightStickState.store(0);
    g_previousLeftTrackpad = {};
    g_previousRightTrackpad = {};
    g_lastMouseMoveAt = {};
    g_mouseAccumX = 0.0;
    g_mouseAccumY = 0.0;
    g_leftHoverRow = g_leftHoverCol = -1;
    g_rightHoverRow = g_rightHoverCol = -1;
    UpdateShiftKey();
    GetWindowRect(hwnd, &g_animationTarget);
    g_animationFrom = 0.0;
    g_animationTo = 1.0;
    g_animationProgress = 0.0;
    g_animationStartedAt = GetTickCount64();
    g_isClosing = false;
    if (!SetKeyboardAlpha(hwnd, 0)) {
        SetKeyboardAlpha(hwnd, WindowAlpha());
        g_animationProgress = 1.0;
    }
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    const int initialY = g_animationTarget.top
        + static_cast<int>(std::lround((1.0 - g_animationProgress) * kAnimationSlidePixels));
    SetWindowPos(hwnd, HWND_TOPMOST, g_animationTarget.left, initialY, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    g_isOpen.store(true);
    Invalidate(hwnd);
    if (g_animationProgress >= 1.0 || !StartAnimationTimer(hwnd))
        FinishShow(hwnd);
}

void ToggleOnUiThread(HWND hwnd) {
    if (IsWindowVisible(hwnd)) Hide(hwnd);
    else Show(hwnd);
}

void MoveCursor(HWND hwnd, std::uint32_t direction) {
    const int oldRow = g_cursorRow;
    const int oldCol = g_cursorCol;
    auto currentRects = RowRectangles(hwnd, g_cursorRow);
    if (currentRects.empty()) return;
    const RECT current = currentRects[static_cast<std::size_t>(g_cursorCol)];
    const int centerX = (current.left + current.right) / 2;
    int targetRow = g_cursorRow;
    if (direction == Left) {
        --g_cursorCol;
        if (g_cursorCol < 0) g_cursorCol = static_cast<int>(currentRects.size()) - 1;
    } else if (direction == Right) {
        g_cursorCol = (g_cursorCol + 1) % static_cast<int>(currentRects.size());
    } else {
        targetRow += direction == Up ? -1 : 1;
        if (targetRow < 0 || targetRow >= static_cast<int>(g_keys.size())) return;
        if (direction == Down && g_cursorRow == kBottomLetterRow && g_cursorCol == 8) {
            g_cursorRow = targetRow;
            g_cursorCol = 3;
            Invalidate(hwnd);
            return;
        }
        auto targetRects = RowRectangles(hwnd, targetRow);
        int best = 0;
        int bestDistance = INT_MAX;
        for (std::size_t col = 0; col < targetRects.size(); ++col) {
            const int x = (targetRects[col].left + targetRects[col].right) / 2;
            const int distance = std::abs(x - centerX);
            if (distance < bestDistance) {
                best = static_cast<int>(col);
                bestDistance = distance;
            }
        }
        g_cursorRow = targetRow;
        g_cursorCol = best;
    }
    if (g_cursorRow != oldRow || g_cursorCol != oldCol)
        Invalidate(hwnd);
}

void SendAction(const Key& key) {
    switch (key.kind) {
    case KeyKind::Character: {
        const bool upper = ShiftOn() != (g_caps && IsLetter(key));
        std::wstring text = key.label;
        if (upper && key.shifted && key.shifted[0] != L'\0')
            text = g_caps && !ShiftOn() && key.capsLabel ? key.capsLabel : key.shifted;
        if (!text.empty()) TapUnicode(text[0]);
        break;
    }
    case KeyKind::Function: TapKey(key.virtualKey); break;
    case KeyKind::Backspace: TapKey(VK_BACK); break;
    case KeyKind::Tab:       TapKey(VK_TAB); break;
    case KeyKind::Caps:
        TapKey(VK_CAPITAL);
        g_caps = CapsLockOn();
        break;
    case KeyKind::Enter:     TapKey(VK_RETURN); break;
    case KeyKind::Shift:
        g_shiftLatched = !g_shiftLatched;
        UpdateShiftKey();
        break;
    case KeyKind::Emoji:
        if (g_emojiOpen) TapKey(VK_ESCAPE);
        else TapChordWithoutShift(VK_LWIN, VK_OEM_PERIOD);
        g_emojiOpen = !g_emojiOpen;
        break;
    case KeyKind::Space:     TapKey(VK_SPACE); break;
    case KeyKind::LeftArrow:
        if (ShiftOn()) {
            const bool restoreShift = g_shiftKeyDown;
            if (restoreShift) SetShiftKeyDown(false);
            TapKey(VK_UP);
            if (restoreShift) SetShiftKeyDown(true);
        } else {
            TapKey(VK_LEFT);
        }
        break;
    case KeyKind::RightArrow:
        if (ShiftOn()) {
            const bool restoreShift = g_shiftKeyDown;
            if (restoreShift) SetShiftKeyDown(false);
            TapKey(VK_DOWN);
            if (restoreShift) SetShiftKeyDown(true);
        } else {
            TapKey(VK_RIGHT);
        }
        break;
    case KeyKind::Paste:
        TapChordWithoutShift(VK_CONTROL, ShiftOn() ? 'C' : 'V');
        break;
    case KeyKind::Move:
        if (ShiftOn()) PlaceWindow(g_hwnd.load(), true);
        else Hide(g_hwnd.load());
        break;
    }
}

void SelectCurrentKey(HWND hwnd) {
    if (g_cursorRow < 0 || g_cursorRow >= static_cast<int>(g_keys.size())) return;
    const auto& row = g_keys[static_cast<std::size_t>(g_cursorRow)];
    if (g_cursorCol < 0 || g_cursorCol >= static_cast<int>(row.size())) return;
    SendAction(row[static_cast<std::size_t>(g_cursorCol)]);
    Invalidate(hwnd);
}

void SelectKeyAt(HWND hwnd, int rowIndex, int colIndex) {
    if (rowIndex < 0 || rowIndex >= static_cast<int>(g_keys.size())) return;
    const auto& row = g_keys[static_cast<std::size_t>(rowIndex)];
    if (colIndex < 0 || colIndex >= static_cast<int>(row.size())) return;
    SendAction(row[static_cast<std::size_t>(colIndex)]);
    Invalidate(hwnd);
}

std::uint32_t ReportMask(const std::uint8_t* report, std::size_t size,
                         bool leftTrackpadPressed, bool rightTrackpadPressed) {
    if (!report || size <= 5) return 0;
    std::uint32_t mask = 0;
    if (report[3] & SteamController::BTN_DPAD_UP) mask |= Up;
    if (report[3] & SteamController::BTN_DPAD_DN) mask |= Down;
    if (report[3] & SteamController::BTN_DPAD_LT) mask |= Left;
    if (report[3] & SteamController::BTN_DPAD_RT) mask |= Right;
    if (report[2] & SteamController::BTN_A) mask |= A;
    if (report[2] & SteamController::BTN_B) mask |= B;
    if (report[2] & SteamController::BTN_X) mask |= X;
    if (report[2] & SteamController::BTN_Y) mask |= Y;
    if (report[3] & SteamController::BTN_LS) mask |= LeftStick;
    if (report[2] & SteamController::BTN_RS) mask |= RightStick;
    if ((report[4] & SteamController::BTN_STEAM) != 0
        || (report[2] & SteamController::BTN_QAM) != 0)
        mask |= Steam;
    if (report[3] & SteamController::BTN_VIEW) mask |= View;
    if (report[2] & SteamController::BTN_MENU) mask |= Start;
    if (report[4] & (SteamController::BTN_L4 | SteamController::BTN_L5)) mask |= LeftGrip;
    if ((report[2] & SteamController::BTN_R4) != 0
        || (report[3] & SteamController::BTN_R5) != 0)
        mask |= RightPaddle;
    if (report[5] & SteamController::BTN_LT_FULL) mask |= LeftTrigger;
    if (report[4] & SteamController::BTN_RT_FULL) mask |= RightTrigger;
    if (leftTrackpadPressed) mask |= LeftPadClick;
    if (rightTrackpadPressed) mask |= RightPadClick;
    return mask;
}

std::uint64_t PackTrackpadState(std::int16_t x, std::int16_t y, bool touching) {
    return static_cast<std::uint64_t>(static_cast<std::uint16_t>(x))
         | (static_cast<std::uint64_t>(static_cast<std::uint16_t>(y)) << 16)
         | (touching ? (std::uint64_t{1} << 32) : 0);
}

TrackpadState UnpackTrackpadState(std::uint64_t packed) {
    return {
        static_cast<std::int16_t>(static_cast<std::uint16_t>(packed)),
        static_cast<std::int16_t>(static_cast<std::uint16_t>(packed >> 16)),
        (packed & (std::uint64_t{1} << 32)) != 0,
    };
}

std::uint32_t PackAxes(std::int16_t x, std::int16_t y) {
    return static_cast<std::uint16_t>(x)
         | (static_cast<std::uint32_t>(static_cast<std::uint16_t>(y)) << 16);
}

std::pair<std::int16_t, std::int16_t> UnpackAxes(std::uint32_t packed) {
    return {
        static_cast<std::int16_t>(static_cast<std::uint16_t>(packed)),
        static_cast<std::int16_t>(static_cast<std::uint16_t>(packed >> 16)),
    };
}

std::uint32_t StickDirection(std::int16_t x, std::int16_t y, int deadzone) {
    if (std::abs(static_cast<int>(x)) <= deadzone
        && std::abs(static_cast<int>(y)) <= deadzone)
        return 0;
    if (std::abs(static_cast<int>(y)) >= std::abs(static_cast<int>(x)))
        return y > 0 ? Up : Down;
    return x > 0 ? Right : Left;
}

void MoveSystemPointer(std::int16_t x, std::int16_t y, std::uint64_t now) {
    constexpr double deadzone = 6000.0;
    constexpr double speed = 1400.0;
    constexpr double exponent = 5.0;
    constexpr double minimum = 0.05;
    auto elapsed = g_lastMouseMoveAt == 0 ? 1.0 / 60.0
        : static_cast<double>(now - g_lastMouseMoveAt) / 1000.0;
    g_lastMouseMoveAt = now;
    if (elapsed <= 0.0 || elapsed > 0.1) elapsed = 1.0 / 60.0;

    const double mag = std::sqrt(static_cast<double>(x) * x
                               + static_cast<double>(y) * y);
    if (mag <= deadzone) return;
    const double m = (std::min)(1.0, (mag - deadzone) / (32767.0 - deadzone));
    const double unit = minimum + (1.0 - minimum) * std::pow(m, exponent);
    const double scale = unit / mag;
    g_mouseAccumX += x * scale * speed * elapsed;
    g_mouseAccumY -= y * scale * speed * elapsed;
    const int dx = static_cast<int>(g_mouseAccumX);
    const int dy = static_cast<int>(g_mouseAccumY);
    g_mouseAccumX -= dx;
    g_mouseAccumY -= dy;
    if (dx == 0 && dy == 0) return;

    POINT cursor{};
    if (!GetCursorPos(&cursor) || !SetCursorPos(cursor.x + dx, cursor.y + dy)) {
        if (!g_mouseMoveErrorLogged.exchange(true))
            EventLog::Write("STEAMKB: moving the system pointer failed (err=%lu)", GetLastError());
    } else {
        g_mouseMoveErrorLogged.store(false);
    }
}

void ProcessInputFrame(HWND hwnd, std::uint32_t current, std::uint32_t previous) {
    if (g_isClosing) return;
    const std::uint64_t now = GetTickCount64();
    if (!g_sessionInputInitialized) {
        previous = 0;
        g_sessionInputInitialized = true;
    }

    std::uint32_t rising = current & ~previous;
    const bool steamNow = (current & Steam) != 0;
    const bool xNow = (current & X) != 0;
    bool visible = IsWindowVisible(hwnd) != FALSE;
    if (steamNow && !g_steamWasPressed)
        g_sawSteamAction = false;
    if (steamNow && xNow) {
        g_sawSteamAction = true;
        if (!visible) {
            Show(hwnd);
            visible = true;
            previous = 0;
            rising = current;
            g_sessionInputInitialized = true;
            g_sawSteamAction = true;
        }
    }

    const TrackpadState leftTouch =
        UnpackTrackpadState(g_leftTrackpadState.load(std::memory_order_acquire));
    const TrackpadState rightTouch =
        UnpackTrackpadState(g_rightTrackpadState.load(std::memory_order_acquire));
    const TrackpadState previousLeftTouch = g_previousLeftTrackpad;
    const TrackpadState previousRightTouch = g_previousRightTrackpad;
    if (!visible) {
        g_steamWasPressed = steamNow;
        g_previousLeftTrackpad = leftTouch;
        g_previousRightTrackpad = rightTouch;
        return;
    }

    const bool leftTrigger = (current & LeftTrigger) != 0;
    const bool rightTrigger = (current & RightTrigger) != 0;
    const bool leftTriggerWas = (previous & LeftTrigger) != 0;
    const bool rightTriggerWas = (previous & RightTrigger) != 0;
    if (g_triggerRoleNeedsInit || (leftTrigger && !leftTriggerWas)) {
        g_leftTriggerClickRole = leftTrigger && leftTouch.touching;
        g_triggerRoleNeedsInit = false;
    } else if (!leftTrigger) {
        g_leftTriggerClickRole = false;
    }
    if (leftTrigger && !leftTriggerWas && !g_leftTriggerClickRole)
        g_shiftLatched = false;
    const bool shiftHeld = leftTrigger && !g_leftTriggerClickRole;
    const bool shiftChanged = shiftHeld != g_shiftHeld;
    g_shiftHeld = shiftHeld;
    UpdateShiftKey();
    SetHeldKey(VK_RETURN, rightTrigger && !rightTouch.touching, g_enterKeyDown);
    SetHeldKey(VK_SPACE, (current & (Y | RightPaddle)) != 0, g_spaceKeyDown);

    const bool leftPointerMoved = leftTouch.touching
        && (leftTouch.x != previousLeftTouch.x || leftTouch.y != previousLeftTouch.y);
    const bool rightPointerMoved = rightTouch.touching
        && (rightTouch.x != previousRightTouch.x || rightTouch.y != previousRightTouch.y);
    if (shiftChanged || leftPointerMoved || rightPointerMoved
        || leftTouch.touching != previousLeftTouch.touching
        || rightTouch.touching != previousRightTouch.touching)
        Invalidate(hwnd);
    constexpr std::uint32_t kHighlightInput =
        LeftTrigger | RightTrigger | LeftStick | A | X | Y
        | LeftPadClick | RightPadClick | RightPaddle;
    if (((current ^ previous) & kHighlightInput) != 0)
        Invalidate(hwnd);
    const bool capsNow = CapsLockOn();
    if (capsNow != g_caps) {
        g_caps = capsNow;
        Invalidate(hwnd);
    }

    const auto leftCell = leftTouch.touching
        ? KeyAtPoint(hwnd, TrackpadPoint(hwnd, leftTouch, true))
        : std::pair<int, int>{-1, -1};
    const auto rightCell = rightTouch.touching
        ? KeyAtPoint(hwnd, TrackpadPoint(hwnd, rightTouch, false))
        : std::pair<int, int>{-1, -1};
    if (leftCell.first != g_leftHoverRow || leftCell.second != g_leftHoverCol
        || rightCell.first != g_rightHoverRow || rightCell.second != g_rightHoverCol) {
        g_leftHoverRow = leftCell.first;
        g_leftHoverCol = leftCell.second;
        g_rightHoverRow = rightCell.first;
        g_rightHoverCol = rightCell.second;
        Invalidate(hwnd);
    }

    std::int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;
    if (g_leftStickState.load(std::memory_order_relaxed) != 0) {
        const auto axes = UnpackAxes(g_leftStickState.load(std::memory_order_relaxed));
        leftX = axes.first;
        leftY = axes.second;
    }
    if (g_rightStickState.load(std::memory_order_relaxed) != 0) {
        const auto axes = UnpackAxes(g_rightStickState.load(std::memory_order_relaxed));
        rightX = axes.first;
        rightY = axes.second;
    }
    MoveSystemPointer(rightX, rightY, now);

    for (const std::uint32_t direction : {Up, Down, Left, Right}) {
        if (rising & direction) MoveCursor(hwnd, direction);
    }

    if (steamNow) {
        const std::uint32_t zone = StickDirection(leftX, leftY, 14000);
        bool fire = false;
        const bool edge = zone != g_mediaStickZone && zone != 0;
        if (zone != g_mediaStickZone) {
            fire = zone != 0;
            g_nextMediaStickAt = now + 500;
        } else if ((zone == Up || zone == Down) && now >= g_nextMediaStickAt) {
            fire = true;
            g_nextMediaStickAt = now + 21;
        }
        g_mediaStickZone = zone;
        g_leftStickZone = 0;
        if (fire) {
            const WORD mediaKey = zone == Up ? VK_VOLUME_UP
                : zone == Down ? VK_VOLUME_DOWN
                : zone == Left ? VK_MEDIA_PREV_TRACK : VK_MEDIA_NEXT_TRACK;
            TapKey(mediaKey);
            g_sawSteamAction = true;
        }
        if (edge && (zone == Up || zone == Down))
            g_sawSteamAction = true;
    } else {
        g_mediaStickZone = 0;
        const std::uint32_t zone = StickDirection(leftX, leftY, 18480);
        bool fire = false;
        if (zone != g_leftStickZone) {
            fire = zone != 0;
            g_nextLeftStickAt = now + 350;
        } else if (zone != 0 && now >= g_nextLeftStickAt) {
            fire = true;
            g_nextLeftStickAt = now + 150;
        }
        g_leftStickZone = zone;
        if (fire) MoveCursor(hwnd, zone);
    }

    if (rising & LeftStick) {
        if (steamNow) {
            TapKey(VK_MEDIA_PLAY_PAUSE);
            g_sawSteamAction = true;
        } else {
            TapKey(VK_CAPITAL);
            g_caps = CapsLockOn();
            Invalidate(hwnd);
        }
    }

    const bool aNow = (current & A) != 0;
    if (aNow && !(previous & A)) {
        SelectCurrentKey(hwnd);
        g_nextSelectRepeatAt = now + 400;
    } else if (aNow && now >= g_nextSelectRepeatAt) {
        if (g_cursorRow >= 0 && g_cursorRow < static_cast<int>(g_keys.size())) {
            const auto& row = g_keys[static_cast<std::size_t>(g_cursorRow)];
            if (g_cursorCol >= 0 && g_cursorCol < static_cast<int>(row.size())
                && IsRepeatable(row[static_cast<std::size_t>(g_cursorCol)]))
                SelectCurrentKey(hwnd);
        }
        g_nextSelectRepeatAt = now + 205;
    } else if (!aNow) {
        g_nextSelectRepeatAt = 0;
    }
    if (g_mouseDown && g_nextMouseRepeatAt != 0 && now >= g_nextMouseRepeatAt) {
        if (g_mousePressRow >= 0
            && g_mousePressRow < static_cast<int>(g_keys.size())) {
            const auto& row = g_keys[static_cast<std::size_t>(g_mousePressRow)];
            if (g_mousePressCol >= 0 && g_mousePressCol < static_cast<int>(row.size())
                && IsRepeatable(row[static_cast<std::size_t>(g_mousePressCol)])) {
                SelectKeyAt(hwnd, g_mousePressRow, g_mousePressCol);
                g_nextMouseRepeatAt = now + 205;
            } else {
                g_nextMouseRepeatAt = 0;
            }
        }
    }

    if (rising & RightStick) {
        const bool restoreEnter = g_enterKeyDown;
        SetHeldKey(VK_RETURN, false, g_enterKeyDown);
        TapKey(VK_RETURN);
        if (restoreEnter)
            SetHeldKey(VK_RETURN, true, g_enterKeyDown);
    }

    const bool leftPadClick = leftTouch.touching && (current & LeftPadClick) != 0;
    const bool rightPadClick = rightTouch.touching && (current & RightPadClick) != 0;
    const bool leftTriggerClick = leftTouch.touching && leftTrigger
        && g_leftTriggerClickRole;
    const bool rightTriggerClick = rightTouch.touching && rightTrigger;
    const bool leftClickActive = leftPadClick || leftTriggerClick;
    const bool rightClickActive = rightPadClick || rightTriggerClick;
    const bool leftClickEdge =
        (leftPadClick && !(previous & LeftPadClick))
        || (leftTriggerClick && (!leftTriggerWas || !previousLeftTouch.touching));
    const bool rightClickEdge =
        (rightPadClick && !(previous & RightPadClick))
        || (rightTriggerClick && (!rightTriggerWas || !previousRightTouch.touching));
    if (leftClickEdge) {
        SelectKeyAt(hwnd, leftCell.first, leftCell.second);
        g_nextLeftClickRepeatAt = now + 400;
    } else if (!leftClickActive) {
        g_nextLeftClickRepeatAt = 0;
    } else if (g_nextLeftClickRepeatAt != 0 && now >= g_nextLeftClickRepeatAt) {
        if (leftCell.first >= 0 && leftCell.second >= 0
            && IsRepeatable(g_keys[static_cast<std::size_t>(leftCell.first)]
                                   [static_cast<std::size_t>(leftCell.second)])) {
            SelectKeyAt(hwnd, leftCell.first, leftCell.second);
            g_nextLeftClickRepeatAt = now + 205;
        } else {
            g_nextLeftClickRepeatAt = 0;
        }
    }
    if (rightClickEdge) {
        SelectKeyAt(hwnd, rightCell.first, rightCell.second);
        g_nextRightClickRepeatAt = now + 400;
    } else if (!rightClickActive) {
        g_nextRightClickRepeatAt = 0;
    } else if (g_nextRightClickRepeatAt != 0 && now >= g_nextRightClickRepeatAt) {
        if (rightCell.first >= 0 && rightCell.second >= 0
            && IsRepeatable(g_keys[static_cast<std::size_t>(rightCell.first)]
                                    [static_cast<std::size_t>(rightCell.second)])) {
            SelectKeyAt(hwnd, rightCell.first, rightCell.second);
            g_nextRightClickRepeatAt = now + 205;
        } else {
            g_nextRightClickRepeatAt = 0;
        }
    }

    const bool xPressed = xNow && !steamNow;
    if (xPressed) {
        if (!g_xWasPressed) {
            TapKey(VK_BACK);
            g_nextBackspaceAt = now + 400;
        } else if (g_nextBackspaceAt != 0 && now >= g_nextBackspaceAt) {
            TapKey(VK_BACK);
            g_nextBackspaceAt = now + 205;
        }
    } else {
        g_nextBackspaceAt = 0;
    }
    g_xWasPressed = xPressed;

    const bool viewNow = (current & View) != 0;
    if (viewNow && !g_viewWasPressed) {
        if (steamNow) {
            if (g_altHeldForTab) {
                TapKey(VK_TAB);
                g_sawSteamAction = true;
            }
        } else {
            PlaceWindow(hwnd, true);
        }
    }
    g_viewWasPressed = viewNow;
    const bool startNow = (current & Start) != 0;
    if (startNow && !g_startWasPressed) {
        if (steamNow) {
            if (!g_altHeldForTab) {
                SendKey(VK_MENU, true);
                g_altHeldForTab = true;
            }
            TapKey(VK_TAB);
            g_sawSteamAction = true;
        } else {
            PlaceWindow(hwnd, true);
        }
    }
    g_startWasPressed = startNow;
    if (!steamNow && g_altHeldForTab) {
        SendKey(VK_MENU, false);
        g_altHeldForTab = false;
    }

    if ((rising & (B | LeftGrip)) != 0) {
        Hide(hwnd);
    } else if (g_steamWasPressed && !steamNow && !g_sawSteamAction
               && now - g_openedAt > 1000) {
        Hide(hwnd);
    }

    g_steamWasPressed = steamNow;
    g_previousLeftTrackpad = leftTouch;
    g_previousRightTrackpad = rightTouch;
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_TIMER:
        if (wParam == kAnimationTimer) {
            AdvanceAnimation(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        Hide(hwnd);
        return 0;
    case WM_DISPLAYCHANGE:
        if (IsWindowVisible(hwnd)) PlaceWindow(hwnd, false);
        return 0;
    case kToggleMessage:
        ToggleOnUiThread(hwnd);
        return 0;
    case kCloseMessage:
        if (IsWindowVisible(hwnd)) Hide(hwnd);
        return 0;
    case kInputMessage:
        ProcessInputFrame(hwnd, static_cast<std::uint32_t>(wParam),
                          static_cast<std::uint32_t>(lParam));
        return 0;
    case WM_MOUSEMOVE: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (!g_mouseAnchorValid) {
            g_mouseAnchor = point;
            g_mouseAnchorValid = true;
            return 0;
        }
        if (point.x == g_mouseAnchor.x && point.y == g_mouseAnchor.y)
            return 0;
        g_mouseAnchor = point;
        const auto cell = NearestKeyAtPoint(hwnd, point);
        if (cell.first >= 0
            && (g_cursorRow != cell.first || g_cursorCol != cell.second)) {
            g_cursorRow = cell.first;
            g_cursorCol = cell.second;
            Invalidate(hwnd);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const auto cell = NearestKeyAtPoint(hwnd, point);
        if (cell.first < 0) return 0;
        g_mouseAnchor = point;
        g_mouseAnchorValid = true;
        g_mouseDown = true;
        g_mousePressRow = cell.first;
        g_mousePressCol = cell.second;
        g_nextMouseRepeatAt = GetTickCount64() + 400;
        g_cursorRow = cell.first;
        g_cursorCol = cell.second;
        SetCapture(hwnd);
        SelectKeyAt(hwnd, cell.first, cell.second);
        Invalidate(hwnd);
        return 0;
    }
    case WM_LBUTTONUP:
        g_mouseDown = false;
        g_nextMouseRepeatAt = 0;
        g_mousePressRow = g_mousePressCol = -1;
        if (GetCapture() == hwnd) ReleaseCapture();
        Invalidate(hwnd);
        return 0;
    case WM_CAPTURECHANGED:
        g_mouseDown = false;
        g_nextMouseRepeatAt = 0;
        g_mousePressRow = g_mousePressCol = -1;
        Invalidate(hwnd);
        return 0;
    case WM_RBUTTONDOWN:
        g_shiftLatched = !g_shiftLatched;
        UpdateShiftKey();
        Invalidate(hwnd);
        return 0;
    case WM_XBUTTONDOWN:
        TapKey(GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_BACK : VK_SPACE);
        return TRUE;
    case WM_NCDESTROY:
        KillTimer(hwnd, kAnimationTimer);
        g_isClosing = false;
        g_isOpen.store(false);
        g_hwnd.store(nullptr);
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

}  // namespace

namespace SteamKeyboard {

bool Initialize(HINSTANCE instance, HWND owner) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.lpszClassName = kWindowClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        EventLog::Write("STEAMKB: window class registration failed (err=%lu)", GetLastError());
        return false;
    }

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED,
        kWindowClass, L"Steamless Keyboard", WS_POPUP,
        0, 0, 900, 360, owner, nullptr, instance, nullptr);
    if (!hwnd) {
        EventLog::Write("STEAMKB: keyboard window creation failed (err=%lu)", GetLastError());
        return false;
    }
    if (!SetLayeredWindowAttributes(hwnd, 0, WindowAlpha(), LWA_ALPHA)) {
        EventLog::Write("STEAMKB: setting keyboard opacity failed (err=%lu)", GetLastError());
        DestroyWindow(hwnd);
        return false;
    }
    if (g_gdiplusToken == 0) {
        Gdiplus::GdiplusStartupInput startup;
        const auto status = Gdiplus::GdiplusStartup(&g_gdiplusToken, &startup, nullptr);
        if (status == Gdiplus::Ok) {
            LoadControllerBadgeIcon(instance, IDR_ICON_BUTTON_X, g_xBadgeIcon, "X button");
            LoadControllerBadgeIcon(instance, IDR_ICON_BUTTON_Y, g_yBadgeIcon, "Y button");
        } else {
            g_gdiplusToken = 0;
            EventLog::Write("STEAMKB: GDI+ startup failed (status=%d)",
                            static_cast<int>(status));
        }
    }
    g_currentInput.store(0);
    g_previousInput.store(0);
    g_leftTrackpadState.store(0);
    g_rightTrackpadState.store(0);
    g_leftStickState.store(0);
    g_rightStickState.store(0);
    g_previousLeftTrackpad = {};
    g_previousRightTrackpad = {};
    g_isOpen.store(false);
    g_hwnd.store(hwnd);
    return true;
}

void Shutdown() {
    HWND hwnd = g_hwnd.load();
    if (hwnd && IsWindow(hwnd)) {
        if (IsWindowVisible(hwnd)) Hide(hwnd);
        DestroyWindow(hwnd);
    }
    g_hwnd.store(nullptr);
    g_isOpen.store(false);
    g_currentInput.store(0);
    g_previousInput.store(0);
    g_leftTrackpadState.store(0);
    g_rightTrackpadState.store(0);
    g_leftStickState.store(0);
    g_rightStickState.store(0);
    g_previousLeftTrackpad = {};
    g_previousRightTrackpad = {};
    ReleaseControllerBadgeIcon(g_xBadgeIcon);
    ReleaseControllerBadgeIcon(g_yBadgeIcon);
    if (g_gdiplusToken != 0) {
        Gdiplus::GdiplusShutdown(g_gdiplusToken);
        g_gdiplusToken = 0;
    }
}

void Toggle() {
    HWND hwnd = g_hwnd.load();
    if (!hwnd) {
        if (!g_initErrorLogged.exchange(true))
            EventLog::Write("STEAMKB: toggle requested before the keyboard window was initialized");
        return;
    }
    if (PostMessageW(hwnd, kToggleMessage, 0, 0)) {
        g_postErrorLogged.store(false);
    } else if (!g_postErrorLogged.exchange(true)) {
        EventLog::Write("STEAMKB: could not post keyboard toggle (err=%lu)", GetLastError());
    }
}

void Close() {
    HWND hwnd = g_hwnd.load();
    if (!hwnd) {
        if (!g_initErrorLogged.exchange(true))
            EventLog::Write("STEAMKB: close requested before the keyboard window was initialized");
        return;
    }
    if (PostMessageW(hwnd, kCloseMessage, 0, 0)) {
        g_postErrorLogged.store(false);
    } else if (!g_postErrorLogged.exchange(true)) {
        EventLog::Write("STEAMKB: could not post keyboard close (err=%lu)", GetLastError());
    }
}

bool IsOpen() {
    return g_isOpen.load();
}

void HandleControllerReport(const std::uint8_t* report, std::size_t size,
                            bool leftTrackpadPressed, bool rightTrackpadPressed) {
    HWND hwnd = g_hwnd.load();
    if (!hwnd) return;
    const std::uint32_t current =
        ReportMask(report, size, leftTrackpadPressed, rightTrackpadPressed);
    std::uint64_t leftState = 0;
    std::uint64_t rightState = 0;
    std::uint32_t leftStickState = 0;
    std::uint32_t rightStickState = 0;
    if (report && size >= 28) {
        std::int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;
        std::memcpy(&leftX, report + 18, sizeof(leftX));
        std::memcpy(&leftY, report + 20, sizeof(leftY));
        std::memcpy(&rightX, report + 24, sizeof(rightX));
        std::memcpy(&rightY, report + 26, sizeof(rightY));
        leftState = PackTrackpadState(
            leftX, leftY, (report[5] & SteamController::BTN_TP_LT) != 0);
        rightState = PackTrackpadState(
            rightX, rightY, (report[4] & SteamController::BTN_TP_RT) != 0);
    }
    if (report && size >= 18) {
        std::int16_t stick[4]{};
        std::memcpy(stick, report + 10, sizeof(stick));
        leftStickState = PackAxes(stick[0], stick[1]);
        rightStickState = PackAxes(stick[2], stick[3]);
    }
    g_leftTrackpadState.store(leftState, std::memory_order_release);
    g_rightTrackpadState.store(rightState, std::memory_order_release);
    g_leftStickState.store(leftStickState, std::memory_order_release);
    g_rightStickState.store(rightStickState, std::memory_order_release);
    const std::uint32_t previous = g_previousInput.exchange(current);
    g_currentInput.store(current);
    if (PostMessageW(hwnd, kInputMessage, current, previous)) {
        g_postErrorLogged.store(false);
    } else if (!g_postErrorLogged.exchange(true)) {
        EventLog::Write("STEAMKB: could not post controller input (err=%lu)", GetLastError());
    }
}

void SetSkin(Skin skin) {
    const auto index = static_cast<std::uint32_t>(skin);
    g_skin = index < kPalettes.size() ? skin : Skin::DefaultTheme;
    g_palette = kPalettes[static_cast<std::size_t>(g_skin)];
    Invalidate(g_hwnd.load());
}

void SetSize(SizePreset size) {
    const auto value = static_cast<std::uint32_t>(size);
    g_size = value <= static_cast<std::uint32_t>(SizePreset::Full)
        ? size : SizePreset::Medium;
    HWND hwnd = g_hwnd.load();
    if (hwnd && IsWindowVisible(hwnd)) PlaceWindow(hwnd, false);
}

void SetLayout(LayoutPreset layout) {
    ConfigureLayout(layout);
    g_cursorRow = (std::clamp)(g_cursorRow, 0, static_cast<int>(g_keys.size()) - 1);
    g_cursorCol = (std::clamp)(g_cursorCol, 0,
        static_cast<int>(g_keys[static_cast<std::size_t>(g_cursorRow)].size()) - 1);
    Invalidate(g_hwnd.load());
}

void SetTransparency(TransparencyLevel level) {
    const auto value = static_cast<std::uint32_t>(level);
    g_transparency = value <= static_cast<std::uint32_t>(TransparencyLevel::High)
        ? level : TransparencyLevel::Off;
    ApplyWindowAlpha(g_hwnd.load());
}

}  // namespace SteamKeyboard
