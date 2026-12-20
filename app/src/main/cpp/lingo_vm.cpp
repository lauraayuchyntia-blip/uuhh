#include "lingo_vm.h"
#include "generated/lingo_symbols.h"
#include "generated/varmintz_bytecode.h"
#include "generated/score_timeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>

namespace varmintz {

namespace {
constexpr std::uint8_t kOpRet = 0x01;
constexpr std::uint8_t kOpPushZero = 0x03;
constexpr std::uint8_t kOpMul = 0x04;
constexpr std::uint8_t kOpAdd = 0x05;
constexpr std::uint8_t kOpSub = 0x06;
constexpr std::uint8_t kOpDiv = 0x07;
constexpr std::uint8_t kOpMod = 0x08;
constexpr std::uint8_t kOpInv = 0x09;
constexpr std::uint8_t kOpJoinStr = 0x0a;
constexpr std::uint8_t kOpJoinPadStr = 0x0b;
constexpr std::uint8_t kOpLt = 0x0c;
constexpr std::uint8_t kOpLtEq = 0x0d;
constexpr std::uint8_t kOpNtEq = 0x0e;
constexpr std::uint8_t kOpEq = 0x0f;
constexpr std::uint8_t kOpGt = 0x10;
constexpr std::uint8_t kOpGtEq = 0x11;
constexpr std::uint8_t kOpAnd = 0x12;
constexpr std::uint8_t kOpOr = 0x13;
constexpr std::uint8_t kOpNot = 0x14;
constexpr std::uint8_t kOpContainsStr = 0x15;
constexpr std::uint8_t kOpContains0Str = 0x17;
constexpr std::uint8_t kOpOntoSpr = 0x19;
constexpr std::uint8_t kOpNewList = 0x1e;
constexpr std::uint8_t kOpNewPropList = 0x1f;

constexpr std::uint8_t kOpPushInt8 = 0x41;
constexpr std::uint8_t kOpPushArgListNoRet = 0x42;
constexpr std::uint8_t kOpPushArgList = 0x43;
constexpr std::uint8_t kOpPushCons = 0x44;
constexpr std::uint8_t kOpPushSymb = 0x45;
constexpr std::uint8_t kOpGetGlobal = 0x49;
constexpr std::uint8_t kOpGetProp = 0x4a;
constexpr std::uint8_t kOpGetParam = 0x4b;
constexpr std::uint8_t kOpGetLocal = 0x4c;
constexpr std::uint8_t kOpSetGlobal = 0x4f;
constexpr std::uint8_t kOpSetProp = 0x50;
constexpr std::uint8_t kOpSetParam = 0x51;
constexpr std::uint8_t kOpSetLocal = 0x52;
constexpr std::uint8_t kOpJmp = 0x54;
constexpr std::uint8_t kOpLocalCall = 0x56;
constexpr std::uint8_t kOpExtCall = 0x57;
constexpr std::uint8_t kOpGetMovieInfo = 0x59;
constexpr std::uint8_t kOpPut = 0x5a;
constexpr std::uint8_t kOpGet = 0x5c;
constexpr std::uint8_t kOpSet = 0x5d;
constexpr std::uint8_t kOpGetMovieProp = 0x5f;
constexpr std::uint8_t kOpSetMovieProp = 0x60;
constexpr std::uint8_t kOpGetObjProp = 0x61;
constexpr std::uint8_t kOpSetObjProp = 0x62;
constexpr std::uint8_t kOpGetChunk = 0x64;
constexpr std::uint8_t kOpPeek = 0x65;
constexpr std::uint8_t kOpPop = 0x66;
constexpr std::uint8_t kOpObjCall = 0x67;
constexpr std::uint8_t kOpGetChainedProp = 0x70;

constexpr std::uint8_t kOpPushInt16 = 0x85;
constexpr std::uint8_t kOpGetGlobal2 = 0x89;
constexpr std::uint8_t kOpGetProp2 = 0x8a;
constexpr std::uint8_t kOpSetGlobal2 = 0x8f;
constexpr std::uint8_t kOpSetProp2 = 0x90;
constexpr std::uint8_t kOpJmp2 = 0x93;
constexpr std::uint8_t kOpEndRepeat = 0x94;
constexpr std::uint8_t kOpJmpIfZ = 0x95;
constexpr std::uint8_t kOpExtCall2 = 0x97;
constexpr std::uint8_t kOpGetMovieProp2 = 0x9f;
constexpr std::uint8_t kOpSetMovieProp2 = 0xa0;
constexpr std::uint8_t kOpGetObjProp2 = 0xa1;
constexpr std::uint8_t kOpSetObjProp2 = 0xa2;
constexpr std::uint8_t kOpSwap = 0xa6;
constexpr std::uint8_t kOpObjCall2 = 0xa7;
constexpr std::uint8_t kOpPushFloat32 = 0xae;

constexpr std::uint8_t kOpPushCons4 = 0xef;
constexpr std::uint8_t kOpPushInt32 = 0xf1;
} // namespace

void LingoVm::init() {
    stack_.clear();
    stack_.reserve(256);
    globals_.clear();
    properties_.clear();
    sprites_.assign(kMaxSprites, SpriteSlot{});

    stats_.symbolsLoaded = gen::kSymbolCount;
    stats_.handlersLoaded = gen::kHandlerCount;
    stats_.literalsLoaded = gen::kLiteralCount;
    stats_.bytecodeBytes = gen::kBytecodeBlobSize;
    stats_.currentFrame = 8;
    stats_.ticks = 0;
    stats_.instructionsExecuted = 0;
    stats_.unhandledOpcodes = 0;

    // Seed background stage + VWSC initial channels mapped to extracted sprites.
    sprites_[0] = {0, 0.0f, 0.0f, 640.0f, 480.0f, 18, 22, 28, 255, 0, true};
    for (std::size_t i = 0; i < gen::kScoreKeyCount; ++i) {
        const auto& ch = gen::kScoreKeys[i];
        if (ch.channel < kMaxSprites) {
            sprites_[ch.channel] = {
                ch.castId,
                static_cast<float>(ch.posX),
                static_cast<float>(ch.posY),
                64.0f, 64.0f,
                255, 255, 255, 255,
                ch.ink,
                true
            };
        }
    }

    dispatchNamed("prepareMovie");
}

void LingoVm::goToFrame(std::uint32_t frame) {
    stats_.currentFrame = frame;
    dispatchNamed("exitFrame");
    dispatchNamed("enterFrame");
}

bool LingoVm::goToLabel(const char* label) {
    if (!label) return false;
    for (std::size_t i = 0; i < gen::kScoreLabelCount; ++i) {
        if (std::strcmp(gen::kScoreLabels[i].name, label) == 0) {
            goToFrame(gen::kScoreLabels[i].frame);
            return true;
        }
    }
    return false;
}

const char* LingoVm::currentFrameLabel() const {
    const char* best = "";
    for (std::size_t i = 0; i < gen::kScoreLabelCount; ++i) {
        if (gen::kScoreLabels[i].frame <= stats_.currentFrame) {
            best = gen::kScoreLabels[i].name;
        }
    }
    return best;
}

void LingoVm::stepFrame(float dtSeconds) {
    if (!running_ || paused_) return;
    ++stats_.ticks;
    float dt = std::clamp(dtSeconds, 0.004f, 0.05f);
    float speed = 190.0f * dt;
    if (keyLeft_)  sprites_[1].x -= speed;
    if (keyRight_) sprites_[1].x += speed;
    if (keyUp_)    sprites_[1].y -= speed;
    if (keyDown_)  sprites_[1].y += speed;
    sprites_[1].x = std::clamp(sprites_[1].x, 0.0f, kStageWidth - sprites_[1].w);
    sprites_[1].y = std::clamp(sprites_[1].y, 0.0f, kStageHeight - sprites_[1].h);

    if ((stats_.ticks % 4u) == 0u) {
        dispatchNamed("enterFrame");
    }
}

void LingoVm::onPointerDown(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
    sprites_[1].x = std::clamp(mouseX_ - sprites_[1].w * 0.5f, 0.0f, kStageWidth - sprites_[1].w);
    sprites_[1].y = std::clamp(mouseY_ - sprites_[1].h * 0.5f, 0.0f, kStageHeight - sprites_[1].h);
}

void LingoVm::onPointerMove(float stageX, float stageY) {
    onPointerDown(stageX, stageY);
}

void LingoVm::onPointerUp(float /*stageX*/, float /*stageY*/) {}

void LingoVm::onKeyEvent(int keyCode, bool down) {
    switch (keyCode) {
        case 19: keyUp_ = down; break;
        case 20: keyDown_ = down; break;
        case 21: keyLeft_ = down; break;
        case 22: keyRight_ = down; break;
        case 66:
            if (down && stats_.currentFrame == 8) goToLabel("Game");
            break;
        case 111:
            if (down) paused_ = !paused_;
            break;
        default: break;
    }
}

LingoValue LingoVm::pop() {
    if (stack_.empty()) return LingoVoid{};
    LingoValue v = std::move(stack_.back());
    stack_.pop_back();
    return v;
}

void LingoVm::push(LingoValue v) {
    if (stack_.size() < 2048) {
        stack_.push_back(std::move(v));
    }
}

std::string LingoVm::toString(const LingoValue& v) const {
    if (auto p = std::get_if<std::string>(&v)) return *p;
    if (auto p = std::get_if<std::int32_t>(&v)) return std::to_string(*p);
    if (auto p = std::get_if<double>(&v)) {
        std::ostringstream oss;
        oss << *p;
        return oss.str();
    }
    if (auto p = std::get_if<LingoSymbol>(&v)) return std::string("#") + gen::symbolName(p->id);
    if (std::holds_alternative<LingoVoid>(v)) return "";
    return "<obj>";
}

bool LingoVm::dispatchNamed(const char* name) {
    for (std::uint16_t i = 0; i < gen::kSymbolCount; ++i) {
        if (std::strcmp(gen::kSymbolNames[i], name) == 0) {
            return dispatchHandler(i);
        }
    }
    return false;
}

LingoValue LingoVm::readLiteral(std::uint16_t scriptChunkId, std::uint32_t litIdx) const {
    for (std::size_t i = 0; i < gen::kScriptLitRangeCount; ++i) {
        const auto& r = gen::kScriptLitRanges[i];
        if (r.scriptChunkId == scriptChunkId) {
            if (litIdx < r.count && r.start + litIdx < gen::kLiteralCount) {
                const auto& lit = gen::kLiterals[r.start + litIdx];
                if (lit.type == 1 && lit.strVal) return std::string(lit.strVal);
                if (lit.type == 9) return lit.floatVal;
                return lit.intVal;
            }
            break;
        }
    }
    return LingoVoid{};
}

LingoValue LingoVm::callBuiltin(std::uint16_t symbolId, const std::vector<LingoValue>& args) {
    const char* name = gen::symbolName(symbolId);
    if (std::strcmp(name, "count") == 0 && !args.empty()) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p)
            return static_cast<std::int32_t>((*p)->items.size());
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p)
            return static_cast<std::int32_t>((*p)->entries.size());
        return std::int32_t{0};
    }
    if (std::strcmp(name, "getAt") == 0 && args.size() >= 2) {
        int idx = lingoToInt(args[1]) - 1;
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < (*p)->items.size()) return (*p)->items[idx];
        }
        return LingoVoid{};
    }
    if (std::strcmp(name, "sprite") == 0 && !args.empty()) {
        return LingoSpriteRef{lingoToInt(args[0])};
    }
    if (std::strcmp(name, "member") == 0 && !args.empty()) {
        return LingoMemberRef{lingoToInt(args[0])};
    }
    if (std::strcmp(name, "sound") == 0 || std::strcmp(name, "puppetSound") == 0 || std::strcmp(name, "play") == 0) {
        std::uint16_t idx = (!args.empty()) ? static_cast<std::uint16_t>(std::max(0, lingoToInt(args[0]))) : 0;
        if (soundCb_) soundCb_(idx);
        return std::int32_t{1};
    }
    if (std::strcmp(name, "go") == 0 && !args.empty()) {
        if (auto s = std::get_if<std::string>(&args[0])) goToLabel(s->c_str());
        else goToFrame(static_cast<std::uint32_t>(std::max(1, lingoToInt(args[0]))));
        return std::int32_t{1};
    }
    if (std::strcmp(name, "updateStage") == 0) {
        return std::int32_t{1};
    }
    if (std::strcmp(name, "point") == 0 && args.size() >= 2)
        return LingoPoint{lingoToInt(args[0]), lingoToInt(args[1])};
    if (std::strcmp(name, "rect") == 0 && args.size() >= 4)
        return LingoRect{lingoToInt(args[0]), lingoToInt(args[1]), lingoToInt(args[2]), lingoToInt(args[3])};
    if (std::strcmp(name, "abs") == 0 && !args.empty()) return std::abs(lingoToInt(args[0]));
    if (std::strcmp(name, "integer") == 0 && !args.empty()) return lingoToInt(args[0]);
    if (std::strcmp(name, "float") == 0 && !args.empty()) return lingoToDouble(args[0]);
    if (std::strcmp(name, "string") == 0 && !args.empty()) return toString(args[0]);
    if (std::strcmp(name, "voidP") == 0 && !args.empty())
        return std::int32_t{std::holds_alternative<LingoVoid>(args[0]) ? 1 : 0};
    if (std::strcmp(name, "length") == 0 && !args.empty())
        return static_cast<std::int32_t>(toString(args[0]).size());
    if (std::strcmp(name, "list") == 0) {
        auto lst = std::make_shared<LingoList>();
        lst->items = args;
        return lst;
    }
    // ValidateKeyXtra.x32 is never executed or bypassed.
    return LingoVoid{};
}

