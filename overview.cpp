#include "overview.hpp"
#include "globals.hpp"

// The renderer has no public API to render a workspace into a framebuffer. Include everything from the standard library
// that Hyprland might pull in first, it doesn't survive this.
#include <any>
#include <cctype>
#include <chrono>
#include <expected>
#include <format>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <ranges>
#include <sstream>
#include <thread>
#include <variant>
#define private   public
#define protected public
#include <hyprland/src/output/MonitorResources.hpp>
#include <hyprland/src/render/Renderer.hpp>
#undef private
#undef protected

#include <hyprland/src/animation/AnimationManager.hpp>
#include <hyprland/src/animation/WorkspaceAnimationController.hpp>
#include <hyprland/src/config/shared/actions/ConfigActions.hpp>
#include <hyprland/src/config/shared/animation/AnimationTree.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/managers/SessionLockManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/pointer/cursor/CursorShapeOverrideController.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/SceneResources.hpp>
#include <hyprland/src/render/scene/SceneSelection.hpp>
#include <hyprland/src/state/workspace/Resolver.hpp>
#include <hyprland/src/state/workspace/State.hpp>

#include <hyprland/protocols/wlr-layer-shell-unstable-v1.hpp>
#include <linux/input-event-codes.h>

using namespace Hyperbolic;

// how far the pointer has to move with the button held for it to be a drag instead of a click, in logical pixels
constexpr double DRAG_THRESHOLD = 8;

// tiles that are smaller than this can't be selected with the pointer, in logical pixels
constexpr double MIN_CLICKABLE = 10;

// How many workspaces are rendered right when opening. All others follow, a few per frame.
constexpr int RENDER_AT_ONCE   = 9;
constexpr int RENDER_PER_FRAME = 2;

// for how long to update the workspaces in the background after something happened to a window
constexpr std::chrono::milliseconds REFRESH_TIME{1000};

// how far to look for a free number
constexpr int MAX_WORKSPACE_SEARCH = 1024;

// Outlives the overview, so that everything stays where it was
static CLayout& layoutFor(PHLMONITOR monitor) {
    struct SEntry {
        double  aspect  = 0;
        int     columns = 0;
        CLayout layout;
    };
    static std::map<std::string, SEntry> layouts;

    const double                         ASPECT  = monitor->m_transformedSize.x / monitor->m_transformedSize.y;
    const int                            COLUMNS = std::clamp<int>(g_config.columns->value(), 1, 9);

    // tiles have the shape of the monitor, so if that changes the old positions are meaningless
    if (const auto IT = layouts.find(monitor->m_name); IT != layouts.end() && (IT->second.aspect != ASPECT || IT->second.columns != COLUMNS))
        layouts.erase(IT);

    return layouts.try_emplace(monitor->m_name, SEntry{ASPECT, COLUMNS, CLayout{Hyperbolic::STile{ASPECT}, COLUMNS}}).first->second.layout;
}

COverview::COverview(PHLMONITOR monitor, bool swipe) :
    m_monitor(monitor), m_shape(monitor->m_transformedSize.x / monitor->m_transformedSize.y), m_resolution(monitor->m_transformedSize), m_layout(layoutFor(monitor)),
    m_activeWorkspace(monitor->m_activeWorkspace), m_swiping(swipe) {

    if (!g_pDiskRenderer)
        g_pDiskRenderer = std::make_unique<CDiskRenderer>();
    if (!g_pDiskRenderer->good())
        return;

    // Our own blur buffer etc., so that rendering other workspaces doesn't mess with what's on the monitor.
    m_sceneResources = makeShared<Render::CSceneResources>(g_pHyprRenderer->createFB("hyprbolic blur"));

    if (!renderWorkspace(nullptr, m_emptyFB)) {
        m_emptyFB.reset();
        return;
    }

    // We zoom out of the current workspace, and stay there until the user moves
    syncWorkspaces();
    m_zoom     = home();
    m_viewFrom = m_viewTo = m_zoom.inverse();

    const auto ANIMCONFIG = Config::animationTree()->getAnimationPropertyConfig("windowsMove");
    Animation::mgr()->createAnimation(0.F, m_progress, ANIMCONFIG, AVARDAMAGE_NONE);
    Animation::mgr()->createAnimation(1.F, m_pan, ANIMCONFIG, AVARDAMAGE_NONE);
    renderMissing(RENDER_AT_ONCE);
    m_progress->setUpdateCallback([this](auto) { damage(); });
    m_pan->setUpdateCallback([this](auto) { damage(); });

    if (!swipe)
        *m_progress = 1.F;

    Pointer::Cursor::overrideController->setOverride("left_ptr", Pointer::Cursor::CURSOR_OVERRIDE_UNKNOWN);
    registerListeners();
    damage();
}

