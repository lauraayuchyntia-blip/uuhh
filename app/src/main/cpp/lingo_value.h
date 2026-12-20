#pragma once
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace varmintz {

struct LingoVoid {};

struct LingoSymbol {
    std::uint16_t id = 0;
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

using LingoValue = std::variant<
    LingoVoid,
    std::int32_t,
    double,
    std::string,
    LingoSymbol,
    LingoPoint,
    LingoRect
>;

} // namespace varmintz
