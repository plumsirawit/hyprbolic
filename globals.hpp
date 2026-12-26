#pragma once

#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/debug/log/Logger.hpp>
#include <hyprland/src/config/values/types/ColorValue.hpp>
#include <hyprland/src/config/values/types/FloatValue.hpp>
#include <hyprland/src/config/values/types/IntValue.hpp>

inline HANDLE PHANDLE = nullptr;

struct SBolicConfig {
    SP<Config::Values::CIntValue>    columns, gapSize, borderSize, rounding, gestureDistance;
    SP<Config::Values::CColorValue>  bgCol, emptyCol, activeCol, hoverCol;
    SP<Config::Values::CFloatValue>  diskSize, emptyOpacity;
};

inline SBolicConfig g_config;