COverview::~COverview() {
    Render::GL::g_pHyprOpenGL->makeEGLCurrent();
    m_tiles.clear();
    Pointer::Cursor::overrideController->unsetOverride(Pointer::Cursor::CURSOR_OVERRIDE_UNKNOWN);

    if (const auto MONITOR = m_monitor.lock()) {
        MONITOR->recheckSolitary();
        g_pHyprRenderer->damageMonitor(MONITOR);
    }
}

bool COverview::good() const {
    return g_pDiskRenderer->good() && m_emptyFB;
}

//
// workspaces
//

// Workspaces can come and go at any time
void COverview::syncWorkspaces() {
    std::erase_if(m_tiles, [&](const auto& t) { return !t.workspace || t.workspace->m_monitor != m_monitor; });

    std::vector<PHLWORKSPACE> added;
    for (const auto& ref : State::Workspace::state()->workspaces()) {
        const auto WORKSPACE = ref.lock();
        if (WORKSPACE && WORKSPACE->m_monitor == m_monitor && WORKSPACE->type() != Workspace::eWorkspaceType::SPECIAL &&
            !std::ranges::any_of(m_tiles, [&](const auto& t) { return t.workspace == WORKSPACE; }))
            added.emplace_back(WORKSPACE);
    }

    // in order: named ones last
    std::ranges::sort(added, {}, [](const auto& w) { return std::pair{w->numberedID().value_or(std::numeric_limits<int32_t>::max()), w->addressableName()}; });
    for (const auto& w : added) {
        m_tiles.emplace_back(STile{.workspace = w, .placement = m_layout.place(w->addressableName())});
    }
}

// The name of the workspace to create when going to an empty tile
std::string COverview::newWorkspaceAt(const SIsometry& placement) const {
    const auto TAKEN = [](const std::string& name) {
        return std::ranges::any_of(State::Workspace::state()->workspaces(), [&](const auto& w) { return w->addressableName() == name; });
    };

    // Somebody was here before
    if (const auto NAME = m_layout.at(placement); NAME && !TAKEN(*NAME))
        return std::ranges::all_of(*NAME, ::isdigit) ? *NAME : "name:" + *NAME;

    // The first free number. r~n is the nth workspace that may be on this monitor.
    const auto MONITOR = m_monitor.lock();
    for (int i = 1; i <= MAX_WORKSPACE_SEARCH; ++i) {
        const auto TARGET = State::Workspace::resolver()->getWorkspaceTargetFromString("r~" + std::to_string(i), MONITOR);
        if (!TARGET.valid())
            break;
        const auto NUMBER = std::get_if<Workspace::SWorkspaceNumberedID>(&*TARGET.id);
        if (NUMBER && !m_layout.isReserved(NUMBER->value) && !TAKEN(TARGET.address))
            return TARGET.address;
    }
    return "";
}

COverview::STile* COverview::workspaceAt(const SIsometry& placement) {
    const auto IT = std::ranges::find_if(m_tiles, [&](const auto& t) { return sameTile(t.placement, placement); });
    return IT == m_tiles.end() ? nullptr : &*IT;
}

SIsometry COverview::home() const {
    return m_layout.place(m_activeWorkspace->addressableName());
}

void COverview::onWorkspaceChanged() {
    m_activeWorkspace = m_monitor->m_activeWorkspace;
    syncWorkspaces();
    closeTo(home(), false);
}

//
// rendering
//

bool COverview::ensureFramebuffer(SP<Render::IFramebuffer>& fb) {
    if (!fb)
        fb = g_pHyprRenderer->createFB("hyprbolic workspace");

    // Same format and color space as the monitor's own buffers, we copy the pixels as they are.
    const auto RESOURCES = m_monitor->resources();
    if (!RESOURCES)
        return false;

    if (fb->m_size != m_resolution || fb->m_drmFormat != RESOURCES->m_drmFormat)
        fb->alloc(m_resolution.x, m_resolution.y, RESOURCES->m_drmFormat);
    fb->setImageDescription(RESOURCES->m_imageDescription);

    return fb->isAllocated();
}

