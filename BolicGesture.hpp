#pragma once

#include <hyprland/src/managers/input/trackpad/gestures/ITrackpadGesture.hpp>

class CBolicGesture : public ITrackpadGesture {
  public:
    CBolicGesture()          = default;
    virtual ~CBolicGesture() = default;

    virtual void begin(const ITrackpadGesture::STrackpadGestureBegin& e) override;
    virtual void update(const ITrackpadGesture::STrackpadGestureUpdate& e) override;
    virtual void end(const ITrackpadGesture::STrackpadGestureEnd& e) override;

  private:
    float m_delta       = 0.F;
    bool  m_firstUpdate = false;
};
