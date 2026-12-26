#pragma once

#include "DiskRenderer.hpp"
#include "Hyperbolic.hpp"
#include "Layout.hpp"

#include <hyprland/src/desktop/DesktopTypes.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/helpers/AnimatedVariable.hpp>
#include <hyprland/src/helpers/time/Time.hpp>

#include <memory>
#include <optional>
#include <unordered_set>
#include <vector>

namespace Render {
    class CRenderContext;
    class CSceneResources;
    class IFramebuffer;
}

class COverview {
  public:
    // swipe: don't open by itself, but follow onSwipeUpdate()
    COverview(PHLMONITOR monitor, bool swipe = false);
    ~COverview();

    // Whether rendering can work at all. If not, the overview must be thrown away again.
    bool good() const;

    // events from the renderer
    void onPreChecks();
    void onPreRender();
    void draw(Render::CRenderContext& ctx);
    // false while we are rendering a workspace into a tile
    bool replacesWorkspace(PHLMONITOR monitor) const;

    // close, and switch to the selected workspace
    void select();
    // close, and stay where we are
    void close();
    // if we are closing, open again
    void reopen();
    bool isClosing() const;

    void onSwipeBegin();
    void onSwipeUpdate(double delta);
    void onSwipeEnd();
    bool isSwiping() const;

    PHLMONITORREF m_monitor;

  private:
    // Only for workspaces that exist, all other tiles look the same
    struct STile {
        PHLWORKSPACEREF          workspace;
        SP<Render::IFramebuffer> fb; // null until it was rendered
        Hyperbolic::SIsometry    placement;
    };

    void                    syncWorkspaces();
    std::string             newWorkspaceAt(const Hyperbolic::SIsometry& placement) const;
    // null renders an empty workspace
    bool                    renderWorkspace(PHLWORKSPACE workspace, SP<Render::IFramebuffer>& fb);
    void                    renderMissing(int max);
    void                    renderChanged();
    bool                    ensureFramebuffer(SP<Render::IFramebuffer>& fb);
    void                    closeTo(const Hyperbolic::SIsometry& placement, bool switchWorkspace);
    bool                    cancelClosing();
    void                    onWorkspaceChanged();
    void                    destroyLater();
    void                    damage();

    std::optional<Hyperbolic::SIsometry> tileAt(const Vector2D& local) const;
    STile*                  workspaceAt(const Hyperbolic::SIsometry& placement);
    // where the active workspace is
    Hyperbolic::SIsometry   home() const;
    std::optional<Hyperbolic::SPoint> toView(const Vector2D& local) const;

    Hyperbolic::SIsometry   currentView() const;
    Hyperbolic::SProjection currentProjection() const;
    double                  diskRadius() const;
    void                    moveViewTo(const Hyperbolic::SIsometry& view);
    void                    freezeView();

    // input
    void registerListeners();
    bool handlesInputAt(const Vector2D& global) const;
    void onPointerDown(const Vector2D& local);
    void onPointerMove(const Vector2D& local);
    void onPointerUp();
    void onKey(const IKeyboard::SKeyEvent& e, Event::SCallbackInfo& info);

    std::vector<STile>           m_tiles;
    SP<Render::IFramebuffer>     m_emptyFB;
    SP<Render::CSceneResources>  m_sceneResources;
    Hyperbolic::STile            m_shape;
    Vector2D                     m_resolution;
    CLayout&                     m_layout;

    PHLWORKSPACE                 m_activeWorkspace;
    // tiles
    Hyperbolic::SIsometry                m_zoom;     // the one that fills the screen when we are closed
    std::optional<Hyperbolic::SIsometry> m_selected; // hovered, or chosen with the keyboard

    // 0 = closed, 1 = open. m_viewProgress is the progress at which m_view applies, always 1 unless closed mid-animation.
    PHLANIMVAR<float>            m_progress;
    double                       m_viewProgress = 1;

    // m_viewTo is approached from m_viewFrom when m_pan goes to 1
    PHLANIMVAR<float>            m_pan;
    Hyperbolic::SIsometry        m_viewFrom, m_viewTo;

    bool                         m_closing       = false;
    bool                         m_destroyQueued = false;
    bool                         m_swiping       = false;
    bool                         m_swipeCloses   = false;
    float                        m_swipeStart    = 0.F;
    bool                         m_renderingTile = false;

    // windows were opened, closed or moved: keep the other workspaces up to date until the animations are over
    std::optional<Time::steady_tp> m_refreshUntil;
    size_t                         m_nextRefresh = 0;

    struct {
        bool     down = false, dragging = false;
        Vector2D start, last;
    } m_pointer;
    std::optional<int32_t>           m_touchID;
    std::unordered_set<uint32_t>     m_swallowedButtons, m_swallowedKeys;

    std::vector<CHyprSignalListener> m_listeners;
};

inline std::unique_ptr<CDiskRenderer> g_pDiskRenderer;
inline std::unique_ptr<COverview>     g_pOverview;

// Opens the overview on the focused monitor, if possible.
void openOverview(bool swipe = false);
