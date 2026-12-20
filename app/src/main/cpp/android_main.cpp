#include "gles3_renderer.h"
#include "hud_text.h"
#include "lingo_vm.h"
#include "touch_controls.h"
#include "audio_player.h"
#include "generated/asset_index.h"
#include "generated/audio_index.h"
#include "generated/flash_assets.h"
#include "generated/world_text_index.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/asset_manager.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "VarmintzAOT", __VA_ARGS__)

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
    bool vmInitialized = false;
    bool gameMenuOpen = false;
    varmintz::LingoVm vm;
    varmintz::Gles3Renderer renderer;
    varmintz::TouchControls controls;
    varmintz::AudioPlayer audio;
    std::unordered_map<int, TexAsset> texCache;
    std::unordered_map<std::string, TexAsset> flashCache;
    std::vector<std::vector<std::uint8_t>> sfxBank;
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
    constexpr std::size_t kCount = sizeof(varmintz::gen::kSpriteAssets) / sizeof(varmintz::gen::kSpriteAssets[0]);
    for (std::size_t i = 0; i < kCount; ++i) {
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

TexAsset getOrLoadFlash(Engine* engine, const char* key) {
    if (!key || !*key) return {};
    auto it = engine->flashCache.find(key);
    if (it != engine->flashCache.end()) return it->second;

    TexAsset t{};
    AAssetManager* mgr = engine->app->activity->assetManager;
    for (std::size_t i = 0; i < varmintz::gen::kFlashAssetCount; ++i) {
        const auto& e = varmintz::gen::kFlashAssets[i];
        if (std::strcmp(e.key, key) == 0) {
            auto raw = readAssetBytes(mgr, e.assetPath);
            std::size_t need = static_cast<std::size_t>(e.width) * static_cast<std::size_t>(e.height) * 4u;
            if (raw.size() >= need) {
                t.id = engine->renderer.uploadTextureRGBA(e.width, e.height, raw.data());
                t.w = e.width;
                t.h = e.height;
            }
            break;
        }
    }
    engine->flashCache[key] = t;
    return t;
}

bool hitRect(float x, float y, float x0, float y0, float x1, float y1) {
    return x >= x0 && x <= x1 && y >= y0 && y <= y1;
}

bool handleMenuTap(Engine* engine, float stX, float stY) {
    if (engine->gameMenuOpen) {
        if (hitRect(stX, stY, 556.0f, 443.0f, 635.0f, 476.0f)) { // DONE
            engine->gameMenuOpen = false;
            return true;
        }
        if (hitRect(stX, stY, 185.0f, 165.0f, 340.0f, 200.0f)) { // MUSIC toggle
            engine->vm.dispatchNamed("flashSound");
            return true;
        }
        if (hitRect(stX, stY, 185.0f, 200.0f, 360.0f, 232.0f)) { // SOUND FX toggle
            engine->vm.dispatchNamed("flashSound");
            return true;
        }
        if (hitRect(stX, stY, 226.0f, 295.0f, 414.0f, 339.0f)) { // HOW TO PLAY
            engine->vm.dispatchNamed("flashSound");
            return true;
        }
        if (hitRect(stX, stY, 226.0f, 343.0f, 414.0f, 386.0f)) { // EXIT GAME
            engine->gameMenuOpen = false;
            engine->vm.goToFrame(8);
            return true;
        }
        return true;
    }
    if (engine->vm.stats().currentFrame == 8) {
        if (hitRect(stX, stY, 225.0f, 278.0f, 415.0f, 321.0f)) { // NEW GAME -> AOT script 401::newGame + begin
            engine->vm.dispatchNamed("newGame");
            engine->vm.dispatchAllNamed("begin");
            return true;
        }
        if (hitRect(stX, stY, 225.0f, 322.0f, 415.0f, 365.0f)) { // RESUME -> AOT script 401::loadGame
            engine->vm.dispatchNamed("loadGame");
            return true;
        }
        if (hitRect(stX, stY, 12.0f, 441.0f, 96.0f, 474.0f)) { // MENU -> AOT script 401::showGameMenu
            engine->gameMenuOpen = true;
            engine->vm.dispatchNamed("showGameMenu");
            return true;
        }
    }
    return false;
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
    engine->sfxBank.clear();
    const std::size_t preloadCount = std::min<std::size_t>(varmintz::gen::kAudioAssetCount, 12u);
    engine->sfxBank.reserve(preloadCount);
    for (std::size_t i = 0; i < preloadCount; ++i) {
        engine->sfxBank.push_back(readAssetBytes(mgr, varmintz::gen::kAudioAssets[i].assetPath));
    }

    engine->vm.setSoundCallback([engine](std::uint16_t idx) {
        if (!engine->sfxBank.empty()) {
            const auto& wav = engine->sfxBank[idx % engine->sfxBank.size()];
            if (!wav.empty()) engine->audio.playWavMemory(wav.data(), wav.size());
        }
    });

    if (!engine->vmInitialized) {
        for (std::size_t i = 0; i < varmintz::gen::kWorldTextCount; ++i) {
            const auto& wt = varmintz::gen::kWorldTexts[i];
            auto bytes = readAssetBytes(mgr, wt.assetPath);
            if (!bytes.empty()) {
                engine->vm.setMemberText(wt.memberId, std::string(bytes.begin(), bytes.end()));
            }
        }
        engine->vm.init();
        engine->vmInitialized = true;
    }

    engine->ready = true;
    LOGI("AOT EGL ready (%dx%d), aotHandlers=%zu, dispatched=%llu, frame=%u",
         w, h, engine->vm.stats().handlersLoaded,
         static_cast<unsigned long long>(engine->vm.stats().handlersDispatched),
         engine->vm.stats().currentFrame);
    return true;
}

void termDisplay(Engine* engine) {
    engine->ready = false;
    for (auto& kv : engine->texCache) {
        if (kv.second.id) engine->renderer.deleteTexture(kv.second.id);
    }
    engine->texCache.clear();
    for (auto& kv : engine->flashCache) {
        if (kv.second.id) engine->renderer.deleteTexture(kv.second.id);
    }
    engine->flashCache.clear();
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
            if (isDown) {
                if (!handleMenuTap(engine, stX, stY)) {
                    engine->vm.onPointerDown(stX, stY);
                }
            } else if (isUp) {
                engine->vm.onPointerUp(stX, stY);
            }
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

void renderSpriteSlot(Engine* engine, const varmintz::SpriteSlot* s) {
    // Skip 503 dummy 1x1 transparent placeholder slots (rac-art member 8) until AOT assigns a real member.
    if (s->memberId == 8 && !s->puppet) return;
    if (s->memberId <= 0) {
        engine->renderer.drawSolidRect(
            s->x, s->y, s->w, s->h,
            s->r / 255.0f, s->g / 255.0f, s->b / 255.0f, s->a / 255.0f);
        return;
    }
    // Map Director castLib 2 (rac-art) SWF slots to genuine rasterized SWF textures,
    // driven directly by LingoVm::flashLabel() emitted by AOT handlers.
    const char* flashKey = nullptr;
    bool whiteKey = (s->ink != 0);
    auto matchFlashKey = [](const std::string& raw, const char* fallback) -> const char* {
        if (raw.empty()) return fallback;
        std::size_t colon = raw.rfind(':');
        std::string tok = (colon != std::string::npos) ? raw.substr(colon + 1) : raw;
        for (std::size_t i = 0; i < varmintz::gen::kFlashAssetCount; ++i) {
            if (tok == varmintz::gen::kFlashAssets[i].key) return varmintz::gen::kFlashAssets[i].key;
        }
        return fallback;
    };
    if (s->name == "cast2_21") {
        flashKey = engine->gameMenuOpen ? "game_menu" : matchFlashKey(engine->vm.flashLabel(1), "main");
        whiteKey = false;
    } else if (s->name == "cast2_1") {
        flashKey = "1";
        whiteKey = false;
    } else if (s->name == "cast2_11") {
        flashKey = matchFlashKey(engine->vm.flashLabel(3), "r1");
        whiteKey = false;
    } else if (s->name == "cast2_31") {
        flashKey = matchFlashKey(engine->vm.flashLabel(5), "world1");
        whiteKey = false;
    } else if (s->name == "cast2_25") {
        flashKey = "levelUp";
        whiteKey = false;
    } else if (s->name == "cast2_2" || s->name == "cast2_12" || s->name == "cast2_14" ||
               s->name == "cast2_15" || s->name == "cast2_3") {
        // SWF-only helper / desktop mouse arrow / dynamic text HUD slots (no BITD texture).
        return;
    }
    if (flashKey) {
        TexAsset tex = getOrLoadFlash(engine, flashKey);
        if (tex.id) {
            engine->renderer.drawTexturedSprite(
                tex.id, s->x, s->y, s->w, s->h,
                s->a / 255.0f, s->flipH, whiteKey);
        }
        return;
    }
    TexAsset tex = getOrLoadSprite(engine, s->memberId);
    if (tex.id) {
        engine->renderer.drawTexturedSprite(
            tex.id, s->x, s->y,
            static_cast<float>(tex.w),
            static_cast<float>(tex.h),
            s->a / 255.0f, s->flipH, whiteKey);
    }
}


void drawHudBar(Engine* engine) {
    if (engine->gameMenuOpen || engine->vm.stats().currentFrame < 13u) return;
    // Top 640x35 HUD strip matching Director ch=6 (InGame_scorestuff2F).
    engine->renderer.drawSolidRect(0.0f, 0.0f, 640.0f, 35.0f, 0.04f, 0.08f, 0.14f, 0.85f);
    auto valOr = [engine](const char* key, const char* fallback) {
        std::string v = engine->vm.flashVar(key);
        return v.empty() ? std::string(fallback) : v;
    };
    varmintz::drawHudText(engine->renderer, "LVL:" + valOr("levelnum", "1"),
                          12.0f, 10.0f, 2.0f, 1.0f, 0.92f, 0.35f);
    varmintz::drawHudText(engine->renderer, "EGG:" + valOr("eggsnum", "0"),
                          108.0f, 10.0f, 2.0f, 1.0f, 0.96f, 0.72f);
    varmintz::drawHudText(engine->renderer, "SCORE:" + valOr("score_font", "0"),
                          206.0f, 10.0f, 2.0f, 1.0f, 1.0f, 1.0f);
    varmintz::drawHudText(engine->renderer, "HI:" + valOr("highscore_font", "0"),
                          388.0f, 10.0f, 2.0f, 0.65f, 0.90f, 1.0f);
    varmintz::drawHudText(engine->renderer, "LIVES:" + valOr("livesnum", "3"),
                          532.0f, 10.0f, 2.0f, 1.0f, 0.55f, 0.45f);
}
} // namespace

void android_main(android_app* state) {
    Engine engine;
    engine.app = state;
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

            engine.renderer.beginFrame();
            std::vector<const varmintz::SpriteSlot*> order;
            order.reserve(engine.vm.sprites().size());
            for (const auto& s : engine.vm.sprites()) {
                if (s.visible) order.push_back(&s);
            }
            std::stable_sort(order.begin(), order.end(), [](const auto* a, const auto* b) {
                return a->locZ < b->locZ;
            });
            for (const auto* s : order) renderSpriteSlot(&engine, s);
            drawHudBar(&engine);
            if (engine.gameMenuOpen) {
                TexAsset menu = getOrLoadFlash(&engine, "game_menu");
                if (menu.id) {
                    engine.renderer.drawTexturedSprite(menu.id, 0.0f, 0.0f, 640.0f, 480.0f, 1.0f, false, false);
                }
            }
            engine.renderer.drawControls(&engine.controls);
            eglSwapBuffers(engine.display, engine.surface);
        }
    }
}
