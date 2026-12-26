#include "BolicGesture.hpp"
#include "OverviewPassElement.hpp"
#include "globals.hpp"
#include "overview.hpp"

// for IHyprRenderer::renderWorkspace, see overview.cpp
#include <any>
#include <chrono>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <ranges>
#include <sstream>
#include <thread>
#include <variant>
#define private   public
#define protected public
#include <hyprland/src/render/Renderer.hpp>
#undef private
#undef protected

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/keybinds/Resolver.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/input/trackpad/TrackpadGestures.hpp>
#include <hyprland/src/plugins/HookSystem.hpp>

#include <hyprland/protocols/wlr-layer-shell-unstable-v1.hpp>
#include <bit>
#include <lua.hpp>

//
// The hook. While we are open, we draw the overview instead of the active workspace.
//

using RenderWorkspaceMember = void (Render::IHyprRenderer::*)(Render::CRenderContext&, PHLMONITOR, PHLWORKSPACE, const Time::steady_tp&, const CBox&);
using RenderWorkspaceFn     = void (*)(Render::IHyprRenderer*, Render::CRenderContext&, PHLMONITOR, PHLWORKSPACE, const Time::steady_tp&, const CBox&);

static CFunctionHook* g_pRenderWorkspaceHook = nullptr;

static void           hkRenderWorkspace(Render::IHyprRenderer* self, Render::CRenderContext& ctx, PHLMONITOR monitor, PHLWORKSPACE workspace, const Time::steady_tp& now,
                                        const CBox& geometry) {
    if (g_pOverview && g_pOverview->replacesWorkspace(monitor)) {
        Render::IHyprRenderer::addPassElement(ctx, makeUnique<COverviewPassElement>());

        // These float above everything, they aren't a part of any workspace. Most importantly, this includes programs
        // that draw their own cursor.
        for (const auto& ls : monitor->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY]) {
            self->renderLayer(ctx, ls.lock(), monitor, now);
        }
        return;
    }

    reinterpret_cast<RenderWorkspaceFn>(g_pRenderWorkspaceHook->m_original)(self, ctx, monitor, workspace, now, geometry);
}

static bool hookRenderWorkspace() {
    // Instead of looking the function up by name, let the compiler do it. If Hyprland changes it, we fail to build
    // instead of crashing. For non-virtual functions, a member function pointer starts with the address (Itanium ABI).
    struct SMemberPointer {
        void*     address = nullptr;
        ptrdiff_t adjust  = 0;
    };
    const RenderWorkspaceMember MEMBER = &Render::IHyprRenderer::renderWorkspace;

    g_pRenderWorkspaceHook = HyprlandAPI::createFunctionHook(PHANDLE, std::bit_cast<SMemberPointer>(MEMBER).address, reinterpret_cast<void*>(&hkRenderWorkspace));
    return g_pRenderWorkspaceHook && g_pRenderWorkspaceHook->hook();
}

//
// Actions
//

void openOverview(bool swipe) {
    const auto MONITOR = Desktop::focusState()->monitor();
    if (g_pOverview || !MONITOR || !MONITOR->m_activeWorkspace || MONITOR->isMirror() || g_pSessionLockManager->isSessionLocked())
        return;

    g_pOverview = std::make_unique<COverview>(MONITOR, swipe);
    if (g_pOverview->good())
        return;

    g_pOverview.reset();
    HyprlandAPI::addNotification(PHANDLE, "[hyprbolic] Can't open the overview, check the log", CHyprColor{1.0, 0.2, 0.2, 1.0}, 5000);
}

// hl.plugin.hyprbolic.bolic("toggle" / "on" / "off" / "select")
static int luaBolic(lua_State* L) {
    const std::string ARG = luaL_optstring(L, 1, "toggle");

    if (g_pOverview && g_pOverview->isSwiping())
        return 0;

    if (ARG == "select") {
        if (g_pOverview)
            g_pOverview->select();
    } else if (ARG == "off" || ARG == "close" || ARG == "disable" || (ARG == "toggle" && g_pOverview && !g_pOverview->isClosing())) {
        if (g_pOverview)
            g_pOverview->close();
    } else if (ARG == "on" || ARG == "open" || ARG == "enable" || ARG == "toggle") {
        if (g_pOverview)
            g_pOverview->reopen();
        else
            openOverview();
    } else
        return luaL_error(L, "hyprbolic: invalid argument \"%s\", expected toggle, select, on or off", ARG.c_str());

    return 0;
}

//
// Gestures
//

struct SGesture {
    size_t                    fingers   = 0;
    eTrackpadGestureDirection direction = TRACKPAD_GESTURE_DIR_NONE;
    Input::ModifierMask       mods      = Input::HL_MODIFIER_NONE;
    float                     scale     = 1.F;
};

static std::vector<SGesture> g_gestures;

// hl.plugin.hyprbolic.gesture({ fingers = 4, direction = "up", mods = "SUPER", scale = 1.0 })
static int luaGesture(lua_State* L) {
    SGesture gesture;

    // luaL_error doesn't run destructors, so no std::string may be alive when it's called
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "fingers");
    lua_getfield(L, 1, "direction");
    lua_getfield(L, 1, "mods");
    lua_getfield(L, 1, "scale");

    const auto FINGERS = luaL_checkinteger(L, -4);
    if (FINGERS < 2 || FINGERS > 9)
        return luaL_error(L, "hyprbolic: fingers must be between 2 and 9");

    gesture.fingers   = FINGERS;
    gesture.direction = g_pTrackpadGestures->dirForString(luaL_checkstring(L, -3));
    if (gesture.direction == TRACKPAD_GESTURE_DIR_NONE)
        return luaL_error(L, "hyprbolic: invalid gesture direction");

    if (const char* mods = luaL_optstring(L, -2, nullptr))
        gesture.mods = Keybinds::modMaskFromString(mods);

    gesture.scale = luaL_optnumber(L, -1, 1.0);
    lua_pop(L, 4);

    if (std::abs(gesture.scale) < 0.1F || std::abs(gesture.scale) > 10.F)
        return luaL_error(L, "hyprbolic: scale must be between 0.1 and 10");

    {
        const auto RESULT = g_pTrackpadGestures->addGesture(makeUnique<CBolicGesture>(), gesture.fingers, gesture.direction, gesture.mods, gesture.scale, false);
        if (RESULT) {
            g_gestures.emplace_back(gesture);
            return 0;
        }
        lua_pushfstring(L, "hyprbolic: %s", RESULT.error().c_str());
    }
    return lua_error(L);
}

