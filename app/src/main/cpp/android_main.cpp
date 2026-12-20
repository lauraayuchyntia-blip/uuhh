#include "gles3_renderer.h"
#include "lingo_vm.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <chrono>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "VarmintzNative", __VA_ARGS__)

namespace {

struct Engine {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    bool ready = false;
    varmintz::LingoVm vm;
    varmintz::Gles3Renderer renderer;
    std::chrono::steady_clock::time_point lastTime = std::chrono::steady_clock::now();
};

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
    engine->ready = true;
    LOGI("EGL ready (%dx%d), symbols=%zu handlers=%zu",
         w, h, engine->vm.stats().symbolsLoaded, engine->vm.stats().handlersLoaded);
    return true;
}

void termDisplay(Engine* engine) {
    engine->ready = false;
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

int32_t handleInput(android_app* app, AInputEvent* event) {
    auto* engine = static_cast<Engine*>(app->userData);
    int32_t type = AInputEvent_getType(event);
    if (type == AINPUT_EVENT_TYPE_MOTION) {
        int32_t action = AMotionEvent_getAction(event) & AMOTION_EVENT_ACTION_MASK;
        float sx = AMotionEvent_getX(event, 0);
        float sy = AMotionEvent_getY(event, 0);
        float stageX = 0.0f, stageY = 0.0f;
        engine->renderer.screenToStage(sx, sy, stageX, stageY);
        if (action == AMOTION_EVENT_ACTION_DOWN) engine->vm.onPointerDown(stageX, stageY);
        else if (action == AMOTION_EVENT_ACTION_MOVE) engine->vm.onPointerMove(stageX, stageY);
        else if (action == AMOTION_EVENT_ACTION_UP) engine->vm.onPointerUp(stageX, stageY);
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
            engine.renderer.render(engine.vm.sprites());
            eglSwapBuffers(engine.display, engine.surface);
        }
    }
}
