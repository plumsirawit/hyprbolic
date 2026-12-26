#include "OverviewPassElement.hpp"
#include "overview.hpp"

#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/Context.hpp>

std::vector<UP<IPassElement>> COverviewPassElement::draw(Render::CRenderContext& ctx) {
    if (g_pOverview)
        g_pOverview->draw(ctx);
    return {};
}

bool COverviewPassElement::needsLiveBlur(Render::CRenderContext& ctx) {
    return false;
}

bool COverviewPassElement::needsPrecomputeBlur(Render::CRenderContext& ctx) {
    return false;
}

std::optional<CBox> COverviewPassElement::boundingBox(Render::CRenderContext& ctx) {
    return CBox{{}, ctx.m_data.pMonitor->m_size};
}

CRegion COverviewPassElement::opaqueRegion(Render::CRenderContext& ctx) {
    return CBox{{}, ctx.m_data.pMonitor->m_size};
}

// A window that changes affects a completely different part of the screen, its own damage is meaningless here.
bool COverviewPassElement::requiresFullDamage(Render::CRenderContext& ctx) {
    return true;
}