bool COverview::renderWorkspace(PHLWORKSPACE workspace, SP<Render::IFramebuffer>& fb) {
    const auto MONITOR = m_monitor.lock();
    // The one that would be on the screen without us. Goes through the normal code path, so it's exactly what the user
    // saw a moment ago, including special workspaces.
    const bool ACTIVE = workspace && workspace == MONITOR->m_activeWorkspace;

    if (!ensureFramebuffer(fb))
        return false;

    CRegion                damage{CBox{{}, m_resolution}};
    Render::SRenderOptions options;
    options.sceneResources = m_sceneResources;
    if (!g_pHyprRenderer->beginRender(MONITOR, damage, Render::RENDER_MODE_FULL_FAKE, nullptr, fb, false, options)) {
        LOG(Log::ERR, "[hyprbolic] couldn't render workspace {}", workspace ? workspace->addressableName() : "(empty)");
        return false;
    }

    const auto NOW = Time::steadyNow();
    auto&      ctx = g_pHyprRenderer->context();

    ctx.m_data.blockScreenShader = true; // will be applied to the overview as a whole
    // Apps wait for this before they draw their next frame, so only the active workspace stays alive.
    ctx.m_blockSurfaceFeedback = !ACTIVE;

    g_pHyprRenderer->draw(ctx, CClearPassElement::SClearData{{0, 0, 0, 1}}, damage);
    g_pHyprRenderer->startRenderPass(ctx);

    // Not a part of the workspace, those are drawn on top of the overview. See hkRenderWorkspace().
    auto&      overlays = MONITOR->m_layerSurfaceLayers[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY];
    const auto OVERLAYS = std::exchange(overlays, {});

    m_renderingTile = true;
    if (workspace && !ACTIVE)
        g_pHyprRenderer->renderWorkspace(ctx, workspace, NOW, Render::eSceneMode::WORKSPACE_WITH_SHELL);
    else
        g_pHyprRenderer->renderWorkspace(ctx, MONITOR, workspace, NOW, CBox{{}, m_resolution});
    m_renderingTile = false;

    overlays = OVERLAYS;

    g_pHyprRenderer->endRender();
    CDiskRenderer::generateMipmaps(fb->getTexture());
    return true;
}

// Renders the workspaces that weren't yet, starting with those we look at
void COverview::renderMissing(int max) {
    std::vector<STile*> missing;
    for (auto& t : m_tiles) {
        if (!t.fb)
            missing.emplace_back(&t);
    }
    if (missing.empty())
        return;

    const auto VIEW = currentView();
    std::ranges::sort(missing, {}, [&](const auto* t) { return (VIEW * t->placement).origin().z; });
    for (auto* t : missing | std::views::take(max)) {
        SP<Render::IFramebuffer> fb;
        if (renderWorkspace(t->workspace.lock(), fb))
            t->fb = fb;
    }

    damage();
}

// Takes turns, one workspace per frame
void COverview::renderChanged() {
    if (!m_refreshUntil)
        return;
    if (Time::steadyNow() > *m_refreshUntil)
        m_refreshUntil.reset();

    for (size_t i = 0; i < m_tiles.size(); ++i) {
        auto& tile = m_tiles[m_nextRefresh++ % m_tiles.size()];
        if (tile.workspace == m_activeWorkspace || !tile.fb)
            continue;
        renderWorkspace(tile.workspace.lock(), tile.fb);
        break;
    }

    damage();
}

bool COverview::replacesWorkspace(PHLMONITOR monitor) const {
    return !m_renderingTile && !m_destroyQueued && m_monitor == monitor;
}

void COverview::onPreChecks() {
    // Fullscreen windows bypass normal rendering, which would bypass us as well.
    m_monitor->m_solitaryClient.reset();
}

