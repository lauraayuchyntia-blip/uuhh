#include "game_engine.h"
#include "gles3_renderer.h"
#include "lingo_vm.h"
#include "touch_controls.h"
#include "audio_player.h"
#include "bitmap_font.h"
#include "generated/asset_index.h"
#include "generated/audio_index.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <algorithm>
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
    varmintz::GameEngine game;
    varmintz::Gles3Renderer renderer;
    varmintz::TouchControls controls;
    varmintz::AudioPlayer audio;
    std::unordered_map<int, TexAsset> texCache;
    std::vector<std::vector<std::uint8_t>> sfxBank;
    std::vector<varmintz::RenderQuad> renderList;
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

TexAsset getOrLoadAsset(Engine* engine, int assetIndex) {
    constexpr std::size_t kCount = sizeof(varmintz::gen::kSpriteAssets) / sizeof(varmintz::gen::kSpriteAssets[0]);
    if (assetIndex < 0 || static_cast<std::size_t>(assetIndex) >= kCount) return {};
    auto it = engine->texCache.find(assetIndex);
    if (it != engine->texCache.end()) return it->second;

    TexAsset t{};
    AAssetManager* mgr = engine->app->activity->assetManager;
    const auto& e = varmintz::gen::kSpriteAssets[assetIndex];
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
    engine->texCache[assetIndex] = t;
    return t;
}

