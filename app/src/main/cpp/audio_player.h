#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace varmintz {

struct SoundClip {
    std::uint32_t sampleRate = 22050;
    std::uint16_t channels = 1;
    std::uint16_t bitsPerSample = 8;
    std::vector<std::uint8_t> pcm;
};

class AudioPlayer {
public:
    bool init();
    void shutdown();
    bool playPcm(const SoundClip& clip);
    bool playWavMemory(const std::uint8_t* data, std::size_t size);
    bool isInitialized() const { return initialized_; }

    static bool parseWav(const std::uint8_t* data, std::size_t size, SoundClip& out);

private:
    bool initialized_ = false;
#ifdef __ANDROID__
    const void* engineObj_ = nullptr;
    const void* engineItf_ = nullptr;
    const void* mixObj_ = nullptr;
    const void* playerObj_ = nullptr;
    const void* playerPlay_ = nullptr;
    const void* playerQueue_ = nullptr;
#endif
};

} // namespace varmintz
