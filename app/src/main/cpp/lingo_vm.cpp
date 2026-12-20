#include "lingo_vm.h"
#include "generated/lingo_symbols.h"
#include "generated/varmintz_bytecode.h"
#include "generated/score_timeline.h"
#include "generated/varmintz_aot.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <sstream>

namespace varmintz {

namespace {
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
    flashLabels_.clear();
    flashTellTarget_ = 1;
    actorList_ = std::make_shared<LingoList>();
    sprites_.assign(kMaxSprites, SpriteSlot{});
    elapsedMs_ = 0u;
    callDepth_ = 0;
    currentSpriteNum_ = 0;
    lastKeyCode_ = 0;
    lastClickOn_ = 0;

    stats_.symbolsLoaded = gen::kSymbolCount;
    stats_.handlersLoaded = aot::kAotHandlerCount;
    stats_.literalsLoaded = gen::kLiteralCount;
    stats_.bytecodeBytes = gen::kBytecodeBlobSize;
    stats_.currentFrame = 8;
    stats_.ticks = 0;
    stats_.instructionsExecuted = 0;
    stats_.unhandledOpcodes = 0;
    stats_.handlersDispatched = 0;
    stats_.unresolvedCalls = 0;

    // Seed stage + real VWSC score channels for initial frame (8 = Main).
    applyScoreFrame(8);

