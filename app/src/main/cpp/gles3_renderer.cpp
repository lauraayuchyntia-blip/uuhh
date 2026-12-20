#include "gles3_renderer.h"
#include <algorithm>
#include <android/log.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "VarmintzNative", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "VarmintzNative", __VA_ARGS__)

namespace varmintz {

namespace {
constexpr const char* kVertSrc = R"GLSL(#version 300 es
layout(location = 0) in vec2 aPos;
uniform vec2 uStageSize;
uniform vec4 uRect; // x, y, w, h
void main() {
    vec2 px = uRect.xy + aPos * uRect.zw;
    vec2 ndc = (px / uStageSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)GLSL";

constexpr const char* kFragSrc = R"GLSL(#version 300 es
precision mediump float;
uniform vec4 uColor;
out vec4 fragColor;
void main() {
    fragColor = uColor;
}
)GLSL";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[512];
        glGetShaderInfoLog(s, sizeof(buf), nullptr, buf);
        LOGE("Shader compile error: %s", buf);
        glDeleteShader(s);
        return 0;
    }
    return s;
}
} // namespace

bool Gles3Renderer::init() {
    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragSrc);
    if (!vs || !fs) return false;

    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (!linked) {
        LOGE("Program link failed");
        return false;
    }

    locStageSize_ = glGetUniformLocation(program_, "uStageSize");
    locRect_ = glGetUniformLocation(program_, "uRect");
    locColor_ = glGetUniformLocation(program_, "uColor");

    static constexpr float kQuad[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    LOGI("GLES3 renderer initialized");
    return true;
}

void Gles3Renderer::shutdown() {
    if (vbo_) { glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (program_) { glDeleteProgram(program_); program_ = 0; }
}

void Gles3Renderer::resize(int width, int height) {
    viewW_ = std::max(width, 1);
    viewH_ = std::max(height, 1);

    constexpr float targetAspect = static_cast<float>(LingoVm::kStageWidth) / LingoVm::kStageHeight;
    float viewAspect = static_cast<float>(viewW_) / viewH_;
    if (viewAspect > targetAspect) {
        vpH_ = viewH_;
        vpW_ = static_cast<int>(viewH_ * targetAspect);
        vpX_ = (viewW_ - vpW_) / 2;
        vpY_ = 0;
    } else {
        vpW_ = viewW_;
        vpH_ = static_cast<int>(viewW_ / targetAspect);
        vpX_ = 0;
        vpY_ = (viewH_ - vpH_) / 2;
    }
}

void Gles3Renderer::render(const std::vector<SpriteSlot>& sprites) {
    glViewport(0, 0, viewW_, viewH_);
    glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!program_) return;
    glViewport(vpX_, vpY_, vpW_, vpH_);
    glUseProgram(program_);
    glUniform2f(locStageSize_, static_cast<float>(LingoVm::kStageWidth),
                static_cast<float>(LingoVm::kStageHeight));
    glBindVertexArray(vao_);

    for (const auto& s : sprites) {
        if (!s.visible) continue;
        glUniform4f(locRect_, s.x, s.y, s.w, s.h);
        glUniform4f(locColor_, s.r / 255.0f, s.g / 255.0f, s.b / 255.0f, s.a / 255.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glBindVertexArray(0);
}

void Gles3Renderer::screenToStage(float sx, float sy, float& outX, float& outY) const {
    float nx = (sx - vpX_) / std::max(vpW_, 1);
    float ny = (sy - vpY_) / std::max(vpH_, 1);
    outX = nx * LingoVm::kStageWidth;
    outY = ny * LingoVm::kStageHeight;
}

} // namespace varmintz
