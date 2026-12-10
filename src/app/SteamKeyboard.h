#pragma once

#include <Windows.h>
#include <cstddef>
#include <cstdint>

namespace SteamKeyboard {

enum class Skin : std::uint32_t {
    DefaultTheme,
    Digital,
    NightShift,
    Ruby,
    Grape,
    Cerulean,
    Seafoam,
    Pumpkin,
};

enum class SizePreset : std::uint32_t {
    Small,
    Medium,
    Full,
};

enum class LayoutPreset : std::uint32_t {
    Qwerty,
    Azerty,
};

enum class TransparencyLevel : std::uint32_t {
    Off,
    Low,
    Medium,
    High,
};

bool Initialize(HINSTANCE instance, HWND owner);
void Shutdown();
void Toggle();
void Close();
bool IsOpen();
void HandleControllerReport(const std::uint8_t* report, std::size_t size,
                            bool leftTrackpadPressed, bool rightTrackpadPressed);
void SetSkin(Skin skin);
void SetSize(SizePreset size);
void SetLayout(LayoutPreset layout);
void SetTransparency(TransparencyLevel level);

}  // namespace SteamKeyboard
