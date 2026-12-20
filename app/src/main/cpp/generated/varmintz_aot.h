#pragma once
// Auto-generated AOT static recompilation table for all 402 Lscr handlers.
#include <cstddef>
#include <cstdint>
#include <vector>
#include "../lingo_value.h"

namespace varmintz {
class LingoVm;
}

namespace varmintz::aot {

using AotHandlerFn = void(*)(LingoVm& vm, std::vector<LingoValue>& locals, const std::vector<LingoValue>& args, LingoObject* selfObj, LingoValue* outRet);

struct AotHandlerEntry {
    std::uint16_t scriptChunkId;
    std::uint16_t localIndex;
    std::uint16_t nameId;
    AotHandlerFn fn;
};

inline constexpr std::size_t kAotHandlerCount = 402;
extern const AotHandlerEntry kAotHandlers[];

} // namespace varmintz::aot
