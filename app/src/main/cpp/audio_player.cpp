#include "audio_player.h"
#include <cstring>

#ifdef __ANDROID__
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/log.h>
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO, "VarmintzAudio", __VA_ARGS__)
#endif

namespace varmintz {

namespace {
std::uint16_t readLE16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}
std::uint32_t readLE32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}
} // namespace

bool AudioPlayer::parseWav(const std::uint8_t* data, std::size_t size, SoundClip& out) {
    if (!data || size < 44) return false;
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) return false;

    std::size_t pos = 12;
    bool gotFmt = false;
    bool gotData = false;
    while (pos + 8 <= size) {
        const char* id = reinterpret_cast<const char*>(data + pos);
        std::uint32_t chunkSize = readLE32(data + pos + 4);
        pos += 8;
        if (pos + chunkSize > size) break;

        if (std::memcmp(id, "fmt ", 4) == 0 && chunkSize >= 16) {
            std::uint16_t audioFmt = readLE16(data + pos);
            if (audioFmt != 1) return false; // PCM only
            out.channels = readLE16(data + pos + 2);
            out.sampleRate = readLE32(data + pos + 4);
            out.bitsPerSample = readLE16(data + pos + 14);
            gotFmt = true;
        } else if (std::memcmp(id, "data", 4) == 0) {
            out.pcm.assign(data + pos, data + pos + chunkSize);
            gotData = true;
        }
        pos += chunkSize + (chunkSize & 1u);
    }
    return gotFmt && gotData && !out.pcm.empty();
}

bool AudioPlayer::init() {
#ifdef __ANDROID__
    SLObjectItf engObj = nullptr;
    if (slCreateEngine(&engObj, 0, nullptr, 0, nullptr, nullptr) != SL_RESULT_SUCCESS) return false;
    if ((*engObj)->Realize(engObj, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS) return false;

    SLEngineItf engItf = nullptr;
    if ((*engObj)->GetInterface(engObj, SL_IID_ENGINE, &engItf) != SL_RESULT_SUCCESS) return false;

    SLObjectItf mixObj = nullptr;
    if ((*engItf)->CreateOutputMix(engItf, &mixObj, 0, nullptr, nullptr) != SL_RESULT_SUCCESS) return false;
    if ((*mixObj)->Realize(mixObj, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS) return false;

    SLDataLocator_AndroidSimpleBufferQueue locBufq = {SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, 2};
    SLDataFormat_PCM formatPcm = {
        SL_DATAFORMAT_PCM, 1, SL_SAMPLINGRATE_22_05,
        SL_PCMSAMPLEFORMAT_FIXED_8, SL_PCMSAMPLEFORMAT_FIXED_8,
        SL_SPEAKER_FRONT_CENTER, SL_BYTEORDER_LITTLEENDIAN
    };
    SLDataSource audioSrc = {&locBufq, &formatPcm};
    SLDataLocator_OutputMix locOutmix = {SL_DATALOCATOR_OUTPUTMIX, mixObj};
    SLDataSink audioSnk = {&locOutmix, nullptr};

    const SLInterfaceID ids[1] = {SL_IID_BUFFERQUEUE};
    const SLboolean req[1] = {SL_BOOLEAN_TRUE};
    SLObjectItf playerObj = nullptr;
    if ((*engItf)->CreateAudioPlayer(engItf, &playerObj, &audioSrc, &audioSnk, 1, ids, req) != SL_RESULT_SUCCESS) {
        return false;
    }
    if ((*playerObj)->Realize(playerObj, SL_BOOLEAN_FALSE) != SL_RESULT_SUCCESS) return false;

    SLPlayItf playItf = nullptr;
    SLAndroidSimpleBufferQueueItf queueItf = nullptr;
    (*playerObj)->GetInterface(playerObj, SL_IID_PLAY, &playItf);
    (*playerObj)->GetInterface(playerObj, SL_IID_BUFFERQUEUE, &queueItf);
    (*playItf)->SetPlayState(playItf, SL_PLAYSTATE_PLAYING);

    engineObj_ = engObj;
    engineItf_ = engItf;
    mixObj_ = mixObj;
    playerObj_ = playerObj;
    playerPlay_ = playItf;
    playerQueue_ = queueItf;
    ALOGI("OpenSL ES audio player initialized (22050Hz PCM)");
#endif
    initialized_ = true;
    return true;
}

void AudioPlayer::shutdown() {
#ifdef __ANDROID__
    if (playerObj_) {
        auto obj = static_cast<SLObjectItf>(playerObj_);
        (*obj)->Destroy(obj);
        playerObj_ = nullptr;
    }
    if (mixObj_) {
        auto obj = static_cast<SLObjectItf>(mixObj_);
        (*obj)->Destroy(obj);
        mixObj_ = nullptr;
    }
    if (engineObj_) {
        auto obj = static_cast<SLObjectItf>(engineObj_);
        (*obj)->Destroy(obj);
        engineObj_ = nullptr;
    }
    playerPlay_ = nullptr;
    playerQueue_ = nullptr;
    engineItf_ = nullptr;
#endif
    initialized_ = false;
}

bool AudioPlayer::playPcm(const SoundClip& clip) {
    if (!initialized_ || clip.pcm.empty()) return false;
#ifdef __ANDROID__
    if (playerQueue_) {
        auto q = static_cast<SLAndroidSimpleBufferQueueItf>(playerQueue_);
        return (*q)->Enqueue(q, clip.pcm.data(), static_cast<SLuint32>(clip.pcm.size())) == SL_RESULT_SUCCESS;
    }
    return false;
#else
    return true;
#endif
}

bool AudioPlayer::playWavMemory(const std::uint8_t* data, std::size_t size) {
    SoundClip clip;
    if (!parseWav(data, size, clip)) return false;
    return playPcm(clip);
}

} // namespace varmintz
