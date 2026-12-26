#include "BolicGesture.hpp"
#include "overview.hpp"

#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/output/Monitor.hpp>

void CBolicGesture::begin(const ITrackpadGesture::STrackpadGestureBegin& e) {
    ITrackpadGesture::begin(e);

    m_delta       = 0.F;
    m_firstUpdate = true;

    if (!g_pOverview)
        openOverview(true);
    if (g_pOverview)
        g_pOverview->onSwipeBegin();
}

void CBolicGesture::update(const ITrackpadGesture::STrackpadGestureUpdate& e) {
    // the first update is the one we already got in begin()
    if (m_firstUpdate) {
        m_firstUpdate = false;
        return;
    }

    m_delta += distance(e);

    if (g_pOverview)
        g_pOverview->onSwipeUpdate(m_delta);
}

void CBolicGesture::end(const ITrackpadGesture::STrackpadGestureEnd& e) {
    if (g_pOverview)
        g_pOverview->onSwipeEnd();
}