void playSfxIndex(Engine* engine, std::size_t idx) {
    if (idx < engine->sfxBank.size() && !engine->sfxBank[idx].empty()) {
        engine->audio.playWavMemory(engine->sfxBank[idx].data(), engine->sfxBank[idx].size());
    }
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

    // Preload compact SFX bank from extracted WAV clips.
    AAssetManager* mgr = engine->app->activity->assetManager;
    engine->sfxBank.clear();
    const std::size_t preloadCount = std::min<std::size_t>(varmintz::gen::kAudioAssetCount, 8u);
    engine->sfxBank.reserve(preloadCount);
    for (std::size_t i = 0; i < preloadCount; ++i) {
        engine->sfxBank.push_back(readAssetBytes(mgr, varmintz::gen::kAudioAssets[i].assetPath));
    }

    engine->game.setSfxCallback([engine](varmintz::SfxEvent ev) {
        if (engine->sfxBank.empty()) return;
        std::size_t idx = static_cast<std::size_t>(ev) % engine->sfxBank.size();
        playSfxIndex(engine, idx);
    });

    engine->vm.setSoundCallback([engine](std::uint16_t idx) {
        playSfxIndex(engine, idx);
    });

    engine->ready = true;
    LOGI("EGL ready (%dx%d), levels=%zu, sprites=%zu, sfxPreloaded=%zu",
         w, h, engine->game.totalLevels(),
         sizeof(varmintz::gen::kSpriteAssets) / sizeof(varmintz::gen::kSpriteAssets[0]),
         engine->sfxBank.size());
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
            int keyCode = varmintz::TouchControls::toAndroidKeyCode(btn);
            engine->game.onKeyEvent(keyCode, down);
            engine->vm.onKeyEvent(keyCode, down);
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
            }
            return 1;
        }

        bool isDown = (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN);
        int pid = AMotionEvent_getPointerId(event, pIdx);
        float sx = AMotionEvent_getX(event, pIdx);
        float sy = AMotionEvent_getY(event, pIdx);

        auto res = engine->controls.handlePointer(pid, sx, sy, isDown, false);
        if (res.changedMask) emitMaskChanges(engine, res.pressedMask, res.changedMask);
        if (!res.consumed && isDown) {
            float stX = 0.0f, stY = 0.0f;
            engine->renderer.screenToStage(sx, sy, stX, stY);
            engine->game.onTap(stX, stY);
        }
        return 1;
    }
    if (type == AINPUT_EVENT_TYPE_KEY) {
        int32_t action = AKeyEvent_getAction(event);
        int32_t key = AKeyEvent_getKeyCode(event);
        bool down = (action == AKEY_EVENT_ACTION_DOWN);
        engine->game.onKeyEvent(key, down);
        engine->vm.onKeyEvent(key, down);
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
    engine.game.init();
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

            engine.game.step(dt);
            engine.game.buildRenderList(engine.renderList);
            std::stable_sort(engine.renderList.begin(), engine.renderList.end(),
                             [](const varmintz::RenderQuad& a, const varmintz::RenderQuad& b) {
                                 return a.z < b.z;
                             });

            engine.renderer.beginFrame();
            for (const auto& q : engine.renderList) {
                if (q.assetIndex < 0) {
                    engine.renderer.drawSolidRect(q.x, q.y, q.w, q.h, q.r, q.g, q.b, q.a);
                } else {
                    TexAsset tex = getOrLoadAsset(&engine, q.assetIndex);
                    if (tex.id) {
                        engine.renderer.drawTexturedSprite(tex.id, q.x, q.y, q.w, q.h,
                                                           q.a, q.flipH, q.whiteKey);
                    }
                }
            }
            // Render crisp 5x7 bitmap HUD & state card text
            {
                std::string hudLeft = "LVL " + std::to_string(engine.game.currentLevel() + 1) +
                                      "/" + std::to_string(engine.game.totalLevels());
                std::string hudMid = "SCR " + std::to_string(engine.game.score()) +
                                     "  EGG " + std::to_string(engine.game.eggsCollected()) +
                                     "/" + std::to_string(engine.game.eggsTotal());
                varmintz::drawBitmapText(engine.renderer, hudLeft, 102.0f, 9.0f, 1.4f, 0.92f, 0.94f, 0.96f, 0.95f);
                varmintz::drawBitmapText(engine.renderer, hudMid, 180.0f, 20.0f, 1.0f, 0.80f, 0.85f, 0.90f, 0.85f);

                auto st = engine.game.state();
                if (st == varmintz::GameState::Title) {
                    varmintz::drawBitmapTextCentered(engine.renderer, "VARMINTZ", 320.0f, 186.0f, 4.0f, 0.95f, 0.97f, 0.98f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "60 LEVELS", 320.0f, 224.0f, 1.8f, 0.78f, 0.84f, 0.88f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "TAP TO START", 320.0f, 261.0f, 2.0f, 0.08f, 0.14f, 0.10f);
                } else if (st == varmintz::GameState::Paused) {
                    varmintz::drawBitmapTextCentered(engine.renderer, "PAUSED", 320.0f, 204.0f, 3.4f, 0.95f, 0.97f, 0.98f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "PAUSE TO RESUME", 320.0f, 261.0f, 1.6f, 0.08f, 0.14f, 0.10f);
                } else if (st == varmintz::GameState::LevelClear) {
                    varmintz::drawBitmapTextCentered(engine.renderer, "LEVEL CLEAR", 320.0f, 198.0f, 3.0f, 0.95f, 0.97f, 0.98f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "NEXT LEVEL", 320.0f, 261.0f, 2.0f, 0.08f, 0.14f, 0.10f);
                } else if (st == varmintz::GameState::GameOver) {
                    varmintz::drawBitmapTextCentered(engine.renderer, "GAME OVER", 320.0f, 192.0f, 3.2f, 0.98f, 0.92f, 0.92f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "SCR " + std::to_string(engine.game.score()), 320.0f, 226.0f, 1.8f, 0.92f, 0.82f, 0.82f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "TAP TO RETRY", 320.0f, 261.0f, 2.0f, 0.08f, 0.14f, 0.10f);
                } else if (st == varmintz::GameState::Victory) {
                    varmintz::drawBitmapTextCentered(engine.renderer, "VICTORY", 320.0f, 192.0f, 3.6f, 0.95f, 0.98f, 0.92f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "ALL 60 CLEARED", 320.0f, 226.0f, 1.8f, 0.86f, 0.94f, 0.86f);
                    varmintz::drawBitmapTextCentered(engine.renderer, "TAP TO REPLAY", 320.0f, 261.0f, 1.8f, 0.08f, 0.14f, 0.10f);
                }
            }
            engine.renderer.drawControls(&engine.controls);
            eglSwapBuffers(engine.display, engine.surface);
        }
    }
}
