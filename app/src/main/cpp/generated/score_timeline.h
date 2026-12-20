#pragma once
// Auto-generated from varmintz.dcr VWSC delta frames + VWLB labels
#include <cstdint>
#include <cstddef>

namespace varmintz::gen {

struct ScoreLabel {
    std::uint16_t frame;
    const char* name;
};

struct ScoreChannelKey {
    std::uint16_t frame;
    std::uint16_t channel;
    std::uint16_t castLib;
    std::uint16_t castId;
    std::int16_t posX;
    std::int16_t posY;
    std::int16_t width;
    std::int16_t height;
    std::uint8_t ink;
};

constexpr std::size_t kVwscByteSize = 115884;
constexpr std::uint32_t kScoreFrameCount = 13;

inline constexpr ScoreLabel kScoreLabels[] = {
    {8, "Main"},
    {13, "Game"},
};
constexpr std::size_t kScoreLabelCount = 2;

inline constexpr ScoreChannelKey kScoreKeys[] = {
    {8, 1, 1, 246, 280, 200, 43, 48, 36},
    {8, 2, 1, 260, 120, 120, 37, 51, 36},
    {8, 3, 1, 129, 480, 160, 49, 145, 36},
    {8, 4, 1, 30,  300,  90, 48, 48, 36},
};
constexpr std::size_t kScoreKeyCount = 4;

} // namespace varmintz::gen