void COverview::onPreRender() {
    if (m_destroyQueued)
        return;

    if (g_pSessionLockManager->isSessionLocked() || m_monitor->m_transformedSize != m_resolution || !m_monitor->m_activeWorkspace) {
        destroyLater();
        return;
    }

    if (m_monitor->m_activeWorkspace != m_activeWorkspace) {
        // The user switched with a keybind
        onWorkspaceChanged();
        if (m_destroyQueued)
            return;
    }

    syncWorkspaces();
    for (auto& t : m_tiles) {
        if (t.workspace == m_activeWorkspace)
            renderWorkspace(m_activeWorkspace, t.fb);
    }
    renderMissing(RENDER_PER_FRAME);
    renderChanged();
}

void COverview::draw(Render::CRenderContext& ctx) {
    const float                 PROGRESS   = std::clamp(m_progress->value(), 0.F, 1.F);
    // in the center, a hyperbolic unit is this many pixels
    const float                 UNIT  = diskRadius() / 2;
    const float                 SCALE = m_monitor->m_scale;
    const auto                  COLOR = [&](const auto& value) { return g_pHyprRenderer->getConvertedColor(ctx, CHyprColor(value->value())); };

    // Klein units get larger towards the edges of a tile, which is where these are used
    const float                 KLEINUNIT  = UNIT / (1 - m_shape.kleinWidth * m_shape.kleinHeight);
    const float                 BORDERSIZE = PROGRESS * g_config.borderSize->value() * SCALE / KLEINUNIT;

    const CDiskRenderer::SFrame FRAME{
        .resolution = m_resolution,
        .projection = currentProjection(),
        .view       = currentView(),
        .tile       = m_shape,
        .background = COLOR(g_config.bgCol),
        // everything that isn't there when a workspace is fullscreen has to fade in
        .gap      = std::clamp(PROGRESS * g_config.gapSize->value() * SCALE / UNIT, 0.F, (float)m_shape.halfHeight),
        .rounding = std::clamp(PROGRESS * g_config.rounding->value() * SCALE / KLEINUNIT, 0.F, (float)m_shape.kleinHeight / 2),
    };

    g_pDiskRenderer->begin();
    g_pDiskRenderer->drawBackground(FRAME, m_emptyFB->getTexture(), g_config.emptyOpacity->value(), COLOR(g_config.emptyCol), PROGRESS * SCALE);

    if (m_selected && !workspaceAt(*m_selected))
        g_pDiskRenderer->drawTile(FRAME, *m_selected, m_emptyFB->getTexture(), {.borderColor = COLOR(g_config.hoverCol), .borderSize = BORDERSIZE});

    for (const auto& t : m_tiles) {
        const bool HOVERED = m_selected && sameTile(*m_selected, t.placement);
        const bool ACTIVE  = t.workspace == m_activeWorkspace;

        g_pDiskRenderer->drawTile(FRAME, t.placement, (t.fb ? t.fb : m_emptyFB)->getTexture(),
                                  {
                                      .borderColor = COLOR(HOVERED ? g_config.hoverCol : g_config.activeCol),
                                      .borderSize  = HOVERED || ACTIVE ? BORDERSIZE : 0.F,
                                  });
    }

    g_pDiskRenderer->end();
}

void COverview::damage() {
    if (const auto MONITOR = m_monitor.lock())
        g_pHyprRenderer->damageMonitor(MONITOR);
}

//
// view
//

double COverview::diskRadius() const {
    return std::min(m_resolution.x, m_resolution.y) / 2 * g_config.diskSize->value();
}

SProjection COverview::currentProjection() const {
    const double T = m_progress->value();
    // At 0, the tile in the center is a flat rectangle that fits the screen exactly.
    return {.radius = std::lerp(m_resolution.x / 2 / m_shape.kleinWidth, diskRadius(), T), .lambda = std::clamp(T, 0.0, 1.0)};
}

SIsometry COverview::currentView() const {
    const auto VIEW = interpolate(m_viewFrom, m_viewTo, m_pan->value());
    return interpolate(m_zoom.inverse(), VIEW, std::min(m_progress->value() / m_viewProgress, 1.0));
}

void COverview::moveViewTo(const SIsometry& view) {
    m_viewFrom = normalized(interpolate(m_viewFrom, m_viewTo, m_pan->value()));
    m_viewTo   = normalized(view);
    m_pan->setValueAndWarp(0.F);
    *m_pan = 1.F;
}

