#include "touch_controls.h"
#include <algorithm>

namespace varmintz {

namespace {
// Standard Android KeyEvent codes (kept header-independent for host unit tests).
constexpr int kKeyUp = 19;
constexpr int kKeyDown = 20;
constexpr int kKeyLeft = 21;
constexpr int kKeyRight = 22;
constexpr int kKeyEnter = 66;
constexpr int kKeyEscape = 111;
} // namespace

void TouchControls::layout(int screenW, int screenH) {
    rects_.clear();
    float w = static_cast<float>(std::max(screenW, 1));
    float h = static_cast<float>(std::max(screenH, 1));
    float btn = std::clamp(h * 0.145f, 52.0f, 112.0f);
    float gap = 6.0f;
    float padX = std::max(18.0f, w * 0.03f);
    float padBottom = std::max(18.0f, h * 0.05f);

    float dpadBaseX = padX;
    float dpadBaseY = h - padBottom - btn * 3.0f - gap * 2.0f;

    // Calm translucent neutral D-Pad (unslop style: zero glow, crisp geometry)
    rects_.push_back({dpadBaseX + btn + gap, dpadBaseY, btn, btn, 224, 232, 240, 68, VirtualButton::Up});
    rects_.push_back({dpadBaseX, dpadBaseY + btn + gap, btn, btn, 224, 232, 240, 68, VirtualButton::Left});
    rects_.push_back({dpadBaseX + (btn + gap) * 2.0f, dpadBaseY + btn + gap, btn, btn, 224, 232, 240, 68, VirtualButton::Right});
    rects_.push_back({dpadBaseX + btn + gap, dpadBaseY + (btn + gap) * 2.0f, btn, btn, 224, 232, 240, 68, VirtualButton::Down});

    // Right side: Action button (single subtle green accent) + Pause top-right
    float actSize = btn * 1.22f;
    rects_.push_back({w - padX - actSize, h - padBottom - actSize, actSize, actSize, 76, 175, 80, 92, VirtualButton::Action});

    float pauseW = btn * 0.85f;
    float pauseH = btn * 0.56f;
    rects_.push_back({w - padX - pauseW, padBottom, pauseW, pauseH, 200, 210, 222, 64, VirtualButton::Pause});
}

int TouchControls::hitTest(float x, float y) const {
    for (std::size_t i = 0; i < rects_.size(); ++i) {
        const auto& r = rects_[i];
        if (x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h) {
            return static_cast<int>(r.button);
        }
    }
    return -1;
}

void TouchControls::recomputeMask() {
    std::uint8_t next = 0;
    for (int i = 0; i < 16; ++i) {
        if (activePointerButton_[i] >= 0 && activePointerButton_[i] < 8) {
            next |= static_cast<std::uint8_t>(1u << activePointerButton_[i]);
        }
    }
    mask_ = next;
}

TouchEventResult TouchControls::handlePointer(int pointerId, float x, float y, bool down, bool move) {
    TouchEventResult res{};
    if (pointerId < 0 || pointerId >= 16) return res;

    std::uint8_t prev = mask_;
    if (down || move) {
        int hit = hitTest(x, y);
        if (hit >= 0) {
            activePointerButton_[pointerId] = hit;
            res.consumed = true;
        } else if (move) {
            activePointerButton_[pointerId] = -1;
        }
    } else {
        res.consumed = (activePointerButton_[pointerId] >= 0);
        activePointerButton_[pointerId] = -1;
    }

    recomputeMask();
    res.pressedMask = mask_;
    res.changedMask = static_cast<std::uint8_t>(prev ^ mask_);
    return res;
}

bool TouchControls::isPressed(VirtualButton btn) const {
    return (mask_ & (1u << static_cast<std::uint8_t>(btn))) != 0;
}

int TouchControls::toAndroidKeyCode(VirtualButton btn) {
    switch (btn) {
        case VirtualButton::Up: return kKeyUp;
        case VirtualButton::Down: return kKeyDown;
        case VirtualButton::Left: return kKeyLeft;
        case VirtualButton::Right: return kKeyRight;
        case VirtualButton::Action: return kKeyEnter;
        case VirtualButton::Pause: return kKeyEscape;
        default: return 0;
    }
}

} // namespace varmintz
