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
    bool puppet = false;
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
    static constexpr int kMaxSprites = 1008;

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
    void setMemberText(int memberId, const std::string& text) { memberTexts_[memberId] = text; }
    void goToFrame(std::uint32_t frame);
    void applyScoreFrame(std::uint32_t frame);
    bool goToLabel(const char* label);
    bool dispatchNamed(const char* name);
    std::size_t dispatchAllNamed(const char* name);

    const std::vector<SpriteSlot>& sprites() const { return sprites_; }
    const VmStats& stats() const { return stats_; }
    const std::unordered_map<std::uint16_t, LingoValue>& globals() const { return globals_; }
    const char* currentFrameLabel() const;
    bool isRunning() const { return running_; }
    bool isPaused() const { return paused_; }
    const std::string& flashLabel(int channel) const;
    std::string flashVar(const char* key) const;

    // Ahead-of-time (AOT) compiled handler runtime hooks called by generated/varmintz_aot.cpp
    void aotPushZero();
    void aotPushInt(std::int32_t v);
    void aotPushLit(std::uint16_t scriptChunkId, std::uint32_t litIdx);
    void aotPushSymb(std::uint16_t symId);
    void aotPushArgList(std::uint8_t count, bool noRet);
    void aotBinOp(std::uint8_t op);
    void aotInv();
    void aotJoinStr(bool pad);
    void aotCmp(std::uint8_t op);
    void aotLogic(std::uint8_t op);
    void aotNot();
    void aotContainsStr();
    void aotOntoSpr();
    void aotNewList();
    void aotNewPropList();
    void aotGetGlobal(std::uint16_t id);
    void aotSetGlobal(std::uint16_t id);
    void aotGetProp(std::uint16_t id, LingoObject* selfObj);
    void aotSetProp(std::uint16_t id, LingoObject* selfObj);
    void aotGetParam(const std::vector<LingoValue>& args, std::uint32_t idx);
    void aotGetLocal(const std::vector<LingoValue>& locals, std::uint32_t idx);
    void aotSetLocal(std::vector<LingoValue>& locals, std::uint32_t idx);
    bool aotPopTruthy();
    void aotLocalCall(std::uint16_t scriptChunkId, std::uint32_t localIdx, LingoObject* selfObj);
    bool aotCall(std::uint16_t symId, bool isObj, std::uint16_t currentScript, LingoObject* selfObj, LingoValue* outRet);
    void aotGetMovieProp(std::uint16_t symId);
    void aotSetMovieProp(std::uint16_t symId);
    void aotGetObjProp(std::uint16_t symId);
    void aotSetObjProp(std::uint16_t symId);
    void aotGetChunk();
    void aotPeek(std::uint32_t idx);
    void aotPop(std::uint32_t count);
    void aotSwap();
    void aotUnhandled(std::uint8_t op);

private:
    std::vector<LingoValue> stack_;
    std::unordered_map<std::uint16_t, LingoValue> globals_;
    std::unordered_map<std::uint16_t, LingoValue> properties_;
    std::unordered_map<std::string, std::string> prefs_;
    std::unordered_map<std::string, LingoValue> flashVars_;
    std::unordered_map<int, std::string> flashLabels_;
    int flashTellTarget_ = 1;
    std::unordered_map<int, std::string> memberTexts_;
    std::unordered_map<std::uint16_t, std::shared_ptr<LingoObject>> scriptInstances_;
    std::shared_ptr<LingoList> actorList_;
    std::vector<SpriteSlot> sprites_;
    VmStats stats_;
    SoundCallback soundCb_;
    TraceCallback traceCb_;
    std::string itemDelimiter_ = ",";
    std::uint32_t randomSeed_ = 12345u;
    std::uint32_t elapsedMs_ = 0u;
    std::uint64_t timerStartTicks_ = 0u;
    std::int32_t puppetTempo_ = 30;
    int callDepth_ = 0;
    int currentSpriteNum_ = 0;
    int lastKeyCode_ = 0;
    int lastClickOn_ = 0;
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
    int hitTestSprite(float stageX, float stageY) const;
    bool dispatchHandler(std::uint16_t symbolId,
                         const std::vector<LingoValue>& args = {},
                         std::uint16_t preferScript = 0,
                         LingoObject* selfObj = nullptr,
                         LingoValue* outRet = nullptr);
    bool dispatchLocalAot(std::uint16_t scriptChunkId,
                          std::uint32_t localIdx,
                          const std::vector<LingoValue>& args,
                          LingoObject* selfObj,
                          LingoValue* outRet);
    bool isBuiltinName(const char* name) const;
    LingoValue callBuiltin(std::uint16_t symbolId,
                           const std::vector<LingoValue>& args,
                           bool isObjCall,
                           std::uint16_t currentScript,
                           bool* handled = nullptr);
    LingoValue readLiteral(std::uint16_t scriptChunkId, std::uint32_t litIdx) const;
};

} // namespace varmintz
