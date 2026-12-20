#pragma once
#include "lingo_value.h"
#include <cstdint>
#include <functional>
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
    std::uint8_t ink = 36;
    std::int32_t locZ = 0;
    std::int32_t foreColor = 0;
    bool flipH = false;
    bool visible = false;
    std::string name;
};

struct VmStats {
    std::size_t symbolsLoaded = 0;
    std::size_t handlersLoaded = 0;
    std::size_t literalsLoaded = 0;
    std::size_t bytecodeBytes = 0;
    std::uint32_t currentFrame = 8;
    std::uint64_t ticks = 0;
    std::uint64_t instructionsExecuted = 0;
    std::uint64_t unhandledOpcodes = 0;
    std::uint64_t handlersDispatched = 0;
    std::uint64_t unresolvedCalls = 0;
};

class LingoVm {
public:
    static constexpr int kStageWidth = 640;
    static constexpr int kStageHeight = 480;
    static constexpr int kMaxSprites = 64;

    using SoundCallback = std::function<void(std::uint16_t soundIndex)>;
    using TraceCallback = std::function<void(const std::string& line)>;

    void init();
    void stepFrame(float dtSeconds);
    void onPointerDown(float stageX, float stageY);
    void onPointerMove(float stageX, float stageY);
    void onPointerUp(float stageX, float stageY);
    void onKeyEvent(int keyCode, bool down);

    void setSoundCallback(SoundCallback cb) { soundCb_ = std::move(cb); }
    void setTraceCallback(TraceCallback cb) { traceCb_ = std::move(cb); }
    void goToFrame(std::uint32_t frame);
    bool goToLabel(const char* label);
    bool dispatchNamed(const char* name);

    const std::vector<SpriteSlot>& sprites() const { return sprites_; }
    const VmStats& stats() const { return stats_; }
    const std::unordered_map<std::uint16_t, LingoValue>& globals() const { return globals_; }
    const char* currentFrameLabel() const;
    bool isRunning() const { return running_; }
    bool isPaused() const { return paused_; }

private:
    std::vector<LingoValue> stack_;
    std::unordered_map<std::uint16_t, LingoValue> globals_;
    std::unordered_map<std::uint16_t, LingoValue> properties_;
    std::unordered_map<std::string, std::string> prefs_;
    std::unordered_map<std::string, LingoValue> flashVars_;
    std::shared_ptr<LingoList> actorList_;
    std::vector<SpriteSlot> sprites_;
    VmStats stats_;
    SoundCallback soundCb_;
    TraceCallback traceCb_;
    std::string itemDelimiter_ = ",";
    std::uint32_t randomSeed_ = 12345u;
    std::uint32_t elapsedMs_ = 0u;
    int callDepth_ = 0;
    bool running_ = true;
    bool paused_ = false;
    bool keyUp_ = false;
    bool keyDown_ = false;
    bool keyLeft_ = false;
    bool keyRight_ = false;
    float mouseX_ = 320.0f;
    float mouseY_ = 240.0f;

    LingoValue pop();
    void push(LingoValue v);
    std::string toString(const LingoValue& v) const;
    std::string keyString(const LingoValue& v) const;
    bool valuesEqual(const LingoValue& a, const LingoValue& b) const;
    std::uint16_t findSymbolId(const char* name) const;
    bool dispatchHandler(std::uint16_t symbolId,
                         const std::vector<LingoValue>& args = {},
                         std::uint16_t preferScript = 0,
                         LingoObject* selfObj = nullptr,
                         LingoValue* outRet = nullptr);
    bool isBuiltinName(const char* name) const;
    LingoValue callBuiltin(std::uint16_t symbolId,
                           const std::vector<LingoValue>& args,
                           bool isObjCall,
                           std::uint16_t currentScript,
                           bool* handled = nullptr);
    LingoValue readLiteral(std::uint16_t scriptChunkId, std::uint32_t litIdx) const;
    bool executeBytecode(std::uint16_t scriptChunkId,
                         const std::uint8_t* code,
                         std::uint32_t len,
                         std::vector<LingoValue>& locals,
                         const std::vector<LingoValue>& args,
                         LingoObject* selfObj,
                         LingoValue* outRet);
};

} // namespace varmintz