    dispatchNamed("prepareMovie");
    dispatchAllNamed("beginSprite");
}

void LingoVm::applyScoreFrame(std::uint32_t frame) {
    // Choose the latest decoded score snapshot <= frame (8, 13, or 15).
    std::uint16_t snapFrame = 8;
    for (std::size_t i = 0; i < gen::kScoreKeyCount; ++i) {
        if (gen::kScoreKeys[i].frame <= frame && gen::kScoreKeys[i].frame >= snapFrame) {
            snapFrame = gen::kScoreKeys[i].frame;
        }
    }
    // Preserve puppeted sprites; reset non-puppet channels to the score snapshot.
    sprites_[0] = {0, 0.0f, 0.0f, 640.0f, 480.0f, 18, 22, 28, 255, 0, -100, 0, false, false, true, "stage"};
    for (int i = 1; i < kMaxSprites; ++i) {
        if (!sprites_[i].puppet) sprites_[i] = SpriteSlot{};
    }
    for (std::size_t i = 0; i < gen::kScoreKeyCount; ++i) {
        const auto& ch = gen::kScoreKeys[i];
        if (ch.frame != snapFrame || ch.channel == 0 || ch.channel >= kMaxSprites) continue;
        if (sprites_[ch.channel].puppet) continue;
        float w = static_cast<float>(ch.width);
        float h = static_cast<float>(ch.height);
        float x = static_cast<float>(ch.posX) - w * 0.5f;
        float y = static_cast<float>(ch.posY) - h * 0.5f;
        sprites_[ch.channel] = {
            ch.castId,
            x, y, w, h,
            255, 255, 255, 255,
            ch.ink,
            static_cast<std::int32_t>(ch.channel),
            0,
            false,
            false,
            true,
            "cast" + std::to_string(ch.castLib) + "_" + std::to_string(ch.castId)
        };
    }
}

void LingoVm::goToFrame(std::uint32_t frame) {
    std::uint32_t clamped = std::clamp<std::uint32_t>(frame, 1u, gen::kScoreFrameCount);
    stats_.currentFrame = clamped;
    applyScoreFrame(clamped);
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

const std::string& LingoVm::flashLabel(int channel) const {
    static const std::string kEmpty;
    auto it = flashLabels_.find(channel);
    return (it != flashLabels_.end()) ? it->second : kEmpty;
}

std::string LingoVm::flashVar(const char* key) const {
    if (!key) return "";
    std::string k = key;
    while (!k.empty() && (k[0] == '/' || k[0] == ':')) k.erase(0, 1);
    auto it = flashVars_.find(k);
    if (it != flashVars_.end()) return toString(it->second);
    for (const auto& [fk, fv] : flashVars_) {
        if (eqIC(fk.c_str(), k.c_str())) return toString(fv);
    }
    return "";
}

const char* LingoVm::currentFrameLabel() const {
    const char* best = "";
    for (std::size_t i = 0; i < gen::kScoreLabelCount; ++i) {
        if (gen::kScoreLabels[i].frame <= stats_.currentFrame) best = gen::kScoreLabels[i].name;
    }
    return best;
}

int LingoVm::hitTestSprite(float stageX, float stageY) const {
    int best = 0;
    std::int32_t bestZ = -2147483647;
    for (int i = 1; i < kMaxSprites; ++i) {
        const auto& s = sprites_[i];
        if (!s.visible) continue;
        if (stageX >= s.x && stageX <= s.x + s.w && stageY >= s.y && stageY <= s.y + s.h) {
            if (s.locZ >= bestZ) { bestZ = s.locZ; best = i; }
        }
    }
    return best;
}

void LingoVm::stepFrame(float dtSeconds) {
    if (!running_ || paused_) return;
    ++stats_.ticks;
    float dt = std::clamp(dtSeconds, 0.004f, 0.05f);
    elapsedMs_ += static_cast<std::uint32_t>(dt * 1000.0f);

    if (actorList_ && !actorList_->items.empty()) {
        std::uint16_t stepSym = findSymbolId("stepFrame");
        auto snapshot = actorList_->items;
        for (const auto& item : snapshot) {
            if (auto obj = std::get_if<std::shared_ptr<LingoObject>>(&item); obj && *obj) {
                dispatchHandler(stepSym, {item}, (*obj)->scriptChunkId, obj->get(), nullptr);
            }
        }
    }

    if ((stats_.ticks % 4u) == 0u) dispatchAllNamed("exitFrame");
}

void LingoVm::onPointerDown(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
    lastClickOn_ = hitTestSprite(mouseX_, mouseY_);
    currentSpriteNum_ = lastClickOn_;
    dispatchNamed("mouseDown");
}

void LingoVm::onPointerMove(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
}

void LingoVm::onPointerUp(float stageX, float stageY) {
    mouseX_ = std::clamp(stageX, 0.0f, static_cast<float>(kStageWidth));
    mouseY_ = std::clamp(stageY, 0.0f, static_cast<float>(kStageHeight));
    currentSpriteNum_ = hitTestSprite(mouseX_, mouseY_);
    dispatchNamed("mouseUp");
}

void LingoVm::onKeyEvent(int keyCode, bool down) {
    lastKeyCode_ = keyCode;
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
    if (stack_.size() < 4096) stack_.push_back(std::move(v));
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

std::string LingoVm::keyString(const LingoValue& v) const { return toLowerCopy(toString(v)); }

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

std::size_t LingoVm::dispatchAllNamed(const char* name) {
    std::uint16_t sym = findSymbolId(name);
    if (sym == 0xFFFFu || callDepth_ >= 24) return 0;
    std::size_t ran = 0;
    for (std::size_t i = 0; i < aot::kAotHandlerCount; ++i) {
        const auto& h = aot::kAotHandlers[i];
        if (h.nameId == sym && h.fn) {
            auto& inst = scriptInstances_[h.scriptChunkId];
            if (!inst) {
                inst = std::make_shared<LingoObject>();
                inst->scriptChunkId = h.scriptChunkId;
                // Bind behavior instance to its real Director 8.5 VWSC channel (Frame 15).
                std::int32_t boundCh = 0;
                switch (h.scriptChunkId) {
                    case 401: boundCh = 1; break;   // goUISprNo (rac_UI_44U)
                    case 351: boundCh = 2; break;   // goBGSprNo (rac_environment25D)
                    case 353: boundCh = 3; break;   // goCharSprNo (varmintzSTATES_M7)
                    case 399: boundCh = 4; break;   // goGhostSprNo
                    case 383: boundCh = 5; break;   // goLevelSprNo (vermitz_levelscreens10K)
                    case 369: boundCh = 6; break;   // goScoreSprite (InGame_scorestuff2F)
                    case 354: boundCh = 11; break;  // giMouseSprite (mouse_arrows)
                    case 371: boundCh = 12; break;  // giTimerSprNo (rac_bonusTimer4B)
                    case 397: boundCh = 13; break;  // goFreeDudeOverlay (levelup2H)
                    case 350: boundCh = 14; break;  // goBonusOverlay (Bonus_anims_H1)
                    case 349: boundCh = 15; break;  // giPauseSprite (freetrial)
                    case 368: boundCh = 16; break;  // goIntSprNo
                    case 370: boundCh = 17; break;  // goStatsSprite
                    case 367: boundCh = 540; break; // goTipSprNo (RAC_Gametips7H)
                    default: break;
                }
                if (boundCh > 0) inst->props["spriteNum"] = boundCh;
            }
            ++stats_.handlersDispatched;
            if (traceCb_) {
                traceCb_(std::string(callDepth_ * 2, ' ') + "-> AOT* " + name +
                         " (script " + std::to_string(h.scriptChunkId) + ")");
            }
            ++callDepth_;
            std::vector<LingoValue> locals(48, LingoVoid{});
            std::vector<LingoValue> args = {inst};
            h.fn(*this, locals, args, inst.get(), nullptr);
            --callDepth_;
            ++ran;
        }
    }
    return ran;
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

bool LingoVm::dispatchHandler(std::uint16_t symbolId,
                              const std::vector<LingoValue>& args,
                              std::uint16_t preferScript,
                              LingoObject* selfObj,
                              LingoValue* outRet) {
    if (callDepth_ >= 24) return false;
    std::size_t matchIdx = aot::kAotHandlerCount;
    for (std::size_t i = 0; i < aot::kAotHandlerCount; ++i) {
        const auto& h = aot::kAotHandlers[i];
        if (h.nameId == symbolId && h.fn) {
            if (preferScript != 0 && h.scriptChunkId == preferScript) { matchIdx = i; break; }
            if (matchIdx == aot::kAotHandlerCount) matchIdx = i;
        }
    }
    if (matchIdx == aot::kAotHandlerCount) return false;
    const auto& h = aot::kAotHandlers[matchIdx];
    ++stats_.handlersDispatched;
    if (traceCb_) {
        traceCb_(std::string(callDepth_ * 2, ' ') + "-> AOT " + gen::symbolName(symbolId) +
                 " (script " + std::to_string(h.scriptChunkId) + ")");
    }
    ++callDepth_;
    std::vector<LingoValue> locals(48, LingoVoid{});
    h.fn(*this, locals, args, selfObj, outRet);
    --callDepth_;
    return true;
}

bool LingoVm::dispatchLocalAot(std::uint16_t scriptChunkId,
                               std::uint32_t localIdx,
                               const std::vector<LingoValue>& args,
                               LingoObject* selfObj,
                               LingoValue* outRet) {
    if (callDepth_ >= 24) return false;
    for (std::size_t i = 0; i < aot::kAotHandlerCount; ++i) {
        const auto& h = aot::kAotHandlers[i];
        if (h.scriptChunkId == scriptChunkId && h.localIndex == localIdx && h.fn) {
            ++stats_.handlersDispatched;
            if (traceCb_) {
                traceCb_(std::string(callDepth_ * 2, ' ') + "-> AOT local#" +
                         std::to_string(localIdx) + " " + gen::symbolName(h.nameId) +
                         " (script " + std::to_string(scriptChunkId) + ")");
            }
            ++callDepth_;
            std::vector<LingoValue> locals(48, LingoVoid{});
            h.fn(*this, locals, args, selfObj, outRet);
            --callDepth_;
            return true;
        }
    }
    return false;
}

bool LingoVm::isBuiltinName(const char* name) const {
    static const char* const kBuiltins[] = {
        "count", "getAt", "setAt", "getProp", "setProp", "getaProp", "setaProp",
        "findPos", "getPropAt", "deleteAt", "addAt", "duplicate",
        "append", "add", "deleteOne", "getPos", "sort", "list",
        "sprite", "puppetSprite", "member", "script", "new", "intersects", "inside",
        "sound", "puppetSound", "SndSFX", "SndSFXStop", "play", "go", "updateStage",
        "point", "rect", "abs", "min", "max", "sqrt", "sin", "cos",
        "integer", "float", "string", "symbol", "value",
        "charToNum", "numToChar", "offset", "length",
        "voidp", "objectp", "stringp", "listp", "floatp", "integerp", "symbolp", "call",
        "bitAnd", "bitOr", "bitXor", "random", "put", "return", "getPref", "setPref",
        "baSysFolder", "preloadMember", "flashFrameStop", "flashFramePlay",
        "setFlashProperty", "getFlashProperty", "setVariable", "getVariable",
        "tellTarget", "endTellTarget", "sendSprite", "checkReg", "createAndInstallMenus",
        "sizeWindowFull", "sizeWindowRestore", "doRegDialog", "alert", "forceAlert",
        "quit", "gotoNetPage", "baReadRegString", "baWriteRegString",
        "baAdministrator", "baVersion", "initSound", "sndmusicstop", "startTimer", "puppetTempo", "SndCheckPlaylist"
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
                static_cast<std::size_t>(idx) < (*p)->entries.size()) return (*p)->entries[idx].second;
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
    if ((eqIC(name, "getProp") || eqIC(name, "getaProp")) && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (const auto& kv : (*p)->entries) {
                if (valuesEqual(kv.first, args[1])) return kv.second;
            }
        }
        return LingoVoid{};
    }
    if ((eqIC(name, "setProp") || eqIC(name, "setaProp")) && args.size() >= 3) {
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (auto& kv : (*p)->entries) {
                if (valuesEqual(kv.first, args[1])) { kv.second = args[2]; return args[2]; }
            }
            (*p)->entries.emplace_back(args[1], args[2]);
            return args[2];
        }
        return LingoVoid{};
    }
    if (eqIC(name, "findPos") && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            for (std::size_t i = 0; i < (*p)->entries.size(); ++i) {
                if (valuesEqual((*p)->entries[i].first, args[1])) return static_cast<std::int32_t>(i + 1);
            }
        }
        return LingoVoid{};
    }
    if (eqIC(name, "getPropAt") && args.size() >= 2) {
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            int idx = lingoToInt(args[1]) - 1;
            if (idx >= 0 && static_cast<std::size_t>(idx) < (*p)->entries.size()) return (*p)->entries[idx].first;
        }
        return LingoVoid{};
    }
    if (eqIC(name, "deleteAt") && args.size() >= 2) {
        int idx = lingoToInt(args[1]) - 1;
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < (*p)->items.size()) {
                (*p)->items.erase((*p)->items.begin() + idx);
                return std::int32_t{1};
            }
        } else if (auto pp = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); pp && *pp) {
            if (idx >= 0 && static_cast<std::size_t>(idx) < (*pp)->entries.size()) {
                (*pp)->entries.erase((*pp)->entries.begin() + idx);
                return std::int32_t{1};
            }
        }
        return std::int32_t{0};
    }
    if (eqIC(name, "addAt") && args.size() >= 3) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            int idx = std::clamp(lingoToInt(args[1]) - 1, 0, static_cast<int>((*p)->items.size()));
            (*p)->items.insert((*p)->items.begin() + idx, args[2]);
            return static_cast<std::int32_t>((*p)->items.size());
        }
        return LingoVoid{};
    }
    if (eqIC(name, "duplicate") && !args.empty()) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&args[0]); p && *p) {
            auto copy = std::make_shared<LingoList>();
            copy->items = (*p)->items;
            return copy;
        }
        if (auto p = std::get_if<std::shared_ptr<LingoPropList>>(&args[0]); p && *p) {
            auto copy = std::make_shared<LingoPropList>();
            copy->entries = (*p)->entries;
            return copy;
        }
        return args[0];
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
    if (eqIC(name, "sprite") && !args.empty()) return LingoSpriteRef{lingoToInt(args[0])};
    if (eqIC(name, "puppetSprite") && !args.empty()) {
        int ch = lingoToInt(args[0]);
        if (ch >= 0 && ch < kMaxSprites) sprites_[ch].puppet = (args.size() < 2) ? true : lingoTruthy(args[1]);
        return std::int32_t{1};
    }
    if (eqIC(name, "intersects") && args.size() >= 2) {
        int a = lingoToInt(args[0]), b = lingoToInt(args[1]);
        if (a >= 0 && a < kMaxSprites && b >= 0 && b < kMaxSprites) {
            const auto& sa = sprites_[a];
            const auto& sb = sprites_[b];
            bool hit = sa.visible && sb.visible &&
                       sa.x < sb.x + sb.w && sa.x + sa.w > sb.x &&
                       sa.y < sb.y + sb.h && sa.y + sa.h > sb.y;
            return std::int32_t{hit ? 1 : 0};
        }
        return std::int32_t{0};
    }
    if (eqIC(name, "inside") && args.size() >= 2) {
        if (auto pt = std::get_if<LingoPoint>(&args[0])) {
            if (auto r = std::get_if<LingoRect>(&args[1])) {
                return std::int32_t{pt->x >= r->left && pt->x <= r->right && pt->y >= r->top && pt->y <= r->bottom ? 1 : 0};
            }
        }
        return std::int32_t{0};
    }
    if (eqIC(name, "member") && !args.empty()) {
        LingoMemberRef mr;
        if (auto s = std::get_if<std::string>(&args[0])) mr.memberName = *s;
        else mr.memberId = lingoToInt(args[0]);
        return mr;
    }
    if (eqIC(name, "script") && !args.empty()) {
        LingoScriptRef sr;
        if (auto s = std::get_if<std::string>(&args[0])) { sr.scriptName = *s; sr.scriptChunkId = currentScript; }
        else sr.scriptChunkId = static_cast<std::uint16_t>(lingoToInt(args[0]));
        return sr;
    }
    if (eqIC(name, "new") && !args.empty()) {
        auto obj = std::make_shared<LingoObject>();
        if (auto sr = std::get_if<LingoScriptRef>(&args[0])) {
            obj->scriptChunkId = sr->scriptChunkId ? sr->scriptChunkId : currentScript;
            std::uint16_t newSym = findSymbolId("new");
            if (newSym != 0xFFFFu) {
                std::vector<LingoValue> ctorArgs;
                ctorArgs.push_back(obj);
                for (std::size_t i = 1; i < args.size(); ++i) ctorArgs.push_back(args[i]);
                LingoValue ret = obj;
                dispatchHandler(newSym, ctorArgs, obj->scriptChunkId, obj.get(), &ret);
            }
        } else {
            obj->scriptChunkId = currentScript;
        }
        return obj;
    }
    if (eqIC(name, "sound") || eqIC(name, "puppetSound") || eqIC(name, "SndSFX") || eqIC(name, "play")) {
        std::uint16_t idx = (!args.empty()) ? static_cast<std::uint16_t>(std::max(0, lingoToInt(args[0]))) : 0;
        if (soundCb_) soundCb_(idx);
        return std::int32_t{1};
    }
    if (eqIC(name, "SndSFXStop") || eqIC(name, "sndmusicstop") || eqIC(name, "SndCheckPlaylist")) {
        return std::int32_t{0};
    }
    if (eqIC(name, "startTimer")) {
        timerStartTicks_ = stats_.ticks;
        return std::int32_t{1};
    }
    if (eqIC(name, "puppetTempo")) {
        if (!args.empty()) puppetTempo_ = std::max(1, lingoToInt(args[0]));
        return puppetTempo_;
    }
    if (eqIC(name, "baVersion")) return std::string("3.0");
    if (eqIC(name, "go") && !args.empty()) {
        if (auto s = std::get_if<std::string>(&args[0])) goToLabel(s->c_str());
        else goToFrame(static_cast<std::uint32_t>(std::max(1, lingoToInt(args[0]))));
        return std::int32_t{1};
    }
    if (eqIC(name, "updateStage") || eqIC(name, "preloadMember")) return std::int32_t{1};
    if (eqIC(name, "point") && args.size() >= 2) return LingoPoint{lingoToInt(args[0]), lingoToInt(args[1])};
    if (eqIC(name, "rect") && args.size() >= 4) return LingoRect{lingoToInt(args[0]), lingoToInt(args[1]), lingoToInt(args[2]), lingoToInt(args[3])};
    if (eqIC(name, "abs") && !args.empty()) return std::abs(lingoToInt(args[0]));
    if (eqIC(name, "min") && args.size() >= 2) return std::min(lingoToDouble(args[0]), lingoToDouble(args[1]));
    if (eqIC(name, "max") && args.size() >= 2) return std::max(lingoToDouble(args[0]), lingoToDouble(args[1]));
    if (eqIC(name, "sqrt") && !args.empty()) return std::sqrt(std::max(0.0, lingoToDouble(args[0])));
    if (eqIC(name, "sin") && !args.empty()) return std::sin(lingoToDouble(args[0]));
    if (eqIC(name, "cos") && !args.empty()) return std::cos(lingoToDouble(args[0]));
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
    if (eqIC(name, "numToChar") && !args.empty()) return std::string(1, static_cast<char>(lingoToInt(args[0]) & 0xFF));
    if (eqIC(name, "offset") && args.size() >= 2) {
        std::string sub = toLowerCopy(toString(args[0])), s = toLowerCopy(toString(args[1]));
        std::size_t pos = s.find(sub);
        return (pos == std::string::npos) ? std::int32_t{0} : static_cast<std::int32_t>(pos + 1);
    }
    if (eqIC(name, "length") && !args.empty()) return static_cast<std::int32_t>(toString(args[0]).size());
    if (eqIC(name, "voidp") && !args.empty()) return std::int32_t{std::holds_alternative<LingoVoid>(args[0]) ? 1 : 0};
    if (eqIC(name, "stringp") && !args.empty()) return std::int32_t{std::holds_alternative<std::string>(args[0]) ? 1 : 0};
    if (eqIC(name, "floatp") && !args.empty()) return std::int32_t{std::holds_alternative<double>(args[0]) ? 1 : 0};
    if (eqIC(name, "integerp") && !args.empty()) return std::int32_t{std::holds_alternative<std::int32_t>(args[0]) ? 1 : 0};
    if (eqIC(name, "symbolp") && !args.empty()) return std::int32_t{std::holds_alternative<LingoSymbol>(args[0]) ? 1 : 0};
    if (eqIC(name, "listp") && !args.empty())
        return std::int32_t{std::holds_alternative<std::shared_ptr<LingoList>>(args[0]) ||
                            std::holds_alternative<std::shared_ptr<LingoPropList>>(args[0]) ? 1 : 0};
    if (eqIC(name, "objectp") && !args.empty())
        return std::int32_t{std::holds_alternative<std::shared_ptr<LingoObject>>(args[0]) ||
                            std::holds_alternative<std::shared_ptr<LingoList>>(args[0]) ||
                            std::holds_alternative<std::shared_ptr<LingoPropList>>(args[0]) ? 1 : 0};
    if (eqIC(name, "call") && args.size() >= 2) {
        if (auto sym = std::get_if<LingoSymbol>(&args[0])) {
            std::vector<LingoValue> sub(args.begin() + 1, args.end());
            LingoValue ret = LingoVoid{};
            if (auto obj = std::get_if<std::shared_ptr<LingoObject>>(&args[1]); obj && *obj)
                dispatchHandler(sym->id, sub, (*obj)->scriptChunkId, obj->get(), &ret);
            else
                dispatchHandler(sym->id, sub, 0, nullptr, &ret);
            return ret;
        }
        return LingoVoid{};
    }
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
    if (eqIC(name, "getPref") && !args.empty()) {
        auto it = prefs_.find(toString(args[0]));
        return (it != prefs_.end()) ? LingoValue{it->second} : LingoValue{LingoVoid{}};
    }
    if (eqIC(name, "setPref") && args.size() >= 2) { prefs_[toString(args[0])] = toString(args[1]); return std::int32_t{1}; }
    if (eqIC(name, "setVariable")) {
        std::string k;
        LingoValue v = std::string("");
        if (args.size() >= 3) { k = toString(args[1]); v = args[2]; }
        else if (args.size() == 2) { k = toString(args[0]); v = args[1]; }
        if (!k.empty()) {
            // Strip leading Flash root prefixes like "/:" or "/" so HUD lookups match cleanly.
            while (!k.empty() && (k[0] == '/' || k[0] == ':')) k.erase(0, 1);
            flashVars_[k] = v;
            if (traceCb_) traceCb_(std::string(callDepth_ * 2, ' ') + "   [SETVAR] " + k + " = " + toString(v));
        }
        return std::int32_t{1};
    }
    if (eqIC(name, "getVariable")) {
        std::string k = (args.size() >= 2) ? toString(args[1]) : (args.empty() ? "" : toString(args[0]));
        while (!k.empty() && (k[0] == '/' || k[0] == ':')) k.erase(0, 1);
        auto it = flashVars_.find(k);
        return (it != flashVars_.end()) ? it->second : LingoValue{std::string("")};
    }
    if (eqIC(name, "tellTarget")) {
        if (!args.empty()) {
            if (auto sr = std::get_if<LingoSpriteRef>(&args[0])) flashTellTarget_ = sr->channel;
            else flashTellTarget_ = lingoToInt(args[0]);
        }
        return std::int32_t{1};
    }
    if (eqIC(name, "endTellTarget")) {
        flashTellTarget_ = 1;
        return std::int32_t{1};
    }
    if (eqIC(name, "flashFrameStop") || eqIC(name, "flashFramePlay")) {
        int ch = flashTellTarget_;
        std::string lbl;
        if (args.size() >= 3) {
            if (auto sr = std::get_if<LingoSpriteRef>(&args[0])) ch = sr->channel;
            else ch = lingoToInt(args[0]);
            lbl = toString(args[1]) + ":" + toString(args[2]);
        } else if (args.size() >= 2) {
            if (auto sr = std::get_if<LingoSpriteRef>(&args[0])) ch = sr->channel;
            else ch = lingoToInt(args[0]);
            lbl = toString(args[1]);
        } else if (args.size() == 1) {
            lbl = toString(args[0]);
        }
        if (!lbl.empty() && ch >= 0 && ch < kMaxSprites) {
            flashLabels_[ch] = lbl;
            if (traceCb_) {
                traceCb_(std::string(callDepth_ * 2, ' ') + "   [FLASH] ch=" +
                         std::to_string(ch) + " -> " + lbl);
            }
        }
        return std::int32_t{1};
    }
    if (eqIC(name, "setFlashProperty")) return std::int32_t{1};
    if (eqIC(name, "getFlashProperty")) return std::int32_t{0};
    if (eqIC(name, "sendSprite") && args.size() >= 2) {
        if (auto sym = std::get_if<LingoSymbol>(&args[1])) {
            std::vector<LingoValue> sub(args.begin() + 2, args.end());
            dispatchHandler(sym->id, sub);
        }
        return std::int32_t{1};
    }
    if (eqIC(name, "checkReg") || eqIC(name, "createAndInstallMenus") ||
        eqIC(name, "sizeWindowFull") || eqIC(name, "sizeWindowRestore") ||
        eqIC(name, "doRegDialog") || eqIC(name, "alert") || eqIC(name, "forceAlert") ||
        eqIC(name, "quit") || eqIC(name, "gotoNetPage") || eqIC(name, "baSysFolder") ||
        eqIC(name, "baReadRegString") || eqIC(name, "baWriteRegString") ||
        eqIC(name, "baAdministrator") || eqIC(name, "initSound")) {
        return std::int32_t{0};
    }
    if (eqIC(name, "return")) return args.empty() ? LingoValue{LingoVoid{}} : args[0];

    if (isObjCall && !args.empty()) {
        if (auto obj = std::get_if<std::shared_ptr<LingoObject>>(&args[0]); obj && *obj) {
            LingoValue ret = LingoVoid{};
            if (dispatchHandler(symbolId, args, (*obj)->scriptChunkId, obj->get(), &ret)) return ret;
        }
    }
    if (handled) *handled = false;
    return LingoVoid{};
}

