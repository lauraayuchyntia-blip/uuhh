#include "lingo_vm.h"
#include "generated/lingo_symbols.h"
#include "generated/varmintz_bytecode.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace varmintz {

namespace {
constexpr std::uint8_t kOpRet = 0x01;
constexpr std::uint8_t kOpPushZero = 0x03;
constexpr std::uint8_t kOpAdd = 0x04;
constexpr std::uint8_t kOpSub = 0x05;
constexpr std::uint8_t kOpMul = 0x06;
constexpr std::uint8_t kOpDiv = 0x07;
constexpr std::uint8_t kOpPushInt8 = 0x41;
constexpr std::uint8_t kOpPushInt16 = 0x81;
} // namespace

void LingoVm::init() {
    stack_.clear();
    stack_.reserve(128);
    globals_.clear();
    sprites_.assign(kMaxSprites, SpriteSlot{});

    stats_.symbolsLoaded = gen::kSymbolCount;
    stats_.handlersLoaded = gen::kHandlerCount;
    stats_.bytecodeBytes = gen::kBytecodeBlobSize;
    stats_.ticks = 0;
    stats_.instructionsExecuted = 0;

    // Seed diagnostic stage rectangles until full BITD/Score decoder is plugged in.
    sprites_[0] = {1, 0.0f, 0.0f, 640.0f, 480.0f, 18, 22, 28, 255, true};
    sprites_[1] = {2, 280.0f, 200.0f, 80.0f, 80.0f, 76, 175, 80, 255, true};
    sprites_[2] = {3, 40.0f, 40.0f, 560.0f, 12.0f, 45, 55, 72, 255, true};

    // Attempt static lookup for prepareMovie handler (if present in Lnam).
    for (std::uint16_t i = 0; i < gen::kSymbolCount; ++i) {
        if (std::strcmp(gen::kSymbolNames[i], "prepareMovie") == 0) {
            dispatchHandler(i);
            break;
        }
    }
}

void LingoVm::stepFrame(float dtSeconds) {
    if (!running_) return;
    ++stats_.ticks;

    // Simple native heartbeat motion verifying the GLES3 stage loop on device.
    float t = static_cast<float>(stats_.ticks) * std::max(dtSeconds, 0.008f);
    sprites_[1].x = 280.0f + std::sin(t * 2.0f) * 140.0f;
    sprites_[1].y = 200.0f + std::cos(t * 1.5f) * 80.0f;
}

void LingoVm::onPointerDown(float stageX, float stageY) {
    sprites_[1].x = std::clamp(stageX - sprites_[1].w * 0.5f, 0.0f, kStageWidth - sprites_[1].w);
    sprites_[1].y = std::clamp(stageY - sprites_[1].h * 0.5f, 0.0f, kStageHeight - sprites_[1].h);
}

void LingoVm::onPointerMove(float stageX, float stageY) {
    onPointerDown(stageX, stageY);
}

void LingoVm::onPointerUp(float /*stageX*/, float /*stageY*/) {}

void LingoVm::onKeyEvent(int /*keyCode*/, bool /*down*/) {}

bool LingoVm::dispatchHandler(std::uint16_t symbolId) {
    for (std::size_t i = 0; i < gen::kHandlerCount; ++i) {
        const auto& h = gen::kHandlers[i];
        if (h.nameId == symbolId && h.codeLength > 0 &&
            h.codeOffset + h.codeLength <= gen::kBytecodeBlobSize) {
            return executeBytecode(gen::kBytecodeBlob + h.codeOffset, h.codeLength);
        }
    }
    return false;
}

bool LingoVm::executeBytecode(const std::uint8_t* code, std::uint32_t len) {
    std::uint32_t ip = 0;
    std::uint32_t budget = 4096;

    auto popInt = [this]() -> std::int32_t {
        if (stack_.empty()) return 0;
        LingoValue v = stack_.back();
        stack_.pop_back();
        if (auto p = std::get_if<std::int32_t>(&v)) return *p;
        if (auto p = std::get_if<double>(&v)) return static_cast<std::int32_t>(*p);
        return 0;
    };

    while (ip < len && budget-- > 0) {
        std::uint8_t op = code[ip++];
        ++stats_.instructionsExecuted;
        switch (op) {
            case kOpRet:
                return true;
            case kOpPushZero:
                stack_.push_back(std::int32_t{0});
                break;
            case kOpPushInt8:
                if (ip < len) {
                    stack_.push_back(static_cast<std::int32_t>(static_cast<std::int8_t>(code[ip++])));
                }
                break;
            case kOpPushInt16:
                if (ip + 1 < len) {
                    std::int16_t val = static_cast<std::int16_t>((code[ip] << 8) | code[ip + 1]);
                    ip += 2;
                    stack_.push_back(static_cast<std::int32_t>(val));
                }
                break;
            case kOpAdd: {
                std::int32_t b = popInt();
                std::int32_t a = popInt();
                stack_.push_back(a + b);
                break;
            }
            case kOpSub: {
                std::int32_t b = popInt();
                std::int32_t a = popInt();
                stack_.push_back(a - b);
                break;
            }
            case kOpMul: {
                std::int32_t b = popInt();
                std::int32_t a = popInt();
                stack_.push_back(a * b);
                break;
            }
            case kOpDiv: {
                std::int32_t b = popInt();
                std::int32_t a = popInt();
                stack_.push_back(b != 0 ? (a / b) : 0);
                break;
            }
            default:
                // Skip operand bytes according to Director Lingo encoding width.
                if (op >= 0xC0) ip += 4;
                else if (op >= 0x80) ip += 2;
                else if (op >= 0x40) ip += 1;
                break;
        }
    }
    return true;
}

} // namespace varmintz
