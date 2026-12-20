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
out vec2 vUv;
void main() {
    vUv = aPos;
    vec2 px = uRect.xy + aPos * uRect.zw;
    vec2 ndc = (px / uStageSize) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)GLSL";

constexpr const char* kFragSolidSrc = R"GLSL(#version 300 es
precision mediump float;
uniform vec4 uColor;
out vec4 fragColor;
void main() {
    fragColor = uColor;
}
)GLSL";

constexpr const char* kFragTexSrc = R"GLSL(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
uniform float uAlpha;
out vec4 fragColor;
void main() {
    vec4 c = texture(uTex, vUv);
    fragColor = vec4(c.rgb, c.a * uAlpha);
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

GLuint linkProgram(const char* vsrc, const char* fsrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsrc);
    if (!vs || !fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &linked);
    if (!linked) {
        glDeleteProgram(p);
        return 0;
    }
    return p;
}
} // namespace

bool Gles3Renderer::init() {
    program_ = linkProgram(kVertSrc, kFragSolidSrc);
    texProgram_ = linkProgram(kVertSrc, kFragTexSrc);
    if (!program_ || !texProgram_) return false;

    locStageSize_ = glGetUniformLocation(program_, "uStageSize");
    locRect_ = glGetUniformLocation(program_, "uRect");
    locColor_ = glGetUniformLocation(program_, "uColor");

    locTexStageSize_ = glGetUniformLocation(texProgram_, "uStageSize");
    locTexRect_ = glGetUniformLocation(texProgram_, "uRect");
    locTexAlpha_ = glGetUniformLocation(texProgram_, "uAlpha");
    locTexSampler_ = glGetUniformLocation(texProgram_, "uTex");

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
    LOGI("GLES3 renderer initialized (solid + textured)");
    return true;
}

void Gles3Renderer::shutdown() {
    if (vbo_) { glDeleteBuffers(1, &vbo_); vbo_ = 0; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (program_) { glDeleteProgram(program_); program_ = 0; }
    if (texProgram_) { glDeleteProgram(texProgram_); texProgram_ = 0; }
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

GLuint Gles3Renderer::uploadTextureRGBA(int width, int height, const std::uint8_t* rgbaPixels) {
    if (width <= 0 || height <= 0 || !rgbaPixels) return 0;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgbaPixels);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

void Gles3Renderer::deleteTexture(GLuint texId) {
    if (texId) glDeleteTextures(1, &texId);
}

void Gles3Renderer::drawTexturedSprite(GLuint texId, float x, float y, float w, float h, float alpha) {
    if (!texProgram_ || !texId) return;
    glViewport(vpX_, vpY_, vpW_, vpH_);
    glUseProgram(texProgram_);
    glUniform2f(locTexStageSize_, static_cast<float>(LingoVm::kStageWidth),
                static_cast<float>(LingoVm::kStageHeight));
    glUniform4f(locTexRect_, x, y, w, h);
    glUniform1f(locTexAlpha_, alpha);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texId);
    glUniform1i(locTexSampler_, 0);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void Gles3Renderer::render(const std::vector<SpriteSlot>& sprites, const TouchControls* controls) {
    glViewport(0, 0, viewW_, viewH_);
    glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!program_) return;
    glUseProgram(program_);
    glBindVertexArray(vao_);

    glViewport(vpX_, vpY_, vpW_, vpH_);
    glUniform2f(locStageSize_, static_cast<float>(LingoVm::kStageWidth),
                static_cast<float>(LingoVm::kStageHeight));
    for (const auto& s : sprites) {
        if (!s.visible) continue;
        glUniform4f(locRect_, s.x, s.y, s.w, s.h);
        glUniform4f(locColor_, s.r / 255.0f, s.g / 255.0f, s.b / 255.0f, s.a / 255.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    if (controls != nullptr) {
        glViewport(0, 0, viewW_, viewH_);
        glUniform2f(locStageSize_, static_cast<float>(viewW_), static_cast<float>(viewH_));
        for (const auto& r : controls->rects()) {
            bool pressed = controls->isPressed(r.button);
            float alpha = pressed ? std::min(1.0f, (r.a + 75.0f) / 255.0f) : (r.a / 255.0f);
            glUniform4f(locRect_, r.x, r.y, r.w, r.h);
            glUniform4f(locColor_, r.r / 255.0f, r.g / 255.0f, r.b / 255.0f, alpha);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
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
