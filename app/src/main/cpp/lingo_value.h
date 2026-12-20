#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace varmintz {

struct LingoVoid {};

struct LingoSymbol {
    std::uint16_t id = 0;
};

struct LingoSpriteRef {
    std::int32_t channel = 0;
};

struct LingoMemberRef {
    std::int32_t memberId = 0;
    std::string memberName;
};

struct LingoScriptRef {
    std::uint16_t scriptChunkId = 0;
    std::string scriptName;
};

struct LingoPoint {
    std::int32_t x = 0;
    std::int32_t y = 0;
};

struct LingoRect {
    std::int32_t left = 0;
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
};

struct LingoList;
struct LingoPropList;
struct LingoObject;

using LingoValue = std::variant<
    LingoVoid,
    std::int32_t,
    double,
    std::string,
    LingoSymbol,
    LingoSpriteRef,
    LingoMemberRef,
    LingoScriptRef,
    LingoPoint,
    LingoRect,
    std::shared_ptr<LingoList>,
    std::shared_ptr<LingoPropList>,
    std::shared_ptr<LingoObject>
>;

struct LingoList {
    std::vector<LingoValue> items;
    bool noRet = false; // set by kOpPushArgListNoRet
};

struct LingoPropList {
    std::vector<std::pair<LingoValue, LingoValue>> entries;
};

struct LingoObject {
    std::uint16_t scriptChunkId = 0;
    std::unordered_map<std::string, LingoValue> props;
};

inline bool lingoTruthy(const LingoValue& v) {
    if (auto p = std::get_if<std::int32_t>(&v)) return *p != 0;
    if (auto p = std::get_if<double>(&v)) return *p != 0.0;
    if (auto p = std::get_if<std::string>(&v)) return !p->empty();
    if (std::holds_alternative<LingoVoid>(v)) return false;
    return true;
}

inline std::int32_t lingoToInt(const LingoValue& v) {
    if (auto p = std::get_if<std::int32_t>(&v)) return *p;
    if (auto p = std::get_if<double>(&v)) return static_cast<std::int32_t>(*p);
    if (auto p = std::get_if<LingoSpriteRef>(&v)) return p->channel;
    if (auto p = std::get_if<LingoMemberRef>(&v)) return p->memberId;
    if (auto p = std::get_if<std::string>(&v)) {
        try { return std::stoi(*p); } catch (...) { return 0; }
    }
    return 0;
}

inline double lingoToDouble(const LingoValue& v) {
    if (auto p = std::get_if<double>(&v)) return *p;
    if (auto p = std::get_if<std::int32_t>(&v)) return static_cast<double>(*p);
    if (auto p = std::get_if<std::string>(&v)) {
        try { return std::stod(*p); } catch (...) { return 0.0; }
    }
    return 0.0;
}

} // namespace varmintz