// Continue from what's visible right now, regardless of which animations got us here.
void COverview::freezeView() {
    const auto VIEW = normalized(currentView());
    m_viewFrom = m_viewTo = VIEW;
    m_pan->setValueAndWarp(1.F);
    m_viewProgress = std::max(m_progress->value(), 0.001F);
}

std::optional<SPoint> COverview::toView(const Vector2D& local) const {
    const auto POS = local * m_monitor->m_scale - m_resolution / 2.0;
    return currentProjection().unproject(POS.x, POS.y);
}

std::optional<SIsometry> COverview::tileAt(const Vector2D& local) const {
    const auto POINT = toView(local);
    if (!POINT)
        return std::nullopt;

    const auto VIEW = currentView();
    const auto TILE = m_shape.tileAt(VIEW.inverse() * *POINT);
    if (!withinReach(TILE.origin()))
        return std::nullopt;

    // There are always even smaller ones towards the edge
    const auto BOUNDS = m_shape.bounds(VIEW * TILE, currentProjection());
    if (std::max(BOUNDS.x2 - BOUNDS.x1, BOUNDS.y2 - BOUNDS.y1) < MIN_CLICKABLE * m_monitor->m_scale)
        return std::nullopt;
    return TILE;
}

//
// closing
//

void COverview::destroyLater() {
    if (m_destroyQueued)
        return;

    m_destroyQueued = true;
    damage();
    // we might be in a callback of something we own
    g_pEventLoopManager->doLater([] {
        if (g_pOverview && g_pOverview->m_destroyQueued)
            g_pOverview.reset();
    });
}

void COverview::select() {
    closeTo(m_selected.value_or(home()), true);
}

void COverview::close() {
    closeTo(home(), false);
}

void COverview::closeTo(const SIsometry& placement, bool switchWorkspace) {
    if (m_closing || m_destroyQueued)
        return;

    m_closing = true;
    m_swiping = false;
    m_pointer = {};

    // the way around that's on the screen right now
    freezeView();
    m_zoom = upright(m_viewTo, placement);

    if (switchWorkspace && !sameTile(m_zoom, home())) {
        const auto  MONITOR = m_monitor.lock();
        const auto  OLD     = m_activeWorkspace;
        const auto  TILE    = workspaceAt(m_zoom);
        // This is the only place where new workspaces come from
        const auto  NAME = TILE ? TILE->workspace->addressableName() : newWorkspaceAt(m_zoom);

        Desktop::focusState()->rawMonitorFocus(MONITOR);
        // it would cover the workspace that was selected
        MONITOR->setSpecialWorkspace(nullptr);
        const auto RESULT = TILE ? Config::Actions::changeWorkspace(TILE->workspace.lock()) : Config::Actions::changeWorkspace(NAME);
        if (!RESULT)
            LOG(Log::ERR, "[hyprbolic] couldn't switch to workspace {}: {}", NAME, RESULT.error().message);

        if (MONITOR->m_activeWorkspace && MONITOR->m_activeWorkspace != OLD) {
            // We are the animation, skip the normal one
            Animation::Workspace::startAnimation(OLD, Animation::Workspace::ANIMATION_TYPE_OUT, false, true);
            Animation::Workspace::startAnimation(MONITOR->m_activeWorkspace, Animation::Workspace::ANIMATION_TYPE_IN, true, true);
            m_activeWorkspace = MONITOR->m_activeWorkspace;
        } else
            m_zoom = upright(m_viewTo, home());
    }

    // From now on it's here, and this way around
    m_layout.claim(m_activeWorkspace->addressableName(), m_zoom);
    std::erase_if(m_tiles, [&](const auto& t) { return t.workspace == m_activeWorkspace && !sameTile(t.placement, m_zoom); });
    syncWorkspaces();

    // there is nothing to animate, so the callback wouldn't be called
    if (m_progress->value() <= 0.F) {
        destroyLater();
        return;
    }

    *m_progress = 0.F;
    m_progress->setCallbackOnEnd([this](auto) { destroyLater(); });
    damage();
}

bool COverview::cancelClosing() {
    if (!m_closing || m_destroyQueued)
        return false;

    m_closing = false;
    m_selected.reset();
    // it would destroy us
    m_progress->setCallbackOnEnd([](auto) {});
    return true;
}

