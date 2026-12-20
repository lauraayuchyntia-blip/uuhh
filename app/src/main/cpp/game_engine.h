#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace varmintz {

enum class GameState : std::uint8_t {
    Title,
    Playing,
    Paused,
    LevelClear,
    GameOver,
    Victory,
};

struct ColorRGB {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

struct RenderQuad {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
    int assetIndex = -1; // index into kSpriteAssets, or -1 for solid rect
    std::int32_t z = 0;
    bool flipH = false;
    bool whiteKey = true;
};

struct ActiveEntity {
    std::uint8_t kind = 0; // 0=path, 1=bonus, 2=enemy, 3=obstacle
    std::string name;
    int assetIndex = -1;
    float x = 0.0f;
    float y = 0.0f;
    float w = 44.0f;
    float h = 44.0f;
    float speed = 0.0f;
    std::int8_t dir = 0;
    bool collected = false;
};

enum class SfxEvent : std::uint8_t {
    Step,
    Pickup,
    Bonus,
    Hit,
    LevelClear,
    GameOver,
    Victory,
};

class GameEngine {
public:
    static constexpr float kStageW = 640.0f;
    static constexpr float kStageH = 480.0f;
    static constexpr float kLaneH = 48.0f;
    static constexpr int kLaneCount = 30;
    static constexpr float kWorldH = kLaneH * kLaneCount; // 1440px

    using SfxCallback = std::function<void(SfxEvent)>;

    void init();
    void startNewGame();
    void loadLevel(std::size_t levelIndex);
    void nextLevel();
    void togglePause();
    void step(float dtSeconds);
    void onKeyEvent(int keyCode, bool down);
    void onTap(float stageX, float stageY);

    void setSfxCallback(SfxCallback cb) { sfxCb_ = std::move(cb); }
    void buildRenderList(std::vector<RenderQuad>& out) const;

    GameState state() const { return state_; }
    std::size_t currentLevel() const { return levelIdx_; }
    std::size_t totalLevels() const;
    int score() const { return score_; }
    int lives() const { return lives_; }
    int eggsCollected() const { return eggsCollected_; }
    int eggsTotal() const { return eggsTotal_; }
    float timeRemaining() const { return timeLeft_; }
    float cameraY() const { return camY_; }
    const std::string& levelName() const { return levelName_; }

private:
    GameState state_ = GameState::Title;
    std::size_t levelIdx_ = 0;
    std::string levelName_;
    std::uint8_t environment_ = 1;
    std::uint8_t laneTiles_[kLaneCount]{};
    std::vector<ActiveEntity> entities_;

    // Player
    float playerX_ = 320.0f;
    float playerY_ = kWorldH - kLaneH * 0.5f;
    float playerW_ = 38.0f;
    float playerH_ = 38.0f;
    float respawnX_ = 320.0f;
    float respawnY_ = kWorldH - kLaneH * 0.5f;
    bool playerFlipH_ = false;
    int playerAssetIdx_ = -1;

    // Camera & state timers
    float camY_ = kWorldH - kStageH;
    float timeLeft_ = 90.0f;
    float maxTime_ = 90.0f;
    float freezeTimer_ = 0.0f;
    float invincibleTimer_ = 0.0f;
    float hurtCooldown_ = 0.0f;
    float stateTimer_ = 0.0f;
    float stepSfxTimer_ = 0.0f;

    int score_ = 0;
    int lives_ = 5;
    int eggsCollected_ = 0;
    int eggsTotal_ = 0;

    bool keyUp_ = false;
    bool keyDown_ = false;
    bool keyLeft_ = false;
    bool keyRight_ = false;

    std::vector<int> pathAssets_;
    std::vector<int> bonusAssets_;
    std::vector<int> enemyAssets_;
    std::vector<int> obstAssets_;

    SfxCallback sfxCb_;

    void indexAssets();
    int pickAssetFor(std::uint8_t kind, const std::string& name) const;
    ColorRGB laneColor(std::uint8_t env, std::uint8_t tileId, int laneIdx) const;
    bool overlaps(float ax, float ay, float aw, float ah,
                  float bx, float by, float bw, float bh, float pad = 4.0f) const;
    void emitSfx(SfxEvent ev) const;
    void damagePlayer();
    void updateCamera(float dt);
};

} // namespace varmintz
