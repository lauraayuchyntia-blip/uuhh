#include "lingo_vm.h"
#include "generated/lingo_symbols.h"
#include "generated/varmintz_bytecode.h"
#include "generated/score_timeline.h"

#include <algorithm>
#include <cctype>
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

bool eqIC(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
            return false;
        ++a; ++b;
    }
    return *a == *b;
}

std::string toLowerCopy(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
} // namespace

void LingoVm::init() {
    stack_.clear();
    stack_.reserve(512);
    globals_.clear();
    properties_.clear();
    prefs_.clear();
    flashVars_.clear();
    actorList_ = std::make_shared<LingoList>();
    sprites_.assign(kMaxSprites, SpriteSlot{});
    elapsedMs_ = 0u;
    callDepth_ = 0;

    stats_.symbolsLoaded = gen::kSymbolCount;
    stats_.handlersLoaded = gen::kHandlerCount;
    stats_.literalsLoaded = gen::kLiteralCount;
    stats_.bytecodeBytes = gen::kBytecodeBlobSize;
    stats_.currentFrame = 8;
    stats_.ticks = 0;
    stats_.instructionsExecuted = 0;
    stats_.unhandledOpcodes = 0;
    stats_.handlersDispatched = 0;
    stats_.unresolvedCalls = 0;

    // Seed background stage + VWSC initial channels mapped to extracted sprites.
    sprites_[0] = {0, 0.0f, 0.0f, 640.0f, 480.0f, 18, 22, 28, 255, 0, -100, 0, false, true, "stage"};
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
                static_cast<std::int32_t>(ch.channel),
                0,
                false,
                true,
                "score_" + std::to_string(ch.channel)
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
        if (eqIC(gen::kScoreLabels[i].name, label)) {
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
    elapsedMs_ += static_cast<std::uint32_t>(dt * 1000.0f);

    float speed = 190.0f * dt;
    if (keyLeft_)  sprites_[1].x -= speed;
    if (keyRight_) sprites_[1].x += speed;
    if (keyUp_)    sprites_[1].y -= speed;
    if (keyDown_)  sprites_[1].y += speed;
    sprites_[1].x = std::clamp(sprites_[1].x, 0.0f, kStageWidth - sprites_[1].w);
    sprites_[1].y = std::clamp(sprites_[1].y, 0.0f, kStageHeight - sprites_[1].h);

    // Execute stepFrame on active actors in actorList.
    if (actorList_ && !actorList_->items.empty()) {
        std::uint16_t stepSym = findSymbolId("stepFrame");
        auto snapshot = actorList_->items;
        for (const auto& item : snapshot) {
            if (auto obj = std::get_if<std::shared_ptr<LingoObject>>(&item); obj && *obj) {
                dispatchHandler(stepSym, {item}, (*obj)->scriptChunkId, obj->get(), nullptr);
            }
        }
    }

    if ((stats_.ticks % 4u) == 0u) {
        dispatchNamed("exitFrame");
    }
}

void LingoVm::onPointerDown(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
    dispatchNamed("mouseDown");
}

void LingoVm::onPointerMove(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
}

void LingoVm::onPointerUp(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
    dispatchNamed("mouseUp");
}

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
    if (down) dispatchNamed("keyDown");
    else dispatchNamed("keyUp");
}

LingoValue LingoVm::pop() {
    if (stack_.empty()) return LingoVoid{};
    LingoValue v = std::move(stack_.back());
    stack_.pop_back();
    return v;
}