void COverview::reopen() {
    if (!cancelClosing())
        return;

    *m_progress = 1.F;
    damage();
}

bool COverview::isClosing() const {
    return m_closing;
}

//
// input
//

void COverview::onSwipeBegin() {
    if (m_closing && !cancelClosing())
        return;

    // Swiping while we are open closes us. If we were still closing, continue from there
    m_swiping     = true;
    m_swipeCloses = m_progress->goal() > 0.5F;
    m_swipeStart  = m_swipeCloses ? 1.F : m_progress->value();
    if (m_swipeCloses) {
        m_progress->setValueAndWarp(1.F);
        freezeView();
        m_zoom = upright(m_viewTo, m_selected.value_or(home()));
    }
}

void COverview::onSwipeUpdate(double delta) {
    if (!m_swiping || m_closing)
        return;

    const double PERC = std::max(delta / std::max<double>(g_config.gestureDistance->value(), 1), 0.0);
    m_progress->setValueAndWarp(std::clamp(m_swipeStart + (m_swipeCloses ? -PERC : PERC), 0.0, 1.0));
    damage();
}

void COverview::onSwipeEnd() {
    if (!m_swiping || m_closing)
        return;

    m_swiping = false;
    if (m_progress->value() < 0.5F)
        closeTo(m_zoom, m_swipeCloses);
    else
        *m_progress = 1.F;
}

bool COverview::isSwiping() const {
    return m_swiping;
}

bool COverview::handlesInputAt(const Vector2D& global) const {
    return !m_closing && !m_destroyQueued && m_monitor && m_monitor->logicalBox().containsPoint(global) && !g_pSessionLockManager->isSessionLocked();
}

void COverview::onPointerDown(const Vector2D& local) {
    m_pointer = {.down = true, .start = local, .last = local};
    if (!m_swiping)
        m_selected = tileAt(local);
    damage();
}

void COverview::onPointerMove(const Vector2D& local) {
    if (m_swiping)
        return;

    // not while we're still opening, the view is not ours yet
    if (m_pointer.down && !m_pointer.dragging && !m_progress->isBeingAnimated() && local.distance(m_pointer.start) > DRAG_THRESHOLD) {
        m_pointer.dragging = true;
        m_pointer.last     = m_pointer.start;
        m_selected.reset();
        freezeView();
    }

    if (m_pointer.dragging) {
        // Keep the point that was grabbed below the pointer
        const auto FROM = toView(m_pointer.last), TO = toView(local);
        if (FROM && TO) {
            const auto VIEW = normalized(drag(*FROM, *TO) * m_viewTo);
            if (withinReach(VIEW.origin()))
                m_viewFrom = m_viewTo = VIEW;
            m_pointer.last = local;
        }
        damage();
        return;
    }

    const auto TILE = tileAt(local);
    if (TILE.has_value() != m_selected.has_value() || (TILE && !sameTile(*TILE, *m_selected))) {
        m_selected = TILE;
        damage();
    }
}

void COverview::onPointerUp() {
    const auto POINTER = std::exchange(m_pointer, {});
    if (!POINTER.down || m_swiping)
        return;

    if (!POINTER.dragging) {
        if (m_selected)
            select();
        return;
    }

    // In hyperbolic space, dragging things around in a circle rotates them. Turn whatever is in the center upright again.
    const auto CENTER = upright(m_viewTo, m_shape.tileAt(m_viewTo.inverse().origin()));
    moveViewTo(rotation(-decompose(m_viewTo * CENTER).angle) * m_viewTo);
}