//
// Plugin
//

static std::vector<CHyprSignalListener> g_listeners;

template <typename T, typename... Args>
static SP<T> addConfigValue(const char* name, const char* description, Args&&... args) {
    auto value = makeShared<T>(name, description, std::forward<Args>(args)...);
    if (!HyprlandAPI::addConfigValueV2(PHANDLE, value))
        throw std::runtime_error(std::string{"[hyprbolic] Couldn't register "} + name);
    return value;
}

// Do NOT change this function.
APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    PHANDLE = handle;

    const auto FAIL = [](const std::string& reason) {
        HyprlandAPI::addNotification(PHANDLE, "[hyprbolic] Failure in initialization: " + reason, CHyprColor{1.0, 0.2, 0.2, 1.0}, 5000);
        throw std::runtime_error("[hyprbolic] " + reason);
    };

    if (std::string{__hyprland_api_get_hash()} != __hyprland_api_get_client_hash())
        FAIL("Version mismatch (headers ver is not equal to running hyprland ver)");

    using namespace Config::Values;
    g_config.columns         = addConfigValue<CIntValue>("plugin:hyprbolic:columns", "the first columns² workspaces start as a grid, with this many per row", 3, SIntValueOptions{.min = 1, .max = 9});
    g_config.gapSize         = addConfigValue<CIntValue>("plugin:hyprbolic:gap_size", "gap between the workspaces", 5, SIntValueOptions{.min = 0, .max = 100});
    g_config.borderSize      = addConfigValue<CIntValue>("plugin:hyprbolic:border_size", "border of the hovered and active workspace", 3, SIntValueOptions{.min = 0, .max = 50});
    g_config.rounding        = addConfigValue<CIntValue>("plugin:hyprbolic:rounding", "corner rounding of the workspaces", 8, SIntValueOptions{.min = 0, .max = 200});
    g_config.diskSize        = addConfigValue<CFloatValue>("plugin:hyprbolic:disk_size", "diameter of the disk, relative to the shorter side of the monitor", 0.96F,
                                                           SFloatValueOptions{.min = 0.3F, .max = 4.F});
    g_config.emptyOpacity    = addConfigValue<CFloatValue>("plugin:hyprbolic:empty_opacity", "opacity of the tiles without a workspace", 0.5F, SFloatValueOptions{.min = 0.F, .max = 1.F});
    g_config.bgCol           = addConfigValue<CColorValue>("plugin:hyprbolic:bg_col", "color of the background and the gaps", 0xFF111111);
    g_config.emptyCol        = addConfigValue<CColorValue>("plugin:hyprbolic:empty_col", "outline of the tiles without a workspace", 0x667F8FA6);
    g_config.activeCol       = addConfigValue<CColorValue>("plugin:hyprbolic:active_col", "border color of the active workspace", 0xFF7F8FA6);
    g_config.hoverCol        = addConfigValue<CColorValue>("plugin:hyprbolic:hover_col", "border color of the hovered workspace", 0xFF33CCFF);
    g_config.gestureDistance = addConfigValue<CIntValue>("plugin:hyprbolic:gesture_distance", "how far to swipe", 200, SIntValueOptions{.min = 1});

    if (!hookRenderWorkspace())
        FAIL("Couldn't hook renderWorkspace");

    HyprlandAPI::addLuaFunction(PHANDLE, "hyprbolic", "bolic", ::luaBolic);
    HyprlandAPI::addLuaFunction(PHANDLE, "hyprbolic", "gesture", ::luaGesture);

    auto& events = Event::bus()->m_events;
    g_listeners.emplace_back(events.render.preChecks.listen([](PHLMONITOR monitor) {
        if (g_pOverview && g_pOverview->m_monitor == monitor)
            g_pOverview->onPreChecks();
    }));
    g_listeners.emplace_back(events.render.pre.listen([](PHLMONITOR monitor) {
        if (g_pOverview && g_pOverview->m_monitor == monitor)
            g_pOverview->onPreRender();
    }));
    g_listeners.emplace_back(events.monitor.preRemoved.listen([](PHLMONITOR monitor) {
        if (g_pOverview && g_pOverview->m_monitor == monitor)
            g_pOverview.reset();
    }));
    // Hyprland drops all gestures here
    g_listeners.emplace_back(events.config.preReload.listen([] { g_gestures.clear(); }));

    // the config was read before we were here
    HyprlandAPI::reloadConfig();

    return {"hyprbolic", "An overview of your workspaces in hyperbolic space", "plumsirawit", "1.0"};
}

APICALL EXPORT void PLUGIN_EXIT() {
    // Nothing may refer to our code once it's unloaded
    g_listeners.clear();
    g_pOverview.reset();
    g_pDiskRenderer.reset();

    for (const auto& g : g_gestures) {
        (void)g_pTrackpadGestures->removeGesture(g.fingers, g.direction, g.mods, g.scale, false);
    }
    g_gestures.clear();
    g_config = {};
}
