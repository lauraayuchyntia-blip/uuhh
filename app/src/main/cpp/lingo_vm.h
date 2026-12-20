#pragma once
#include "lingo_value.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace varmintz {

struct SpriteSlot {
    int memberId = 0;
    float x = 0.0f;
    float y = 0.0f;
    float w = 32.0f;
    float h = 32.0f;
    std::uint8_t r = 255;
    std::uint8_t g = 255;
    std::uint8_t b = 255;
    std::uint8_t a = 255;
    bool visible = false;
};

struct VmStats {
    std::size_t symbolsLoaded = 0;
    std::size_t handlersLoaded = 0;
    std::size_t bytecodeBytes = 0;
    std::uint64_t ticks = 0;
    std::uint64_t instructionsExecuted = 0;
};

class LingoVm {
public:
    static constexpr int kStageWidth = 640;
    static constexpr int kStageHeight = 480;
    static constexpr int kMaxSprites = 64;

    void init();
    void stepFrame(float dtSeconds);
    void onPointerDown(float stageX, float stageY);
    void onPointerMove(float stageX, float stageY);
    void onPointerUp(float stageX, float stageY);
    void onKeyEvent(int keyCode, bool down);

    const std::vector<SpriteSlot>& sprites() const { return sprites_; }
    const VmStats& stats() const { return stats_; }
    bool isRunning() const { return running_; }

private:
    std::vector<LingoValue> stack_;
    std::unordered_map<std::uint16_t, LingoValue> globals_;
    std::vector<SpriteSlot> sprites_;
    VmStats stats_;
    bool running_ = true;

    bool dispatchHandler(std::uint16_t symbolId);
    bool executeBytecode(const std::uint8_t* code, std::uint32_t len);
};

} // namespace varmintz