void LingoVm::push(LingoValue v) {
    if (stack_.size() < 4096) {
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
    if (auto p = std::get_if<LingoSpriteRef>(&v)) return "sprite(" + std::to_string(p->channel) + ")";
    if (auto p = std::get_if<LingoMemberRef>(&v)) return "member(" + std::to_string(p->memberId) + ")";
    if (auto p = std::get_if<LingoScriptRef>(&v)) return "script(" + std::to_string(p->scriptChunkId) + ")";
    if (std::holds_alternative<LingoVoid>(v)) return "";
    return "<obj>";
}

std::string LingoVm::keyString(const LingoValue& v) const {
    return toLowerCopy(toString(v));
}

bool LingoVm::valuesEqual(const LingoValue& a, const LingoValue& b) const {
    if (std::holds_alternative<LingoVoid>(a) && std::holds_alternative<LingoVoid>(b)) return true;
    if (std::holds_alternative<std::int32_t>(a) && std::holds_alternative<std::int32_t>(b))
        return std::get<std::int32_t>(a) == std::get<std::int32_t>(b);
    if ((std::holds_alternative<double>(a) || std::holds_alternative<std::int32_t>(a)) &&
        (std::holds_alternative<double>(b) || std::holds_alternative<std::int32_t>(b)))
        return lingoToDouble(a) == lingoToDouble(b);
    if (auto sa = std::get_if<LingoSymbol>(&a), sb = std::get_if<LingoSymbol>(&b); sa && sb)
        return sa->id == sb->id;
    return toLowerCopy(toString(a)) == toLowerCopy(toString(b));
}

std::uint16_t LingoVm::findSymbolId(const char* name) const {
    if (!name) return 0xFFFFu;
    for (std::uint16_t i = 0; i < gen::kSymbolCount; ++i) {
        if (eqIC(gen::kSymbolNames[i], name)) return i;
    }
    return 0xFFFFu;
}

bool LingoVm::dispatchNamed(const char* name) {
    std::uint16_t sym = findSymbolId(name);
    if (sym == 0xFFFFu) return false;
    return dispatchHandler(sym);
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

bool LingoVm::isBuiltinName(const char* name) const {
    static const char* const kBuiltins[] = {
        "count", "getAt", "setAt", "getProp", "setProp", "append", "add", "deleteOne",
        "getPos", "sort", "duplicate", "list", "sprite", "member", "script", "new",
        "sound", "puppetSound", "SndSFX", "SndSFXStop", "play", "go", "updateStage",
        "point", "rect", "abs", "integer", "float", "string", "symbol", "value",
        "charToNum", "numToChar", "length", "voidp", "objectp", "stringp", "listp", "call", "bitAnd", "bitOr",
        "bitXor", "random", "put", "return", "getPref", "setPref", "baSysFolder",
        "preloadMember", "flashFrameStop", "flashFramePlay", "setFlashProperty",
        "getFlashProperty", "setVariable", "getVariable", "tellTarget", "endTellTarget",
        "sendSprite", "checkReg", "createAndInstallMenus", "sizeWindowFull",
        "sizeWindowRestore", "doRegDialog", "alert", "forceAlert", "quit", "gotoNetPage",
        "baReadRegString", "baWriteRegString", "baAdministrator", "baVersion", "initSound"
    };
    for (const char* b : kBuiltins) {
        if (eqIC(name, b)) return true;
    }
    return false;
}

LingoValue LingoVm::callBuiltin(std::uint16_t symbolId,
                                const std::vector<LingoValue>& args,
                                bool isObjCall,
                                std::uint16_t currentScript,
                                bool* handled) {
    const char* name = gen::symbolName(symbolId);
    if (handled) *handled = true;

    // Collection operations (list & propList, 1-based indexing for LingoList).
    if (eqIC(name, "count") && !args.empty()) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p)
            return static_cast<std::int32_t>((*p)->items.size());
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p)
            return static_cast<std::int32_t>((*p)->entries.size());
        return std::int32_t{0};
    }
    if (eqIC(name, "getAt") && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            int idx = lingoToInt(args[1]) - 1;
            if (idx >= 0 && static_cast<std::size_t>(idx) < (*p)->items.size()) return (*p)->items[idx];
            return LingoVoid{};
        }
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (const auto& kv : (*p)->entries) {
                if (valuesEqual(kv.first, args[1])) return kv.second;
            }
            int idx = lingoToInt(args[1]) - 1;
            if (std::holds_alternative<std::int32_t>(args[1]) && idx >= 0 &&
                static_cast<std::size_t>(idx) < (*p)->entries.size()) {
                return (*p)->entries[idx].second;
            }
            return LingoVoid{};
        }
        return LingoVoid{};
    }
    if (eqIC(name, "setAt") && args.size() >= 3) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            int idx = lingoToInt(args[1]) - 1;
            if (idx >= 0) {
                if (static_cast<std::size_t>(idx) >= (*p)->items.size())
                    (*p)->items.resize(static_cast<std::size_t>(idx) + 1, LingoVoid{});
                (*p)->items[idx] = args[2];
            }
            return args[2];
        }
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (auto& kv : (*p)->entries) {
                if (valuesEqual(kv.first, args[1])) { kv.second = args[2]; return args[2]; }
            }
            (*p)->entries.emplace_back(args[1], args[2]);
            return args[2];
        }
        return LingoVoid{};
    }
    if (eqIC(name, "getProp") && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (const auto& kv : (*p)->entries) {
                if (valuesEqual(kv.first, args[1])) return kv.second;
            }
        }
        return LingoVoid{};
    }
    if (eqIC(name, "setProp") && args.size() >= 3) {
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (auto& kv : (*p)->entries) {
                if (valuesEqual(kv.first, args[1])) { kv.second = args[2]; return args[2]; }
            }
            (*p)->entries.emplace_back(args[1], args[2]);
            return args[2];
        }
        return LingoVoid{};
    }
    if ((eqIC(name, "append") || eqIC(name, "add")) && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            (*p)->items.push_back(args[1]);
            return static_cast<std::int32_t>((*p)->items.size());
        }
        return LingoVoid{};
    }
    if (eqIC(name, "deleteOne") && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            for (auto it = (*p)->items.begin(); it != (*p)->items.end(); ++it) {
                if (valuesEqual(*it, args[1])) { (*p)->items.erase(it); return std::int32_t{1}; }
            }
        }
        return std::int32_t{0};
    }
    if (eqIC(name, "getPos") && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            for (std::size_t i = 0; i < (*p)->items.size(); ++i) {
                if (valuesEqual((*p)->items[i], args[1])) return static_cast<std::int32_t>(i + 1);
            }
        }
        return std::int32_t{0};
    }
    if (eqIC(name, "sort") && !args.empty()) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            std::sort((*p)->items.begin(), (*p)->items.end(), [&](const LingoValue& a, const LingoValue& b) {
                return lingoToDouble(a) < lingoToDouble(b);
            });
        }
        return args[0];
    }
    if (eqIC(name, "list")) {
        auto lst = std::make_shared<LingoList>();
        lst->items = args;
        return lst;
    }

    // Core Director object constructors & refs.
    if (eqIC(name, "sprite") && !args.empty()) {
        return LingoSpriteRef{lingoToInt(args[0])};
    }
    if (eqIC(name, "member") && !args.empty()) {
        LingoMemberRef mr;
        if (auto s = std::get_if<std::string>(&args[0])) mr.memberName = *s;
        else mr.memberId = lingoToInt(args[0]);
        return mr;
    }
    if (eqIC(name, "script") && !args.empty()) {
        LingoScriptRef sr;
        if (auto s = std::get_if<std::string>(&args[0])) {
            sr.scriptName = *s;
            sr.scriptChunkId = currentScript;
        } else {
            sr.scriptChunkId = static_cast<std::uint16_t>(lingoToInt(args[0]));
        }
        return sr;
    }
    if (eqIC(name, "new") && !args.empty()) {
        if (auto sr = std::get_if<LingoScriptRef>(&args[0])) {
            auto obj = std::make_shared<LingoObject>();
            obj->scriptChunkId = sr->scriptChunkId ? sr->scriptChunkId : currentScript;
            std::uint16_t newSym = findSymbolId("new");
            if (newSym != 0xFFFFu) {
                std::vector<LingoValue> ctorArgs;
                ctorArgs.push_back(obj);
                for (std::size_t i = 1; i < args.size(); ++i) ctorArgs.push_back(args[i]);
                LingoValue ret = obj;
                dispatchHandler(newSym, ctorArgs, obj->scriptChunkId, obj.get(), &ret);
            }
            return obj;
        }
        auto obj = std::make_shared<LingoObject>();
        obj->scriptChunkId = currentScript;
        return obj;
    }

    // Audio.
    if (eqIC(name, "sound") || eqIC(name, "puppetSound") || eqIC(name, "SndSFX") || eqIC(name, "play")) {
        std::uint16_t idx = (!args.empty()) ? static_cast<std::uint16_t>(std::max(0, lingoToInt(args[0]))) : 0;
        if (soundCb_) soundCb_(idx);
        return std::int32_t{1};
    }
    if (eqIC(name, "SndSFXStop")) return std::int32_t{1};
    if (eqIC(name, "baVersion")) return std::string("3.0");

    // Navigation & stage.
    if (eqIC(name, "go") && !args.empty()) {
        if (auto s = std::get_if<std::string>(&args[0])) goToLabel(s->c_str());
        else goToFrame(static_cast<std::uint32_t>(std::max(1, lingoToInt(args[0]))));
        return std::int32_t{1};
    }
    if (eqIC(name, "updateStage") || eqIC(name, "preloadMember")) return std::int32_t{1};

    // Math, strings, types.
    if (eqIC(name, "point") && args.size() >= 2)
        return LingoPoint{lingoToInt(args[0]), lingoToInt(args[1])};
    if (eqIC(name, "rect") && args.size() >= 4)
        return LingoRect{lingoToInt(args[0]), lingoToInt(args[1]), lingoToInt(args[2]), lingoToInt(args[3])};
    if (eqIC(name, "abs") && !args.empty()) return std::abs(lingoToInt(args[0]));
    if (eqIC(name, "integer") && !args.empty()) return lingoToInt(args[0]);
    if (eqIC(name, "float") && !args.empty()) return lingoToDouble(args[0]);
    if (eqIC(name, "string") && !args.empty()) return toString(args[0]);
    if (eqIC(name, "symbol") && !args.empty()) {
        std::uint16_t id = findSymbolId(toString(args[0]).c_str());
        return LingoSymbol{id == 0xFFFFu ? std::uint16_t{0} : id};
    }
    if (eqIC(name, "value") && !args.empty()) {
        if (auto s = std::get_if<std::string>(&args[0])) {
            try { return static_cast<std::int32_t>(std::stoi(*s)); } catch (...) {}
            try { return std::stod(*s); } catch (...) {}
        }
        return args[0];
    }
    if (eqIC(name, "charToNum") && !args.empty()) {
        std::string s = toString(args[0]);
        return s.empty() ? std::int32_t{0} : static_cast<std::int32_t>(static_cast<unsigned char>(s[0]));
    }
    if (eqIC(name, "numToChar") && !args.empty()) {
        return std::string(1, static_cast<char>(lingoToInt(args[0]) & 0xFF));
    }
    if (eqIC(name, "length") && !args.empty())
        return static_cast<std::int32_t>(toString(args[0]).size());
    if (eqIC(name, "voidp") && !args.empty())
        return std::int32_t{std::holds_alternative<LingoVoid>(args[0]) ? 1 : 0};
    if (eqIC(name, "stringp") && !args.empty())
        return std::int32_t{std::holds_alternative<std::string>(args[0]) ? 1 : 0};
    if (eqIC(name, "listp") && !args.empty())
        return std::int32_t{std::holds_alternative<std::shared_ptr<LingoList>>(args[0]) ||
                            std::holds_alternative<std::shared_ptr<LingoPropList>>(args[0]) ? 1 : 0};
    if (eqIC(name, "call") && args.size() >= 2) {
        if (auto sym = std::get_if<LingoSymbol>(&args[0])) {
            std::vector<LingoValue> sub(args.begin() + 1, args.end());
            LingoValue ret = LingoVoid{};
            if (auto obj = std::get_if<std::shared_ptr<LingoObject>>(&args[1]); obj && *obj) {
                dispatchHandler(sym->id, sub, (*obj)->scriptChunkId, obj->get(), &ret);
            } else {
                dispatchHandler(sym->id, sub, 0, nullptr, &ret);
            }
            return ret;
        }
        return LingoVoid{};
    }
    if (eqIC(name, "objectp") && !args.empty())
        return std::int32_t{std::holds_alternative<std::shared_ptr<LingoObject>>(args[0]) ||
                            std::holds_alternative<std::shared_ptr<LingoList>>(args[0]) ||
                            std::holds_alternative<std::shared_ptr<LingoPropList>>(args[0]) ? 1 : 0};
    if (eqIC(name, "bitAnd") && args.size() >= 2) return lingoToInt(args[0]) & lingoToInt(args[1]);
    if (eqIC(name, "bitOr") && args.size() >= 2)  return lingoToInt(args[0]) | lingoToInt(args[1]);
    if (eqIC(name, "bitXor") && args.size() >= 2) return lingoToInt(args[0]) ^ lingoToInt(args[1]);
    if (eqIC(name, "random") && !args.empty()) {
        std::int32_t mx = std::max(1, lingoToInt(args[0]));
        randomSeed_ = randomSeed_ * 1664525u + 1013904223u;
        return static_cast<std::int32_t>((randomSeed_ % static_cast<std::uint32_t>(mx)) + 1u);
    }
    if (eqIC(name, "put")) {
        if (traceCb_ && !args.empty()) traceCb_(std::string("PUT: ") + toString(args[0]));
        return std::int32_t{1};
    }

    // Prefs & Flash UI shims.
    if (eqIC(name, "getPref") && !args.empty()) {
        auto it = prefs_.find(toString(args[0]));
        return (it != prefs_.end()) ? LingoValue{it->second} : LingoValue{LingoVoid{}};
    }
    if (eqIC(name, "setPref") && args.size() >= 2) {
        prefs_[toString(args[0])] = toString(args[1]);
        return std::int32_t{1};
    }
    if (eqIC(name, "setVariable")) {
        if (args.size() >= 3) flashVars_[toString(args[1])] = args[2];
        else if (args.size() == 2) flashVars_[toString(args[0])] = args[1];
        return std::int32_t{1};
    }
    if (eqIC(name, "getVariable")) {
        std::string k = (args.size() >= 2) ? toString(args[1]) : (args.empty() ? "" : toString(args[0]));
        auto it = flashVars_.find(k);
        return (it != flashVars_.end()) ? it->second : LingoValue{std::string("")};
    }
    if (eqIC(name, "flashFrameStop") || eqIC(name, "flashFramePlay") ||
        eqIC(name, "setFlashProperty") || eqIC(name, "tellTarget") || eqIC(name, "endTellTarget")) {
        return std::int32_t{1};
    }
    if (eqIC(name, "getFlashProperty")) return std::int32_t{0};
    if (eqIC(name, "sendSprite") && args.size() >= 2) {
        if (auto sym = std::get_if<LingoSymbol>(&args[1])) {
            std::vector<LingoValue> sub(args.begin() + 2, args.end());
            dispatchHandler(sym->id, sub);
        }
        return std::int32_t{1};
    }

    // No-op desktop/licensing shims (ValidateKeyXtra.x32 is never executed or bypassed).
    if (eqIC(name, "checkReg") || eqIC(name, "createAndInstallMenus") ||
        eqIC(name, "sizeWindowFull") || eqIC(name, "sizeWindowRestore") ||
        eqIC(name, "doRegDialog") || eqIC(name, "alert") || eqIC(name, "forceAlert") ||
        eqIC(name, "quit") || eqIC(name, "gotoNetPage") || eqIC(name, "baSysFolder") ||
        eqIC(name, "baReadRegString") || eqIC(name, "baWriteRegString") || eqIC(name, "baAdministrator") || eqIC(name, "initSound")) {
        return std::int32_t{0};
    }

    if (eqIC(name, "return")) {
        return args.empty() ? LingoValue{LingoVoid{}} : args[0];
    }

    if (isObjCall && !args.empty()) {
        if (auto obj = std::get_if<std::shared_ptr<LingoObject>>(&args[0]); obj && *obj) {
            LingoValue ret = LingoVoid{};
            if (dispatchHandler(symbolId, args, (*obj)->scriptChunkId, obj->get(), &ret)) {
                return ret;
            }
        }
    }

    if (handled) *handled = false;
    return LingoVoid{};
}