void COverview::onKey(const IKeyboard::SKeyEvent& e, Event::SCallbackInfo& info) {
    if (e.state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        info.cancelled = info.cancelled || m_swallowedKeys.erase(e.keycode);
        return;
    }

    if (m_closing || m_destroyQueued || m_swiping || m_pointer.down || Desktop::focusState()->monitor() != m_monitor || g_pSessionLockManager->isSessionLocked() ||
        g_pInputManager->getModsFromAllKBs() & ~(Input::HL_MODIFIER_CAPS | Input::HL_MODIFIER_MOD2 /* num lock */))
        return;

    int direction = -1; // as in STile::neighbors()
    switch (e.keycode) {
        case KEY_RIGHT: direction = 0; break;
        case KEY_DOWN: direction = 1; break;
        case KEY_LEFT: direction = 2; break;
        case KEY_UP: direction = 3; break;
        case KEY_ENTER:
        case KEY_KPENTER:
        case KEY_ESC: break;
        default: return;
    }

    info.cancelled = true;
    m_swallowedKeys.emplace(e.keycode);

    if (e.keycode == KEY_ESC)
        close();
    else if (e.keycode == KEY_ENTER || e.keycode == KEY_KPENTER)
        select();
    else {
        const auto NEXT = m_shape.neighbors(upright(m_viewTo, m_selected.value_or(home())))[direction];
        if (!withinReach(NEXT.origin()))
            return;
        m_selected = NEXT;
        moveViewTo(NEXT.inverse());
        damage();
    }
}

void COverview::registerListeners() {
    auto&      events = Event::bus()->m_events;

    const auto LOCAL = [this] { return g_pInputManager->getMouseCoordsInternal() - m_monitor->m_position; };

    const auto REFRESH = [this] {
        m_refreshUntil = Time::steadyNow() + REFRESH_TIME;
        damage();
    };
    m_listeners.emplace_back(events.window.open.listen([REFRESH](PHLWINDOW) { REFRESH(); }));
    m_listeners.emplace_back(events.window.close.listen([REFRESH](PHLWINDOW) { REFRESH(); }));
    m_listeners.emplace_back(events.window.moveToWorkspace.listen([REFRESH](PHLWINDOW, PHLWORKSPACE) { REFRESH(); }));

    m_listeners.emplace_back(events.input.mouse.move.listen([this, LOCAL](Vector2D, Event::SCallbackInfo& info) {
        if (!handlesInputAt(g_pInputManager->getMouseCoordsInternal()))
            return;
        info.cancelled = true;
        onPointerMove(LOCAL());
    }));

    m_listeners.emplace_back(events.input.mouse.button.listen([this, LOCAL](IPointer::SButtonEvent e, Event::SCallbackInfo& info) {
        if (e.state == WL_POINTER_BUTTON_STATE_RELEASED) {
            // whoever got the press gets the release
            if (!m_swallowedButtons.erase(e.button))
                return;
            info.cancelled = true;
            if (e.button == BTN_LEFT && !m_closing)
                onPointerUp();
            return;
        }

        if (!handlesInputAt(g_pInputManager->getMouseCoordsInternal()))
            return;
        info.cancelled = true;
        m_swallowedButtons.emplace(e.button);
        if (e.button == BTN_LEFT)
            onPointerDown(LOCAL());
    }));

    m_listeners.emplace_back(events.input.mouse.axis.listen([this](IPointer::SAxisEvent, Event::SCallbackInfo& info) {
        // don't scroll in windows that aren't really there
        if (handlesInputAt(g_pInputManager->getMouseCoordsInternal()))
            info.cancelled = true;
    }));

    m_listeners.emplace_back(events.input.touch.down.listen([this](ITouch::SDownEvent e, Event::SCallbackInfo& info) {
        if (!m_monitor || (e.device && !e.device->m_boundOutput.empty() && e.device->m_boundOutput != m_monitor->m_name) ||
            !handlesInputAt(m_monitor->m_position + e.pos * m_monitor->m_size))
            return;
        info.cancelled = true;
        if (!m_touchID) {
            m_touchID = e.touchID;
            onPointerDown(e.pos * m_monitor->m_size);
        }
    }));

    m_listeners.emplace_back(events.input.touch.motion.listen([this](ITouch::SMotionEvent e, Event::SCallbackInfo& info) {
        if (m_closing || m_touchID != e.touchID || !m_monitor)
            return;
        info.cancelled = true;
        onPointerMove(e.pos * m_monitor->m_size);
    }));

    m_listeners.emplace_back(events.input.touch.up.listen([this](ITouch::SUpEvent e, Event::SCallbackInfo& info) {
        if (m_touchID != e.touchID)
            return;
        info.cancelled = true;
        m_touchID.reset();
        if (!m_closing)
            onPointerUp();
    }));

    m_listeners.emplace_back(events.input.keyboard.key.listen([this](IKeyboard::SKeyEvent e, Event::SCallbackInfo& info) { onKey(e, info); }));
}