// === AOT runtime primitives called directly by generated/varmintz_aot.cpp ===
void LingoVm::aotPushZero() { ++stats_.instructionsExecuted; push(std::int32_t{0}); }
void LingoVm::aotPushInt(std::int32_t v) { ++stats_.instructionsExecuted; push(v); }
void LingoVm::aotPushLit(std::uint16_t sc, std::uint32_t litIdx) { ++stats_.instructionsExecuted; push(readLiteral(sc, litIdx)); }
void LingoVm::aotPushSymb(std::uint16_t symId) { ++stats_.instructionsExecuted; push(LingoSymbol{symId}); }
void LingoVm::aotPushArgList(std::uint8_t count, bool noRet) {
    ++stats_.instructionsExecuted;
    auto lst = std::make_shared<LingoList>();
    lst->noRet = noRet;
    lst->items.resize(count);
    for (int i = static_cast<int>(count) - 1; i >= 0; --i) lst->items[i] = pop();
    push(lst);
}
void LingoVm::aotBinOp(std::uint8_t op) {
    ++stats_.instructionsExecuted;
    LingoValue b = pop(), a = pop();
    bool flt = std::holds_alternative<double>(a) || std::holds_alternative<double>(b);
    switch (op) {
        case 0x04: flt ? push(lingoToDouble(a) * lingoToDouble(b)) : push(lingoToInt(a) * lingoToInt(b)); break;
        case 0x05: flt ? push(lingoToDouble(a) + lingoToDouble(b)) : push(lingoToInt(a) + lingoToInt(b)); break;
        case 0x06: flt ? push(lingoToDouble(a) - lingoToDouble(b)) : push(lingoToInt(a) - lingoToInt(b)); break;
        case 0x07:
            if (flt) { double d = lingoToDouble(b); push(d != 0.0 ? lingoToDouble(a) / d : 0.0); }
            else { std::int32_t d = lingoToInt(b); push(d != 0 ? lingoToInt(a) / d : 0); }
            break;
        case 0x08: { std::int32_t d = lingoToInt(b); push(d != 0 ? lingoToInt(a) % d : 0); break; }
        default: push(std::int32_t{0}); break;
    }
}
void LingoVm::aotInv() {
    ++stats_.instructionsExecuted;
    LingoValue a = pop();
    if (std::holds_alternative<double>(a)) push(-lingoToDouble(a));
    else push(-lingoToInt(a));
}
void LingoVm::aotJoinStr(bool pad) {
    ++stats_.instructionsExecuted;
    std::string b = toString(pop()), a = toString(pop());
    push(pad ? (a + " " + b) : (a + b));
}
void LingoVm::aotCmp(std::uint8_t op) {
    ++stats_.instructionsExecuted;
    LingoValue b = pop(), a = pop();
    switch (op) {
        case 0x0c: push(std::int32_t{lingoToDouble(a) < lingoToDouble(b)}); break;
        case 0x0d: push(std::int32_t{lingoToDouble(a) <= lingoToDouble(b)}); break;
        case 0x0e: push(std::int32_t{!valuesEqual(a, b)}); break;
        case 0x0f: push(std::int32_t{valuesEqual(a, b)}); break;
        case 0x10: push(std::int32_t{lingoToDouble(a) > lingoToDouble(b)}); break;
        case 0x11: push(std::int32_t{lingoToDouble(a) >= lingoToDouble(b)}); break;
        default: push(std::int32_t{0}); break;
    }
}
void LingoVm::aotLogic(std::uint8_t op) {
    ++stats_.instructionsExecuted;
    bool b = lingoTruthy(pop()), a = lingoTruthy(pop());
    push(std::int32_t{op == 0x12 ? (a && b) : (a || b)});
}
void LingoVm::aotNot() { ++stats_.instructionsExecuted; push(std::int32_t{!lingoTruthy(pop())}); }
void LingoVm::aotContainsStr() {
    ++stats_.instructionsExecuted;
    std::string sub = toLowerCopy(toString(pop())), s = toLowerCopy(toString(pop()));
    push(std::int32_t{s.find(sub) != std::string::npos});
}
void LingoVm::aotOntoSpr() { ++stats_.instructionsExecuted; (void)pop(); (void)pop(); push(std::int32_t{0}); }
void LingoVm::aotNewList() {
    ++stats_.instructionsExecuted;
    LingoValue top = pop();
    auto lst = std::make_shared<LingoList>();
    if (auto p = std::get_if<std::shared_ptr<LingoList>>(&top); p && *p) lst->items = (*p)->items;
    push(lst);
}
void LingoVm::aotNewPropList() {
    ++stats_.instructionsExecuted;
    LingoValue top = pop();
    auto pl = std::make_shared<LingoPropList>();
    if (auto p = std::get_if<std::shared_ptr<LingoList>>(&top); p && *p) {
        const auto& src = (*p)->items;
        for (std::size_t i = 0; i + 1 < src.size(); i += 2) pl->entries.emplace_back(src[i], src[i + 1]);
    }
    push(pl);
}
void LingoVm::aotGetGlobal(std::uint16_t id) { ++stats_.instructionsExecuted; push(globals_.count(id) ? globals_[id] : LingoValue{LingoVoid{}}); }
void LingoVm::aotSetGlobal(std::uint16_t id) { ++stats_.instructionsExecuted; globals_[id] = pop(); }
void LingoVm::aotGetProp(std::uint16_t id, LingoObject* selfObj) {
    ++stats_.instructionsExecuted;
    if (selfObj) {
        auto it = selfObj->props.find(gen::symbolName(id));
        push(it != selfObj->props.end() ? it->second : LingoValue{LingoVoid{}});
    } else push(properties_.count(id) ? properties_[id] : LingoValue{LingoVoid{}});
}
void LingoVm::aotSetProp(std::uint16_t id, LingoObject* selfObj) {
    ++stats_.instructionsExecuted;
    LingoValue val = pop();
    if (selfObj) selfObj->props[gen::symbolName(id)] = std::move(val);
    else properties_[id] = std::move(val);
}
void LingoVm::aotGetParam(const std::vector<LingoValue>& args, std::uint32_t idx) {
    ++stats_.instructionsExecuted;
    push(idx < args.size() ? args[idx] : LingoValue{LingoVoid{}});
}
void LingoVm::aotGetLocal(const std::vector<LingoValue>& locals, std::uint32_t idx) {
    ++stats_.instructionsExecuted;
    push(idx < locals.size() ? locals[idx] : LingoValue{LingoVoid{}});
}
void LingoVm::aotSetLocal(std::vector<LingoValue>& locals, std::uint32_t idx) {
    ++stats_.instructionsExecuted;
    if (idx < locals.size()) locals[idx] = pop();
    else (void)pop();
}
bool LingoVm::aotPopTruthy() { ++stats_.instructionsExecuted; return lingoTruthy(pop()); }
void LingoVm::aotLocalCall(std::uint16_t scriptChunkId, std::uint32_t localIdx, LingoObject* selfObj) {
    ++stats_.instructionsExecuted;
    bool noRet = false;
    std::vector<LingoValue> callArgs;
    LingoValue top = pop();
    if (auto p = std::get_if<std::shared_ptr<LingoList>>(&top); p && *p) { noRet = (*p)->noRet; callArgs = (*p)->items; }
    LingoValue ret = LingoVoid{};
    dispatchLocalAot(scriptChunkId, localIdx, callArgs, selfObj, &ret);
    if (!noRet) push(std::move(ret));
}
bool LingoVm::aotCall(std::uint16_t symId, bool isObj, std::uint16_t currentScript, LingoObject* selfObj, LingoValue* outRet) {
    ++stats_.instructionsExecuted;
    const char* cname = gen::symbolName(symId);
    bool noRet = false;
    std::vector<LingoValue> callArgs;
    LingoValue top = pop();
    if (auto p = std::get_if<std::shared_ptr<LingoList>>(&top); p && *p) { noRet = (*p)->noRet; callArgs = (*p)->items; }
    bool handled = false;
    LingoValue result = callBuiltin(symId, callArgs, isObj, currentScript, &handled);
    if (!handled) handled = dispatchHandler(symId, callArgs, isObj ? 0 : currentScript, selfObj, &result);
    if (!handled) {
        ++stats_.unresolvedCalls;
        if (traceCb_) traceCb_(std::string(callDepth_ * 2, ' ') + "?? unresolved: " + cname);
    }
    if (eqIC(cname, "return") && outRet) { *outRet = result; return true; }
    if (!noRet) push(std::move(result));
    return false;
}
void LingoVm::aotGetMovieProp(std::uint16_t symId) {
    ++stats_.instructionsExecuted;
    const char* n = gen::symbolName(symId);
    if (eqIC(n, "ticks")) push(static_cast<std::int32_t>(stats_.ticks));
    else if (eqIC(n, "timer")) push(static_cast<std::int32_t>(stats_.ticks >= timerStartTicks_ ? (stats_.ticks - timerStartTicks_) : 0));
    else if (eqIC(n, "milliSeconds")) push(static_cast<std::int32_t>(elapsedMs_));
    else if (eqIC(n, "frame")) push(static_cast<std::int32_t>(stats_.currentFrame));
    else if (eqIC(n, "frameLabel")) push(std::string(currentFrameLabel()));
    else if (eqIC(n, "mouseH")) push(static_cast<std::int32_t>(mouseX_));
    else if (eqIC(n, "mouseV")) push(static_cast<std::int32_t>(mouseY_));
    else if (eqIC(n, "mouseLoc")) push(LingoPoint{static_cast<std::int32_t>(mouseX_), static_cast<std::int32_t>(mouseY_)});
    else if (eqIC(n, "currentSpriteNum")) push(currentSpriteNum_);
    else if (eqIC(n, "keyCode")) push(lastKeyCode_);
    else if (eqIC(n, "clickOn")) push(lastClickOn_);
    else if (eqIC(n, "stageLeft")) push(std::int32_t{0});
    else if (eqIC(n, "stageTop")) push(std::int32_t{0});
    else if (eqIC(n, "stageRight")) push(static_cast<std::int32_t>(kStageWidth));
    else if (eqIC(n, "stageBottom")) push(static_cast<std::int32_t>(kStageHeight));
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
}
void LingoVm::aotSetMovieProp(std::uint16_t symId) {
    ++stats_.instructionsExecuted;
    const char* n = gen::symbolName(symId);
    LingoValue val = pop();
    if (eqIC(n, "itemDelimiter")) itemDelimiter_ = toString(val);
    else if (eqIC(n, "randomSeed")) randomSeed_ = static_cast<std::uint32_t>(lingoToInt(val));
    else if (eqIC(n, "actorList")) {
        if (auto p = std::get_if<std::shared_ptr<LingoList>>(&val); p && *p) actorList_ = *p;
    }
}
void LingoVm::aotGetObjProp(std::uint16_t symId) {
    ++stats_.instructionsExecuted;
    const char* pn = gen::symbolName(symId);
    LingoValue obj = pop();
    if (auto sr = std::get_if<LingoSpriteRef>(&obj)) {
        int ch = sr->channel;
        if (ch >= 0 && ch < kMaxSprites) {
            const auto& s = sprites_[ch];
            if (eqIC(pn, "locH")) { push(static_cast<std::int32_t>(s.x)); return; }
            if (eqIC(pn, "locV")) { push(static_cast<std::int32_t>(s.y)); return; }
            if (eqIC(pn, "locZ")) { push(s.locZ); return; }
            if (eqIC(pn, "loc"))  { push(LingoPoint{static_cast<std::int32_t>(s.x), static_cast<std::int32_t>(s.y)}); return; }
            if (eqIC(pn, "width")){ push(static_cast<std::int32_t>(s.w)); return; }
            if (eqIC(pn, "height")){ push(static_cast<std::int32_t>(s.h)); return; }
            if (eqIC(pn, "left")) { push(static_cast<std::int32_t>(s.x)); return; }
            if (eqIC(pn, "top"))  { push(static_cast<std::int32_t>(s.y)); return; }
            if (eqIC(pn, "right")){ push(static_cast<std::int32_t>(s.x + s.w)); return; }
            if (eqIC(pn, "bottom")){ push(static_cast<std::int32_t>(s.y + s.h)); return; }
            if (eqIC(pn, "visible")){ push(std::int32_t{s.visible ? 1 : 0}); return; }
            if (eqIC(pn, "flipH"))  { push(std::int32_t{s.flipH ? 1 : 0}); return; }
            if (eqIC(pn, "puppet")) { push(std::int32_t{s.puppet ? 1 : 0}); return; }
            if (eqIC(pn, "ink"))    { push(static_cast<std::int32_t>(s.ink)); return; }
            if (eqIC(pn, "blend"))  { push(static_cast<std::int32_t>(s.a * 100 / 255)); return; }
            if (eqIC(pn, "foreColor")){ push(s.foreColor); return; }
            if (eqIC(pn, "spriteNum")){ push(ch); return; }
            if (eqIC(pn, "member")) { push(LingoMemberRef{s.memberId, s.name}); return; }
        }
    } else if (auto mr = std::get_if<LingoMemberRef>(&obj)) {
        if (eqIC(pn, "number")) { push(mr->memberId); return; }
        if (eqIC(pn, "name"))   { push(mr->memberName.empty() ? ("member_" + std::to_string(mr->memberId)) : mr->memberName); return; }
        if (eqIC(pn, "text")) {
            auto it = memberTexts_.find(mr->memberId);
            push(it != memberTexts_.end() ? it->second : std::string(""));
            return;
        }
    } else if (auto lo = std::get_if<std::shared_ptr<LingoObject>>(&obj); lo && *lo) {
        auto it = (*lo)->props.find(pn);
        push(it != (*lo)->props.end() ? it->second : LingoValue{LingoVoid{}});
        return;
    } else if (auto lst = std::get_if<std::shared_ptr<LingoList>>(&obj); lst && *lst) {
        if (eqIC(pn, "count")) { push(static_cast<std::int32_t>((*lst)->items.size())); return; }
    } else if (auto pl = std::get_if<std::shared_ptr<LingoPropList>>(&obj); pl && *pl) {
        if (eqIC(pn, "count")) { push(static_cast<std::int32_t>((*pl)->entries.size())); return; }
    }
    push(LingoVoid{});
}
void LingoVm::aotSetObjProp(std::uint16_t symId) {
    ++stats_.instructionsExecuted;
    const char* pn = gen::symbolName(symId);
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
            else if (eqIC(pn, "puppet")) s.puppet = lingoTruthy(val);
            else if (eqIC(pn, "ink")) s.ink = static_cast<std::uint8_t>(lingoToInt(val));
            else if (eqIC(pn, "blend")) s.a = static_cast<std::uint8_t>(std::clamp(lingoToInt(val), 0, 100) * 255 / 100);
            else if (eqIC(pn, "foreColor")) s.foreColor = lingoToInt(val);
            else if (eqIC(pn, "name")) s.name = toString(val);
            else if (eqIC(pn, "member")) {
                if (auto mr = std::get_if<LingoMemberRef>(&val)) s.memberId = mr->memberId;
                else s.memberId = lingoToInt(val);
            }
        }
    } else if (auto mr = std::get_if<LingoMemberRef>(&obj)) {
        if (eqIC(pn, "text")) memberTexts_[mr->memberId] = toString(val);
    } else if (auto lo = std::get_if<std::shared_ptr<LingoObject>>(&obj); lo && *lo) {
        (*lo)->props[pn] = std::move(val);
    }
}
void LingoVm::aotGetChunk() {
    ++stats_.instructionsExecuted;
    // Director 8.5 stack (bottom -> top):
    // firstChar, lastChar, firstWord, lastWord, firstItem, lastItem, firstLine, lastLine, src
    std::string s = toString(pop());
    std::int32_t lastLine  = lingoToInt(pop());
    std::int32_t firstLine = lingoToInt(pop());
    std::int32_t lastItem  = lingoToInt(pop());
    std::int32_t firstItem = lingoToInt(pop());
    std::int32_t lastWord  = lingoToInt(pop());
    std::int32_t firstWord = lingoToInt(pop());
    std::int32_t lastChar  = lingoToInt(pop());
    std::int32_t firstChar = lingoToInt(pop());

    auto sliceByDelim = [](const std::string& src, const std::string& delim, std::int32_t f, std::int32_t l) -> std::string {
        if (f <= 0) return src;
        if (l <= 0) l = f;
        std::vector<std::string> parts;
        if (delim.empty()) { parts.push_back(src); }
        else {
            std::size_t pos = 0, found;
            while ((found = src.find(delim, pos)) != std::string::npos) {
                parts.push_back(src.substr(pos, found - pos));
                pos = found + delim.size();
            }
            parts.push_back(src.substr(pos));
        }
        std::int32_t n = static_cast<std::int32_t>(parts.size());
        if (f > n) return "";
        if (l > n) l = n;
        std::string out;
        for (std::int32_t i = f - 1; i < l; ++i) {
            if (!out.empty()) out += delim;
            out += parts[i];
        }
        return out;
    };

    if (firstLine > 0) {
        std::string norm;
        for (char ch : s) norm.push_back(ch == '\r' ? '\n' : ch);
        s = sliceByDelim(norm, "\n", firstLine, lastLine);
    }
    if (firstItem > 0) {
        s = sliceByDelim(s, itemDelimiter_.empty() ? "," : itemDelimiter_, firstItem, lastItem);
    }
    if (firstWord > 0) {
        std::vector<std::string> words;
        std::istringstream iss(s);
        std::string w;
        while (iss >> w) words.push_back(w);
        std::int32_t n = static_cast<std::int32_t>(words.size());
        if (firstWord > n) s.clear();
        else {
            std::int32_t l = (lastWord <= 0) ? firstWord : std::min(lastWord, n);
            std::string out;
            for (std::int32_t i = firstWord - 1; i < l; ++i) {
                if (!out.empty()) out.push_back(' ');
                out += words[i];
            }
            s = std::move(out);
        }
    }
    if (firstChar > 0) {
        std::int32_t n = static_cast<std::int32_t>(s.size());
        if (firstChar > n) s.clear();
        else {
            std::int32_t l = (lastChar <= 0) ? firstChar : std::min(lastChar, n);
            if (l < firstChar) s.clear();
            else s = s.substr(static_cast<std::size_t>(firstChar - 1), static_cast<std::size_t>(l - firstChar + 1));
        }
    }
    push(std::move(s));
}
void LingoVm::aotPeek(std::uint32_t idx) { ++stats_.instructionsExecuted; if (idx < stack_.size()) push(stack_[stack_.size() - 1 - idx]); }
void LingoVm::aotPop(std::uint32_t count) { ++stats_.instructionsExecuted; for (std::uint32_t i = 0; i < count; ++i) (void)pop(); }
void LingoVm::aotSwap() { ++stats_.instructionsExecuted; if (stack_.size() >= 2) std::swap(stack_[stack_.size() - 1], stack_[stack_.size() - 2]); }
void LingoVm::aotUnhandled(std::uint8_t /*op*/) { ++stats_.unhandledOpcodes; }

} // namespace varmintz