bool LingoVm::dispatchHandler(std::uint16_t symbolId,
                              const std::vector<LingoValue>& args,
                              std::uint16_t preferScript,
                              LingoObject* selfObj,
                              LingoValue* outRet) {
    if (callDepth_ >= 24) return false;

    std::size_t matchIdx = gen::kHandlerCount;
    for (std::size_t i = 0; i < gen::kHandlerCount; ++i) {
        const auto& h = gen::kHandlers[i];
        if (h.nameId == symbolId && h.codeLength > 0 &&
            h.codeOffset + h.codeLength <= gen::kBytecodeBlobSize) {
            if (preferScript != 0 && h.scriptChunkId == preferScript) {
                matchIdx = i;
                break;
            }
            if (matchIdx == gen::kHandlerCount) matchIdx = i;
        }
    }
    if (matchIdx == gen::kHandlerCount) return false;

    const auto& h = gen::kHandlers[matchIdx];
    ++stats_.handlersDispatched;
    if (traceCb_) {
        traceCb_(std::string(callDepth_ * 2, ' ') + "-> " + gen::symbolName(symbolId) +
                 " (script " + std::to_string(h.scriptChunkId) + ", " + std::to_string(h.codeLength) + "B)");
    }
    ++callDepth_;
    std::vector<LingoValue> locals(48, LingoVoid{});
    bool ok = executeBytecode(h.scriptChunkId, gen::kBytecodeBlob + h.codeOffset,
                              h.codeLength, locals, args, selfObj, outRet);
    --callDepth_;
    return ok;
}