bool LingoVm::dispatchHandler(std::uint16_t symbolId, const std::vector<LingoValue>& args) {
    for (std::size_t i = 0; i < gen::kHandlerCount; ++i) {
        const auto& h = gen::kHandlers[i];
        if (h.nameId == symbolId && h.codeLength > 0 &&
            h.codeOffset + h.codeLength <= gen::kBytecodeBlobSize) {
            std::vector<LingoValue> locals(32, LingoVoid{});
            return executeBytecode(h.scriptChunkId, gen::kBytecodeBlob + h.codeOffset,
                                   h.codeLength, locals, args);
        }
    }
    return false;
}

bool LingoVm::executeBytecode(std::uint16_t scriptChunkId,
                              const std::uint8_t* code,
                              std::uint32_t len,
                              std::vector<LingoValue>& locals,
                              const std::vector<LingoValue>& args) {
    std::uint32_t ip = 0;
    std::uint32_t budget = 8192;

    auto readU8 = [&]() -> std::uint8_t { return (ip < len) ? code[ip++] : 0; };
    auto readU16 = [&]() -> std::uint16_t {
        std::uint8_t hi = readU8(), lo = readU8();
        return static_cast<std::uint16_t>((hi << 8) | lo);
    };
    auto readU32 = [&]() -> std::uint32_t {
        std::uint32_t a = readU8(), b = readU8(), c = readU8(), d = readU8();
        return (a << 24) | (b << 16) | (c << 8) | d;
    };
    auto popArgs = [&]() -> std::vector<LingoValue> {
        LingoValue top = pop();
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&top); p && *p) return (*p)->items;
        return {};
    };

    while (ip < len && budget-- > 0) {
        std::uint32_t opStart = ip;
        std::uint8_t op = code[ip++];
        ++stats_.instructionsExecuted;

        switch (op) {
            case kOpRet: return true;
            case kOpPushZero: push(std::int32_t{0}); break;
            case kOpMul: {
                LingoValue b = pop(), a = pop();
                if (std::holds_alternative<double>(a) || std::holds_alternative<double>(b))
                    push(lingoToDouble(a) * lingoToDouble(b));
                else push(lingoToInt(a) * lingoToInt(b));
                break;
            }
            case kOpAdd: {
                LingoValue b = pop(), a = pop();
                if (std::holds_alternative<double>(a) || std::holds_alternative<double>(b))
                    push(lingoToDouble(a) + lingoToDouble(b));
                else push(lingoToInt(a) + lingoToInt(b));
                break;
            }
            case kOpSub: {
                LingoValue b = pop(), a = pop();
                if (std::holds_alternative<double>(a) || std::holds_alternative<double>(b))
                    push(lingoToDouble(a) - lingoToDouble(b));
                else push(lingoToInt(a) - lingoToInt(b));
                break;
            }
            case kOpDiv: {
                LingoValue b = pop(), a = pop();
                if (std::holds_alternative<double>(a) || std::holds_alternative<double>(b)) {
                    double dv = lingoToDouble(b);
                    push(dv != 0.0 ? (lingoToDouble(a) / dv) : 0.0);
                } else {
                    std::int32_t iv = lingoToInt(b);
                    push(iv != 0 ? (lingoToInt(a) / iv) : 0);
                }
                break;
            }
            case kOpMod: { std::int32_t b = lingoToInt(pop()), a = lingoToInt(pop()); push(b != 0 ? (a % b) : 0); break; }
            case kOpInv: {
                LingoValue a = pop();
                if (std::holds_alternative<double>(a)) push(-lingoToDouble(a));
                else push(-lingoToInt(a));
                break;
            }
            case kOpJoinStr: { std::string b = toString(pop()), a = toString(pop()); push(a + b); break; }
            case kOpJoinPadStr: { std::string b = toString(pop()), a = toString(pop()); push(a + " " + b); break; }
            case kOpLt: { LingoValue b = pop(), a = pop(); push(std::int32_t{lingoToDouble(a) < lingoToDouble(b)}); break; }
            case kOpLtEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{lingoToDouble(a) <= lingoToDouble(b)}); break; }
            case kOpNtEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{toString(a) != toString(b)}); break; }
            case kOpEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{toString(a) == toString(b)}); break; }
            case kOpGt: { LingoValue b = pop(), a = pop(); push(std::int32_t{lingoToDouble(a) > lingoToDouble(b)}); break; }
            case kOpGtEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{lingoToDouble(a) >= lingoToDouble(b)}); break; }
            case kOpAnd: { bool b = lingoTruthy(pop()), a = lingoTruthy(pop()); push(std::int32_t{a && b}); break; }
            case kOpOr: { bool b = lingoTruthy(pop()), a = lingoTruthy(pop()); push(std::int32_t{a || b}); break; }
            case kOpNot: push(std::int32_t{!lingoTruthy(pop())}); break;
            case kOpContainsStr:
            case kOpContains0Str: {
                std::string sub = toString(pop()), s = toString(pop());
                push(std::int32_t{s.find(sub) != std::string::npos});
                break;
            }
            case kOpOntoSpr: (void)pop(); (void)pop(); push(std::int32_t{0}); break;
            case kOpNewList: {
                auto src = popArgs();
                auto lst = std::make_shared<LingoList>();
                lst->items = std::move(src);
                push(lst);
                break;
            }
            case kOpNewPropList: {
                auto src = popArgs();
                auto pl = std::make_shared<LingoPropList>();
                for (std::size_t i = 0; i + 1 < src.size(); i += 2) pl->entries.emplace_back(src[i], src[i + 1]);
                push(pl);
                break;
            }
            case kOpPushInt8: push(static_cast<std::int32_t>(static_cast<std::int8_t>(readU8()))); break;
            case kOpPushInt16: push(static_cast<std::int32_t>(static_cast<std::int16_t>(readU16()))); break;
            case kOpPushInt32: push(static_cast<std::int32_t>(readU32())); break;
            case kOpPushFloat32: push(readLiteral(scriptChunkId, readU16())); break;
            case kOpPushArgList:
            case kOpPushArgListNoRet: {
                std::uint8_t count = readU8();
                auto lst = std::make_shared<LingoList>();
                lst->items.resize(count);
                for (int i = static_cast<int>(count) - 1; i >= 0; --i) lst->items[i] = pop();
                push(lst);
                break;
            }
            case kOpPushCons: push(readLiteral(scriptChunkId, readU8())); break;
            case kOpPushCons4: push(readLiteral(scriptChunkId, readU32())); break;
            case kOpPushSymb: push(LingoSymbol{readU8()}); break;
            case kOpGetGlobal: { std::uint16_t id = readU8(); push(globals_.count(id) ? globals_[id] : LingoValue{LingoVoid{}}); break; }
            case kOpGetGlobal2: { std::uint16_t id = readU16(); push(globals_.count(id) ? globals_[id] : LingoValue{LingoVoid{}}); break; }
            case kOpSetGlobal: { std::uint16_t id = readU8(); globals_[id] = pop(); break; }
            case kOpSetGlobal2: { std::uint16_t id = readU16(); globals_[id] = pop(); break; }
            case kOpGetProp: { std::uint16_t id = readU8(); push(properties_.count(id) ? properties_[id] : LingoValue{LingoVoid{}}); break; }
            case kOpGetProp2: { std::uint16_t id = readU16(); push(properties_.count(id) ? properties_[id] : LingoValue{LingoVoid{}}); break; }
            case kOpSetProp: { std::uint16_t id = readU8(); properties_[id] = pop(); break; }
            case kOpSetProp2: { std::uint16_t id = readU16(); properties_[id] = pop(); break; }
            case kOpGetLocal: { std::uint8_t idx = readU8(); push(idx < locals.size() ? locals[idx] : LingoValue{LingoVoid{}}); break; }
            case kOpSetLocal: { std::uint8_t idx = readU8(); if (idx < locals.size()) locals[idx] = pop(); else (void)pop(); break; }
            case kOpGetParam: { std::uint8_t idx = readU8(); push(idx < args.size() ? args[idx] : LingoValue{LingoVoid{}}); break; }
            case kOpSetParam: (void)readU8(); (void)pop(); break;
            case kOpJmp: { std::uint8_t off = readU8(); ip = std::min(len, opStart + off); break; }
            case kOpJmp2: { std::uint16_t off = readU16(); ip = std::min(len, opStart + off); break; }
            case kOpEndRepeat: { std::uint16_t back = readU16(); ip = (opStart >= back) ? (opStart - back) : 0; break; }
            case kOpJmpIfZ: { std::uint16_t off = readU16(); if (!lingoTruthy(pop())) ip = std::min(len, opStart + off); break; }
            case kOpLocalCall:
            case kOpExtCall: { std::uint16_t sym = readU8(); push(callBuiltin(sym, popArgs())); break; }
            case kOpExtCall2: { std::uint16_t sym = readU16(); push(callBuiltin(sym, popArgs())); break; }
            case kOpObjCall: { std::uint16_t sym = readU8(); push(callBuiltin(sym, popArgs())); break; }
            case kOpObjCall2: { std::uint16_t sym = readU16(); push(callBuiltin(sym, popArgs())); break; }
            case kOpGetMovieInfo:
            case kOpGetMovieProp: {
                std::uint16_t sym = readU8();
                const char* n = gen::symbolName(sym);
                if (std::strcmp(n, "ticks") == 0) push(static_cast<std::int32_t>(stats_.ticks));
                else if (std::strcmp(n, "frame") == 0) push(static_cast<std::int32_t>(stats_.currentFrame));
                else if (std::strcmp(n, "frameLabel") == 0) push(std::string(currentFrameLabel()));
                else if (std::strcmp(n, "mouseH") == 0) push(static_cast<std::int32_t>(mouseX_));
                else if (std::strcmp(n, "mouseV") == 0) push(static_cast<std::int32_t>(mouseY_));
                else if (std::strcmp(n, "platform") == 0) push(std::string("Android"));
                else if (std::strcmp(n, "runMode") == 0) push(std::string("Projector"));
                else if (std::strcmp(n, "actorList") == 0) push(std::make_shared<LingoList>());
                else push(LingoVoid{});
                break;
            }
            case kOpGetMovieProp2: (void)readU16(); push(LingoVoid{}); break;
            case kOpSetMovieProp: (void)readU8(); (void)pop(); break;
            case kOpSetMovieProp2: (void)readU16(); (void)pop(); break;
            case kOpGetObjProp:
            case kOpGetChainedProp:
            case kOpGetObjProp2: {
                std::uint16_t sym = (op == kOpGetObjProp2) ? readU16() : readU8();
                const char* pn = gen::symbolName(sym);
                LingoValue obj = pop();
                if (auto sr = std::get_if<LingoSpriteRef>(&obj)) {
                    int ch = sr->channel;
                    if (ch >= 0 && ch < kMaxSprites) {
                        const auto& s = sprites_[ch];
                        if (std::strcmp(pn, "locH") == 0) { push(static_cast<std::int32_t>(s.x)); break; }
                        if (std::strcmp(pn, "locV") == 0) { push(static_cast<std::int32_t>(s.y)); break; }
                        if (std::strcmp(pn, "loc") == 0)  { push(LingoPoint{static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y)}); break; }
                        if (std::strcmp(pn, "width") == 0){ push(static_cast<std::int32_t>(s.w)); break; }
                        if (std::strcmp(pn, "height") == 0){ push(static_cast<std::int32_t>(s.h)); break; }
                        if (std::strcmp(pn, "visible") == 0){ push(std::int32_t{s.visible ? 1 : 0}); break; }
                        if (std::strcmp(pn, "ink") == 0)  { push(static_cast<std::int32_t>(s.ink)); break; }
                        if (std::strcmp(pn, "blend") == 0){ push(static_cast<std::int32_t>(s.a * 100 / 255)); break; }
                        if (std::strcmp(pn, "member") == 0){ push(LingoMemberRef{s.memberId}); break; }
                    }
                } else if (auto mr = std::get_if<LingoMemberRef>(&obj)) {
                    if (std::strcmp(pn, "number") == 0) { push(mr->memberId); break; }
                    if (std::strcmp(pn, "name") == 0)   { push(std::string("member_") + std::to_string(mr->memberId)); break; }
                }
                push(LingoVoid{});
                break;
            }
            case kOpSetObjProp:
            case kOpSetObjProp2: {
                std::uint16_t sym = (op == kOpSetObjProp2) ? readU16() : readU8();
                const char* pn = gen::symbolName(sym);
                LingoValue val = pop();
                LingoValue obj = pop();
                if (auto sr = std::get_if<LingoSpriteRef>(&obj)) {
                    int ch = sr->channel;
                    if (ch >= 0 && ch < kMaxSprites) {
                        auto& s = sprites_[ch];
                        if (std::strcmp(pn, "locH") == 0) s.x = static_cast<float>(lingoToDouble(val));
                        else if (std::strcmp(pn, "locV") == 0) s.y = static_cast<float>(lingoToDouble(val));
                        else if (std::strcmp(pn, "loc") == 0) {
                            if (auto pt = std::get_if<LingoPoint>(&val)) { s.x = static_cast<float>(pt->x); s.y = static_cast<float>(pt->y); }
                        } else if (std::strcmp(pn, "width") == 0) s.w = static_cast<float>(lingoToDouble(val));
                        else if (std::strcmp(pn, "height") == 0) s.h = static_cast<float>(lingoToDouble(val));
                        else if (std::strcmp(pn, "visible") == 0) s.visible = lingoTruthy(val);
                        else if (std::strcmp(pn, "ink") == 0) s.ink = static_cast<std::uint8_t>(lingoToInt(val));
                        else if (std::strcmp(pn, "blend") == 0) s.a = static_cast<std::uint8_t>(std::clamp(lingoToInt(val), 0, 100) * 255 / 100);
                        else if (std::strcmp(pn, "member") == 0) s.memberId = lingoToInt(val);
                    }
                }
                break;
            }
            case kOpGetChunk: (void)readU8(); (void)pop(); push(std::string("")); break;
            case kOpGet: (void)readU8(); push(LingoVoid{}); break;
            case kOpSet: (void)readU8(); (void)pop(); break;
            case kOpPut: (void)readU8(); (void)pop(); break;
            case kOpPeek: { std::uint8_t idx = readU8(); if (idx < stack_.size()) push(stack_[stack_.size() - 1 - idx]); break; }
            case kOpPop: { std::uint8_t n = readU8(); for (std::uint8_t i = 0; i < n; ++i) (void)pop(); break; }
            case kOpSwap: {
                (void)readU16();
                if (stack_.size() >= 2) std::swap(stack_[stack_.size() - 1], stack_[stack_.size() - 2]);
                break;
            }
            default:
                ++stats_.unhandledOpcodes;
                if (op >= 0xC0) ip += 4;
                else if (op >= 0x80) ip += 2;
                else if (op >= 0x40) ip += 1;
                break;
        }
    }
    return true;
}

} // namespace varmintz
