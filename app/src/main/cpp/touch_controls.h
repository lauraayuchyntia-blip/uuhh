#pragma once
#include <cstdint>
#include <vector>

namespace varmintz {

enum class VirtualButton : std::uint8_t {
    Up = 0,
    Down,
    Left,
    Right,
    Action,
    Pause,
    Count
};

struct ScreenRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    std::uint8_t r = 220;
    std::uint8_t g = 226;
    std::uint8_t b = 235;
    std::uint8_t a = 72;
    VirtualButton button = VirtualButton::Up;
};

struct TouchEventResult {
    bool consumed = false;
    std::uint8_t pressedMask = 0;
    std::uint8_t changedMask = 0;
};

class TouchControls {
public:
    void layout(int screenW, int screenH);
    TouchEventResult handlePointer(int pointerId, float x, float y, bool down, bool move);
    bool isPressed(VirtualButton btn) const;
    const std::vector<ScreenRect>& rects() const { return rects_; }
    static int toAndroidKeyCode(VirtualButton btn);

private:
    std::vector<ScreenRect> rects_;
    int activePointerButton_[16] = {-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
    std::uint8_t mask_ = 0;

    int hitTest(float x, float y) const;
    void recomputeMask();
};

} // namespace varmintz
