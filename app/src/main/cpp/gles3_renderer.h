#pragma once
#include "lingo_vm.h"
#include "touch_controls.h"
#include <GLES3/gl3.h>
#include <cstdint>
#include <vector>

namespace varmintz {

class Gles3Renderer {
public:
    bool init();
    void shutdown();
    void resize(int width, int height);
    void beginFrame();
    void drawSolidRect(float x, float y, float w, float h, float r, float g, float b, float a);
    void drawTexturedSprite(GLuint texId, float x, float y, float w, float h,
                            float alpha = 1.0f, bool flipH = false, bool whiteKey = true);
    void drawControls(const TouchControls* controls);

    GLuint uploadTextureRGBA(int width, int height, const std::uint8_t* rgbaPixels);
    void deleteTexture(GLuint texId);

    void screenToStage(float sx, float sy, float& outX, float& outY) const;

private:
    GLuint program_ = 0;
    GLuint texProgram_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLint locStageSize_ = -1;
    GLint locRect_ = -1;
    GLint locColor_ = -1;
    GLint locTexStageSize_ = -1;
    GLint locTexRect_ = -1;
    GLint locTexAlpha_ = -1;
    GLint locTexFlipH_ = -1;
    GLint locTexWhiteKey_ = -1;
    GLint locTexSampler_ = -1;

    int viewW_ = 640;
    int viewH_ = 480;
    int vpX_ = 0;
    int vpY_ = 0;
    int vpW_ = 640;
    int vpH_ = 480;
};

} // namespace varmintz
