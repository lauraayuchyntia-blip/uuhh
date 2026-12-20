#include "gles3_renderer.h"
#include "lingo_vm.h"
#include "touch_controls.h"
#include "audio_player.h"
#include "generated/asset_index.h"
#include "generated/audio_index.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "VarmintzNative", __VA_ARGS__)

namespace {

struct TexAsset {
    GLuint id = 0;
    int w = 0;
    int h = 0;
};

struct Engine {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    bool ready = false;
    varmintz::LingoVm vm;
    varmintz::Gles3Renderer renderer;
    varmintz::TouchControls controls;
    varmintz::AudioPlayer audio;
    std::unordered_map<int, TexAsset> texCache;
    std::vector<std::uint8_t> sfxAction;
    std::vector<std::uint8_t> sfxMove;
    std::chrono::steady_clock::time_point lastTime = std::chrono::steady_clock::now();
};

std::vector<std::uint8_t> readAssetBytes(AAssetManager* mgr, const char* path) {
    if (!mgr || !path) return {};
    AAsset* asset = AAssetManager_open(mgr, path, AASSET_MODE_BUFFER);
    if (!asset) return {};
    off_t len = AAsset_getLength(asset);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(len));
    if (len > 0) AAsset_read(asset, buf.data(), static_cast<std::size_t>(len));
    AAsset_close(asset);
    return buf;
}

TexAsset getOrLoadSprite(Engine* engine, int castId) {
    if (castId <= 0) return {};
    auto it = engine->texCache.find(castId);
    if (it != engine->texCache.end()) return it->second;

    TexAsset t{};
    AAssetManager* mgr = engine->app->activity->assetManager;
    for (std::size_t i = 0; i < varmintz::gen::kSpriteAssetCount; ++i) {
        const auto& e = varmintz::gen::kSpriteAssets[i];
        if (e.castId == castId) {
            auto raw = readAssetBytes(mgr, e.assetPath);
            if (raw.size() >= 8) {
                std::uint32_t w = 0, h = 0;
                std::memcpy(&w, raw.data(), 4);
                std::memcpy(&h, raw.data() + 4, 4);
                std::size_t need = 8u + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
                if (w > 0 && h > 0 && raw.size() >= need) {
                    t.id = engine->renderer.uploadTextureRGBA(static_cast<int>(w), static_cast<int>(h), raw.data() + 8);
                    t.w = static_cast<int>(w);
                    t.h = static_cast<int>(h);
                }
            }
            break;
        }
    }
    engine->texCache[castId] = t;
    return t;
}

bool initDisplay(Engine* engine) {
    const EGLint attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_BLUE_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};

    engine->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(engine->display, nullptr, nullptr);

    EGLConfig config;
    EGLint numConfigs = 0;
    eglChooseConfig(engine->display, attribs, &config, 1, &numConfigs);
    if (numConfigs <= 0) return false;

    EGLint format = 0;
    eglGetConfigAttrib(engine->display, config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(engine->app->window, 0, 0, format);

    engine->surface = eglCreateWindowSurface(engine->display, config, engine->app->window, nullptr);
    engine->context = eglCreateContext(engine->display, config, EGL_NO_CONTEXT, ctxAttribs);
    if (eglMakeCurrent(engine->display, engine->surface, engine->surface, engine->context) == EGL_FALSE) {
        return false;
    }

    EGLint w = 0, h = 0;
    eglQuerySurface(engine->display, engine->surface, EGL_WIDTH, &w);
    eglQuerySurface(engine->display, engine->surface, EGL_HEIGHT, &h);
    engine->renderer.init();
    engine->renderer.resize(w, h);
    engine->controls.layout(w, h);
    engine->audio.init();

    AAssetManager* mgr = engine->app->activity->assetManager;
    if (varmintz::gen::kAudioAssetCount > 0) {
        engine->sfxAction = readAssetBytes(mgr, varmintz::gen::kAudioAssets[0].assetPath);
    }
    if (varmintz::gen::kAudioAssetCount > 1) {
        engine->sfxMove = readAssetBytes(mgr, varmintz::gen::kAudioAssets[1].assetPath);
    }

    engine->vm.setSoundCallback([engine, mgr](std::uint16_t idx) {
        if (idx < varmintz::gen::kAudioAssetCount) {
            auto wav = readAssetBytes(mgr, varmintz::gen::kAudioAssets[idx].assetPath);
            if (!wav.empty()) engine->audio.playWavMemory(wav.data(), wav.size());
        }
    });

    engine->ready = true;
    LOGI("EGL ready (%dx%d), spritesIndex=%zu, audioIndex=%zu, symbols=%zu handlers=%zu",
         w, h, varmintz::gen::kSpriteAssetCount, varmintz::gen::kAudioAssetCount,
         engine->vm.stats().symbolsLoaded, engine->vm.stats().handlersLoaded);
    return true;
}

