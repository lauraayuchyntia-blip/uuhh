#pragma once
#include "lingo_vm.h"
#include <GLES3/gl3.h>
#include <vector>

namespace varmintz {

class Gles3Renderer {
public:
    bool init();
    void shutdown();
    void resize(int width, int height);
    void render(const std::vector<SpriteSlot>& sprites);

    // Maps screen touch coordinates into 640x480 stage coordinates.
    void screenToStage(float sx, float sy, float& outX, float& outY) const;

private:
    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLint locStageSize_ = -1;
    GLint locRect_ = -1;
    GLint locColor_ = -1;

    int viewW_ = 640;
    int viewH_ = 480;
    int vpX_ = 0;
    int vpY_ = 0;
    int vpW_ = 640;
    int vpH_ = 480;
};

} // namespace varmintz