bool LingoVm::executeBytecode(std::uint16_t scriptChunkId,
                              const std::uint8_t* code,
                              std::uint32_t len,
                              std::vector<LingoValue>& locals,
                              const std::vector<LingoValue>& args,
                              LingoObject* selfObj,
                              LingoValue* outRet) {
    std::uint32_t ip = 0;
    std::uint32_t budget = 16384;

    auto readU8 = [&]() -> std::uint8_t { return (ip < len) ? code[ip++] : 0; };
    auto readU16 = [&]() -> std::uint16_t {
        std::uint8_t hi = readU8(), lo = readU8();
        return static_cast<std::uint16_t>((hi << 8) | lo);
    };
    auto readU32 = [&]() -> std::uint32_t {
        std::uint32_t a = readU8(), b = readU8(), c = readU8(), d = readU8();
        return (a << 24) | (b << 16) | (c << 8) | d;
    };
    auto popArgList = [&](bool& noRet) -> std::vector<LingoValue> {
        LingoValue top = pop();
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&top); p && *p) {
            noRet = (*p)->noRet;
            return (*p)->items;
        }
        noRet = false;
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
            case kOpNtEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{!valuesEqual(a, b)}); break; }
            case kOpEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{valuesEqual(a, b)}); break; }
            case kOpGt: { LingoValue b = pop(), a = pop(); push(std::int32_t{lingoToDouble(a) > lingoToDouble(b)}); break; }
            case kOpGtEq: { LingoValue b = pop(), a = pop(); push(std::int32_t{lingoToDouble(a) >= lingoToDouble(b)}); break; }
            case kOpAnd: { bool b = lingoTruthy(pop()), a = lingoTruthy(pop()); push(std::int32_t{a && b}); break; }
            case kOpOr: { bool b = lingoTruthy(pop()), a = lingoTruthy(pop()); push(std::int32_t{a || b}); break; }
            case kOpNot: push(std::int32_t{!lingoTruthy(pop())}); break;
            case kOpContainsStr:
            case kOpContains0Str: {
                std::string sub = toLowerCopy(toString(pop())), s = toLowerCopy(toString(pop()));
                push(std::int32_t{s.find(sub) != std::string::npos});
                break;
            }
            case kOpOntoSpr: (void)pop(); (void)pop(); push(std::int32_t{0}); break;
            case kOpNewList: {
                bool noRet = false;
                auto src = popArgList(noRet);
                auto lst = std::make_shared<LingoList>();
                lst->items = std::move(src);
                push(lst);
                break;
            }
            case kOpNewPropList: {
                bool noRet = false;
                auto src = popArgList(noRet);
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
                lst->noRet = (op == kOpPushArgListNoRet);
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
            case kOpGetProp:
            case kOpGetProp2: {
                std::uint16_t id = (op == kOpGetProp2) ? readU16() : readU8();
                if (selfObj) {
                    auto it = selfObj->props.find(gen::symbolName(id));
                    push(it != selfObj->props.end() ? it->second : LingoValue{LingoVoid{}});
                } else {
                    push(properties_.count(id) ? properties_[id] : LingoValue{LingoVoid{}});
                }
                break;
            }
            case kOpSetProp:
            case kOpSetProp2: {
                std::uint16_t id = (op == kOpSetProp2) ? readU16() : readU8();
                LingoValue val = pop();
                if (selfObj) selfObj->props[gen::symbolName(id)] = std::move(val);
                else properties_[id] = std::move(val);
                break;
            }
            case kOpGetLocal: { std::uint8_t idx = readU8(); push(idx < locals.size() ? locals[idx] : LingoValue{LingoVoid{}}); break; }
            case kOpSetLocal: { std::uint8_t idx = readU8(); if (idx < locals.size()) locals[idx] = pop(); else (void)pop(); break; }
            case kOpGetParam: { std::uint8_t idx = readU8(); push(idx < args.size() ? args[idx] : LingoValue{LingoVoid{}}); break; }
            case kOpSetParam: (void)readU8(); (void)pop(); break;
            case kOpJmp: { std::uint8_t off = readU8(); ip = std::min(len, opStart + off); break; }
            case kOpJmp2: { std::uint16_t off = readU16(); ip = std::min(len, opStart + off); break; }
            case kOpEndRepeat: { std::uint16_t back = readU16(); ip = (opStart >= back) ? (opStart - back) : 0; break; }
            case kOpJmpIfZ: { std::uint16_t off = readU16(); if (!lingoTruthy(pop())) ip = std::min(len, opStart + off); break; }
            case kOpLocalCall:
            case kOpExtCall:
            case kOpExtCall2:
            case kOpObjCall:
            case kOpObjCall2: {
                bool isObj = (op == kOpObjCall || op == kOpObjCall2);
                std::uint16_t sym = (op == kOpExtCall2 || op == kOpObjCall2) ? readU16() : readU8();
                const char* cname = gen::symbolName(sym);
                bool noRet = false;
                auto callArgs = popArgList(noRet);
                LingoValue result = LingoVoid{};
                bool handled = false;
                if (op == kOpLocalCall) {
                    std::size_t localCount = 0;
                    for (std::size_t hi = 0; hi < gen::kHandlerCount; ++hi) {
                        if (gen::kHandlers[hi].scriptChunkId == scriptChunkId) {
                            if (localCount == sym) {
                                const auto& lh = gen::kHandlers[hi];
                                if (callDepth_ < 24 && lh.codeLength > 0 &&
                                    lh.codeOffset + lh.codeLength <= gen::kBytecodeBlobSize) {
                                    ++stats_.handlersDispatched;
                                    if (traceCb_) {
                                        traceCb_(std::string(callDepth_ * 2, ' ') + "-> local#" +
                                                 std::to_string(sym) + " " + gen::symbolName(lh.nameId) +
                                                 " (script " + std::to_string(scriptChunkId) + ")");
                                    }
                                    ++callDepth_;
                                    std::vector<LingoValue> subLocals(48, LingoVoid{});
                                    handled = executeBytecode(scriptChunkId, gen::kBytecodeBlob + lh.codeOffset,
                                                              lh.codeLength, subLocals, callArgs, selfObj, &result);
                                    --callDepth_;
                                }
                                break;
                            }
                            ++localCount;
                        }
                    }
                } else {
                    result = callBuiltin(sym, callArgs, isObj, scriptChunkId, &handled);
                    if (!handled) {
                        handled = dispatchHandler(sym, callArgs, isObj ? 0 : scriptChunkId, selfObj, &result);
                    }
                }
                if (!handled) {
                    ++stats_.unresolvedCalls;
                    if (traceCb_) traceCb_(std::string(callDepth_ * 2, ' ') + "?? unresolved: " + cname);
                }
                if (eqIC(cname, "return") && outRet) {
                    *outRet = result;
                    return true;
                }
                if (!noRet) push(std::move(result));
                break;
            }
            case kOpGetMovieInfo:
            case kOpGetMovieProp:
            case kOpGetMovieProp2: {
                std::uint16_t sym = (op == kOpGetMovieProp2) ? readU16() : readU8();
                const char* n = gen::symbolName(sym);
                if (eqIC(n, "ticks")) push(static_cast<std::int32_t>(stats_.ticks * 60 / 60));
                else if (eqIC(n, "milliSeconds")) push(static_cast<std::int32_t>(elapsedMs_));
                else if (eqIC(n, "frame")) push(static_cast<std::int32_t>(stats_.currentFrame));
                else if (eqIC(n, "frameLabel")) push(std::string(currentFrameLabel()));
                else if (eqIC(n, "mouseH")) push(static_cast<std::int32_t>(mouseX_));
                else if (eqIC(n, "mouseV")) push(static_cast<std::int32_t>(mouseY_));
                else if (eqIC(n, "mouseLoc")) push(LingoPoint{static_cast<std::int32_t>(mouseX_), static_cast<std::int32_t>(mouseY_)});
                else if (eqIC(n, "platform")) push(std::string("Android"));
                else if (eqIC(n, "runMode")) push(std::string("Projector"));
                else if (eqIC(n, "itemDelimiter")) push(itemDelimiter_);
                else if (eqIC(n, "actorList")) push(actorList_);
                else if (eqIC(n, "moviePath")) push(std::string(""));
                else if (eqIC(n, "randomSeed")) push(static_cast<std::int32_t>(randomSeed_));
                else if (eqIC(n, "desktopRectList")) {
                    auto l = std::make_shared<LingoList>();
                    l->items.push_back(LingoRect{0, 0, kStageWidth, kStageHeight});
                    push(l);
                } else push(LingoVoid{});
                break;
            }
            case kOpSetMovieProp:
            case kOpSetMovieProp2: {
                std::uint16_t sym = (op == kOpSetMovieProp2) ? readU16() : readU8();
                const char* n = gen::symbolName(sym);
                LingoValue val = pop();
                if (eqIC(n, "itemDelimiter")) itemDelimiter_ = toString(val);
                else if (eqIC(n, "randomSeed")) randomSeed_ = static_cast<std::uint32_t>(lingoToInt(val));
                else if (eqIC(n, "actorList")) {
                    if (auto p = std::get_if<std::shared_ptr<LingoList>>(&val); p && *p) actorList_ = *p;
                }
                break;
            }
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
                        if (eqIC(pn, "locH")) { push(static_cast<std::int32_t>(s.x)); break; }
                        if (eqIC(pn, "locV")) { push(static_cast<std::int32_t>(s.y)); break; }
                        if (eqIC(pn, "locZ")) { push(s.locZ); break; }
                        if (eqIC(pn, "loc"))  { push(LingoPoint{static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y)}); break; }
                        if (eqIC(pn, "width")){ push(static_cast<std::int32_t>(s.w)); break; }
                        if (eqIC(pn, "height")){ push(static_cast<std::int32_t>(s.h)); break; }
                        if (eqIC(pn, "left")) { push(static_cast<std::int32_t>(s.x)); break; }
                        if (eqIC(pn, "top"))  { push(static_cast<std::int32_t>(s.y)); break; }
                        if (eqIC(pn, "right")){ push(static_cast<std::int32_t>(s.x + s.w)); break; }
                        if (eqIC(pn, "bottom")){ push(static_cast<std::int32_t>(s.y + s.h)); break; }
                        if (eqIC(pn, "visible")){ push(std::int32_t{s.visible ? 1 : 0}); break; }
                        if (eqIC(pn, "flipH"))  { push(std::int32_t{s.flipH ? 1 : 0}); break; }
                        if (eqIC(pn, "ink"))    { push(static_cast<std::int32_t>(s.ink)); break; }
                        if (eqIC(pn, "blend"))  { push(static_cast<std::int32_t>(s.a * 100 / 255)); break; }
                        if (eqIC(pn, "foreColor")){ push(s.foreColor); break; }
                        if (eqIC(pn, "spriteNum")){ push(ch); break; }
                        if (eqIC(pn, "member")) { push(LingoMemberRef{s.memberId, s.name}); break; }
                    }
                } else if (auto mr = std::get_if<LingoMemberRef>(&obj)) {
                    if (eqIC(pn, "number")) { push(mr->memberId); break; }
                    if (eqIC(pn, "name"))   { push(mr->memberName.empty() ? ("member_" + std::to_string(mr->memberId)) : mr->memberName); break; }
                    if (eqIC(pn, "text"))   { push(std::string("")); break; }
                } else if (auto lo = std::get_if<std::shared_ptr<LingoObject>>(&obj); lo && *lo) {
                    auto it = (*lo)->props.find(pn);
                    push(it != (*lo)->props.end() ? it->second : LingoValue{LingoVoid{}});
                    break;
                } else if (auto lst = std::get_if<std::shared_ptr<LingoList>>(&obj); lst && *lst) {
                    if (eqIC(pn, "count")) { push(static_cast<std::int32_t>((*lst)->items.size())); break; }
                } else if (auto pl = std::get_if<std::shared_ptr<LingoPropList>>(&obj); pl && *pl) {
                    if (eqIC(pn, "count")) { push(static_cast<std::int32_t>((*pl)->entries.size())); break; }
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
                        if (eqIC(pn, "locH")) s.x = static_cast<float>(lingoToDouble(val));
                        else if (eqIC(pn, "locV")) s.y = static_cast<float>(lingoToDouble(val));
                        else if (eqIC(pn, "locZ")) s.locZ = lingoToInt(val);
                        else if (eqIC(pn, "loc")) {
                            if (auto pt = std::get_if<LingoPoint>(&val)) { s.x = static_cast<float>(pt->x); s.y = static_cast<float>(pt->y); }
                        } else if (eqIC(pn, "width")) s.w = static_cast<float>(lingoToDouble(val));
                        else if (eqIC(pn, "height")) s.h = static_cast<float>(lingoToDouble(val));
                        else if (eqIC(pn, "visible")) s.visible = lingoTruthy(val);
                        else if (eqIC(pn, "flipH")) s.flipH = lingoTruthy(val);
                        else if (eqIC(pn, "ink")) s.ink = static_cast<std::uint8_t>(lingoToInt(val));
                        else if (eqIC(pn, "blend")) s.a = static_cast<std::uint8_t>(std::clamp(lingoToInt(val), 0, 100) * 255 / 100);
                        else if (eqIC(pn, "foreColor")) s.foreColor = lingoToInt(val);
                        else if (eqIC(pn, "name")) s.name = toString(val);
                        else if (eqIC(pn, "member")) {
                            if (auto mr = std::get_if<LingoMemberRef>(&val)) s.memberId = mr->memberId;
                            else s.memberId = lingoToInt(val);
                        }
                    }
                } else if (auto lo = std::get_if<std::shared_ptr<LingoObject>>(&obj); lo && *lo) {
                    (*lo)->props[pn] = std::move(val);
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