void termDisplay(Engine* engine) {
    engine->ready = false;
    for (auto& kv : engine->texCache) {
        if (kv.second.id) engine->renderer.deleteTexture(kv.second.id);
    }
    engine->texCache.clear();
    engine->audio.shutdown();
    engine->renderer.shutdown();
    if (engine->display != EGL_NO_DISPLAY) {
        eglMakeCurrent(engine->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (engine->context != EGL_NO_CONTEXT) eglDestroyContext(engine->display, engine->context);
        if (engine->surface != EGL_NO_SURFACE) eglDestroySurface(engine->display, engine->surface);
        eglTerminate(engine->display);
    }
    engine->display = EGL_NO_DISPLAY;
    engine->context = EGL_NO_CONTEXT;
    engine->surface = EGL_NO_SURFACE;
}

void emitMaskChanges(Engine* engine, std::uint8_t pressedMask, std::uint8_t changedMask) {
    for (int i = 0; i < static_cast<int>(varmintz::VirtualButton::Count); ++i) {
        std::uint8_t bit = static_cast<std::uint8_t>(1u << i);
        if (changedMask & bit) {
            bool down = (pressedMask & bit) != 0;
            auto btn = static_cast<varmintz::VirtualButton>(i);
            engine->vm.onKeyEvent(varmintz::TouchControls::toAndroidKeyCode(btn), down);
            if (down) {
                if (btn == varmintz::VirtualButton::Action && !engine->sfxAction.empty()) {
                    engine->audio.playWavMemory(engine->sfxAction.data(), engine->sfxAction.size());
                } else if (!engine->sfxMove.empty() && btn != varmintz::VirtualButton::Pause) {
                    engine->audio.playWavMemory(engine->sfxMove.data(), engine->sfxMove.size());
                }
            }
        }
    }
}

int32_t handleInput(android_app* app, AInputEvent* event) {
    auto* engine = static_cast<Engine*>(app->userData);
    int32_t type = AInputEvent_getType(event);
    if (type == AINPUT_EVENT_TYPE_MOTION) {
        int32_t actionRaw = AMotionEvent_getAction(event);
        int32_t action = actionRaw & AMOTION_EVENT_ACTION_MASK;
        int32_t pIdx = (actionRaw & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                       >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;

        if (action == AMOTION_EVENT_ACTION_MOVE) {
            int32_t count = AMotionEvent_getPointerCount(event);
            for (int32_t i = 0; i < count; ++i) {
                int pid = AMotionEvent_getPointerId(event, i);
                float sx = AMotionEvent_getX(event, i);
                float sy = AMotionEvent_getY(event, i);
                auto res = engine->controls.handlePointer(pid, sx, sy, false, true);
                if (res.changedMask) emitMaskChanges(engine, res.pressedMask, res.changedMask);
                if (!res.consumed) {
                    float stX = 0.0f, stY = 0.0f;
                    engine->renderer.screenToStage(sx, sy, stX, stY);
                    engine->vm.onPointerMove(stX, stY);
                }
            }
            return 1;
        }

        bool isDown = (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN);
        bool isUp = (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_POINTER_UP ||
                     action == AMOTION_EVENT_ACTION_CANCEL);
        int pid = AMotionEvent_getPointerId(event, pIdx);
        float sx = AMotionEvent_getX(event, pIdx);
        float sy = AMotionEvent_getY(event, pIdx);

        auto res = engine->controls.handlePointer(pid, sx, sy, isDown, false);
        if (res.changedMask) emitMaskChanges(engine, res.pressedMask, res.changedMask);
        if (!res.consumed) {
            float stX = 0.0f, stY = 0.0f;
            engine->renderer.screenToStage(sx, sy, stX, stY);
            if (isDown) engine->vm.onPointerDown(stX, stY);
            else if (isUp) engine->vm.onPointerUp(stX, stY);
        }
        return 1;
    }
    if (type == AINPUT_EVENT_TYPE_KEY) {
        int32_t action = AKeyEvent_getAction(event);
        int32_t key = AKeyEvent_getKeyCode(event);
        engine->vm.onKeyEvent(key, action == AKEY_EVENT_ACTION_DOWN);
        return 0;
    }
    return 0;
}

void handleCmd(android_app* app, int32_t cmd) {
    auto* engine = static_cast<Engine*>(app->userData);
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window != nullptr) initDisplay(engine);
            break;
        case APP_CMD_TERM_WINDOW:
            termDisplay(engine);
            break;
        default:
            break;
    }
}

} // namespace

void android_main(android_app* state) {
    Engine engine;
    engine.app = state;
    engine.vm.init();
    state->userData = &engine;
    state->onAppCmd = handleCmd;
    state->onInputEvent = handleInput;

    while (true) {
        int events = 0;
        android_poll_source* source = nullptr;
        while (ALooper_pollAll(engine.ready ? 0 : -1, nullptr, &events, reinterpret_cast<void**>(&source)) >= 0) {
            if (source) source->process(state, source);
            if (state->destroyRequested != 0) {
                termDisplay(&engine);
                return;
            }
        }
        if (engine.ready) {
            auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - engine.lastTime).count();
            engine.lastTime = now;
            engine.vm.stepFrame(dt);

            engine.renderer.render(engine.vm.sprites(), &engine.controls);
            for (const auto& s : engine.vm.sprites()) {
                if (!s.visible || s.memberId <= 0) continue;
                TexAsset tex = getOrLoadSprite(&engine, s.memberId);
                if (tex.id) {
                    engine.renderer.drawTexturedSprite(
                        tex.id, s.x, s.y,
                        static_cast<float>(tex.w) * 1.4f,
                        static_cast<float>(tex.h) * 1.4f,
                        s.a / 255.0f);
                }
            }
            eglSwapBuffers(engine.display, engine.surface);
        }
    }
}
