#include "game_engine.h"
#include "generated/asset_index.h"
#include "generated/worlds_data.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace varmintz {

namespace {
std::uint32_t hashName(const std::string& s) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}
} // namespace

void GameEngine::init() {
    indexAssets();
    levelIdx_ = 0;
    loadLevel(0);
    state_ = GameState::Title;
}

std::size_t GameEngine::totalLevels() const {
    return gen::kWorldCount;
}

void GameEngine::indexAssets() {
    pathAssets_.clear();
    bonusAssets_.clear();
    enemyAssets_.clear();
    obstAssets_.clear();
    playerAssetIdx_ = -1;

    constexpr std::size_t kCount = sizeof(gen::kSpriteAssets) / sizeof(gen::kSpriteAssets[0]);
    for (std::size_t i = 0; i < kCount; ++i) {
        const auto& a = gen::kSpriteAssets[i];
        if (a.width < 8 || a.height < 8) continue;
        if (std::strcmp(a.archive, "rac-paths") == 0) pathAssets_.push_back(static_cast<int>(i));
        else if (std::strcmp(a.archive, "rac-bonus") == 0) bonusAssets_.push_back(static_cast<int>(i));
        else if (std::strcmp(a.archive, "rac-enem") == 0) {
            enemyAssets_.push_back(static_cast<int>(i));
            if (playerAssetIdx_ < 0 && a.width >= 24 && a.width <= 48 && a.height >= 40 && a.height <= 56) {
                playerAssetIdx_ = static_cast<int>(i);
            }
        } else if (std::strcmp(a.archive, "rac-obst") == 0) obstAssets_.push_back(static_cast<int>(i));
    }
    if (playerAssetIdx_ < 0 && !enemyAssets_.empty()) playerAssetIdx_ = enemyAssets_.front();
}

int GameEngine::pickAssetFor(std::uint8_t kind, const std::string& name) const {
    const std::vector<int>* pool = nullptr;
    if (kind == 0) pool = &pathAssets_;
    else if (kind == 1) pool = &bonusAssets_;
    else if (kind == 2) pool = &enemyAssets_;
    else pool = &obstAssets_;
    if (!pool || pool->empty()) return -1;
    std::uint32_t h = hashName(name);
    return (*pool)[h % pool->size()];
}

void GameEngine::startNewGame() {
    score_ = 0;
    lives_ = 5;
    levelIdx_ = 0;
    loadLevel(0);
    state_ = GameState::Playing;
    emitSfx(SfxEvent::Step);
}

void GameEngine::loadLevel(std::size_t levelIndex) {
    if (gen::kWorldCount == 0) return;
    levelIdx_ = std::min(levelIndex, gen::kWorldCount - 1);
    const auto& w = gen::kWorlds[levelIdx_];

    levelName_ = w.name ? w.name : "level";
    environment_ = w.environment;
    for (int i = 0; i < kLaneCount; ++i) laneTiles_[i] = w.lanes[i];

    entities_.clear();
    eggsCollected_ = 0;
    eggsTotal_ = 0;
    freezeTimer_ = 0.0f;
    invincibleTimer_ = 1.5f;
    hurtCooldown_ = 0.0f;
    maxTime_ = 90.0f + static_cast<float>((levelIdx_ % 6) * 10);
    timeLeft_ = maxTime_;

    auto addRange = [&](std::uint32_t start, std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t idx = start + i;
            if (idx >= gen::kWorldEntityCount) break;
            const auto& e = gen::kWorldEntities[idx];
            ActiveEntity ae;
            ae.kind = e.kind;
            ae.name = e.name ? e.name : "";
            ae.assetIndex = pickAssetFor(e.kind, ae.name);
            ae.dir = e.direction;
            ae.x = std::clamp(static_cast<float>(e.startPos), 0.0f, kStageW - 32.0f);
            int laneIdx = std::clamp(static_cast<int>(e.lane) - 1, 0, kLaneCount - 1);
            ae.y = static_cast<float>(laneIdx) * kLaneH + kLaneH * 0.5f;
            if (ae.assetIndex >= 0) {
                const auto& meta = gen::kSpriteAssets[ae.assetIndex];
                ae.w = std::clamp(static_cast<float>(meta.width), 24.0f, 128.0f);
                ae.h = std::clamp(static_cast<float>(meta.height), 24.0f, 64.0f);
            } else {
                ae.w = 40.0f;
                ae.h = 40.0f;
            }
            // Convert Director speed unit to px/s (capped for mobile playability).
            if (e.kind == 2) {
                float raw = std::abs(static_cast<float>(e.speed));
                ae.speed = (raw > 0.0f) ? std::clamp(raw * 11.0f, 45.0f, 195.0f) : 0.0f;
            } else if (e.kind == 0) {
                float raw = std::abs(static_cast<float>(e.speed));
                ae.speed = (raw > 0.0f) ? std::clamp(raw * 8.0f, 0.0f, 130.0f) : 0.0f;
            }
            if (e.kind == 1 && (ae.name == "egg" || ae.name == "eggcan2")) {
                ++eggsTotal_;
            }
            entities_.push_back(std::move(ae));
        }
    };

    addRange(w.pathStart, w.pathCount);
    addRange(w.bonusStart, w.bonusCount);
    addRange(w.enemyStart, w.enemyCount);
    addRange(w.obstStart, w.obstCount);

    // Spawn player on the bottom safe lane (lane 30).
    playerX_ = kStageW * 0.5f;
    playerY_ = static_cast<float>(kLaneCount - 1) * kLaneH + kLaneH * 0.5f;
    respawnX_ = playerX_;
    respawnY_ = playerY_;
    playerFlipH_ = false;
    camY_ = kWorldH - kStageH;
}

void GameEngine::nextLevel() {
    if (levelIdx_ + 1 >= gen::kWorldCount) {
        state_ = GameState::Victory;
        stateTimer_ = 0.0f;
        emitSfx(SfxEvent::Victory);
    } else {
        loadLevel(levelIdx_ + 1);
        state_ = GameState::Playing;
    }
}

void GameEngine::togglePause() {
    if (state_ == GameState::Playing) state_ = GameState::Paused;
    else if (state_ == GameState::Paused) state_ = GameState::Playing;
}

void GameEngine::onKeyEvent(int keyCode, bool down) {
    switch (keyCode) {
        case 19: keyUp_ = down; break;
        case 20: keyDown_ = down; break;
        case 21: keyLeft_ = down; break;
        case 22: keyRight_ = down; break;
        case 66: // Enter / Action
            if (down) {
                if (state_ == GameState::Title || state_ == GameState::GameOver || state_ == GameState::Victory) {
                    startNewGame();
                } else if (state_ == GameState::LevelClear) {
                    nextLevel();
                }
            }
            break;
        case 111: // Pause / Esc
            if (down) togglePause();
            break;
        default: break;
    }
}

void GameEngine::onTap(float /*stageX*/, float /*stageY*/) {
    if (state_ == GameState::Title || state_ == GameState::GameOver || state_ == GameState::Victory) {
        startNewGame();
    } else if (state_ == GameState::LevelClear) {
        nextLevel();
    }
}

void GameEngine::step(float dtSeconds) {
    float dt = std::clamp(dtSeconds, 0.001f, 0.05f);
    if (state_ == GameState::LevelClear) {
        stateTimer_ += dt;
        if (stateTimer_ >= 1.6f) nextLevel();
        return;
    }
    if (state_ != GameState::Playing) return;

    if (freezeTimer_ > 0.0f) freezeTimer_ = std::max(0.0f, freezeTimer_ - dt);
    if (invincibleTimer_ > 0.0f) invincibleTimer_ = std::max(0.0f, invincibleTimer_ - dt);
    if (hurtCooldown_ > 0.0f) hurtCooldown_ = std::max(0.0f, hurtCooldown_ - dt);
    if (stepSfxTimer_ > 0.0f) stepSfxTimer_ = std::max(0.0f, stepSfxTimer_ - dt);

    timeLeft_ -= dt;
    if (timeLeft_ <= 0.0f) {
        timeLeft_ = maxTime_;
        damagePlayer();
        return;
    }

    // Move player with obstacle blocking.
    float moveSpeed = 195.0f * dt;
    float nx = playerX_;
    float ny = playerY_;
    bool moved = false;
    if (keyLeft_)  { nx -= moveSpeed; playerFlipH_ = true; moved = true; }
    if (keyRight_) { nx += moveSpeed; playerFlipH_ = false; moved = true; }
    if (keyUp_)    { ny -= moveSpeed; moved = true; }
    if (keyDown_)  { ny += moveSpeed; moved = true; }

    nx = std::clamp(nx, playerW_ * 0.5f, kStageW - playerW_ * 0.5f);
    ny = std::clamp(ny, playerH_ * 0.5f, kWorldH - playerH_ * 0.5f);

    bool blockedX = false;
    bool blockedY = false;
    for (const auto& e : entities_) {
        if (e.kind != 3) continue;
        if (overlaps(nx, playerY_, playerW_, playerH_, e.x, e.y, e.w, e.h, 8.0f)) blockedX = true;
        if (overlaps(playerX_, ny, playerW_, playerH_, e.x, e.y, e.w, e.h, 8.0f)) blockedY = true;
    }
    if (!blockedX) playerX_ = nx;
    if (!blockedY) playerY_ = ny;
    if (moved && stepSfxTimer_ <= 0.0f) {
        emitSfx(SfxEvent::Step);
        stepSfxTimer_ = 0.22f;
    }

    // Move enemies & moving paths; resolve bonuses & hazards.
    for (auto& e : entities_) {
        if (e.collected) continue;
        if ((e.kind == 2 && freezeTimer_ <= 0.0f) || e.kind == 0) {
            if (e.speed > 0.0f) {
                float sign = (e.dir == 0) ? -1.0f : 1.0f;
                e.x += sign * e.speed * dt;
                if (e.x < -e.w) e.x = kStageW + e.w * 0.5f;
                else if (e.x > kStageW + e.w) e.x = -e.w * 0.5f;
            }
        }
        if (e.kind == 1) {
            if (overlaps(playerX_, playerY_, playerW_, playerH_, e.x, e.y, e.w, e.h, 4.0f)) {
                e.collected = true;
                if (e.name == "egg" || e.name == "eggcan2") {
                    ++eggsCollected_;
                    score_ += 100;
                    emitSfx(SfxEvent::Pickup);
                } else if (e.name == "clock") {
                    timeLeft_ = std::min(maxTime_, timeLeft_ + 20.0f);
                    score_ += 150;
                    emitSfx(SfxEvent::Bonus);
                } else if (e.name == "freeze") {
                    freezeTimer_ = 6.0f;
                    score_ += 200;
                    emitSfx(SfxEvent::Bonus);
                } else if (e.name == "invincible") {
                    invincibleTimer_ = 6.0f;
                    score_ += 250;
                    emitSfx(SfxEvent::Bonus);
                } else if (e.name == "checkpoint") {
                    respawnX_ = playerX_;
                    respawnY_ = playerY_;
                    score_ += 120;
                    emitSfx(SfxEvent::Bonus);
                } else {
                    score_ += 300;
                    emitSfx(SfxEvent::Bonus);
                }
            }
        } else if (e.kind == 2) {
            if (invincibleTimer_ <= 0.0f && hurtCooldown_ <= 0.0f &&
                overlaps(playerX_, playerY_, playerW_, playerH_, e.x, e.y, e.w, e.h, 10.0f)) {
                damagePlayer();
                return;
            }
        }
    }

    // Reached top goal lane -> clear level!
    if (playerY_ <= kLaneH * 1.1f) {
        score_ += 500 + static_cast<int>(timeLeft_) * 10;
        state_ = GameState::LevelClear;
        stateTimer_ = 0.0f;
        emitSfx(SfxEvent::LevelClear);
        return;
    }

    updateCamera(dt);
}

void GameEngine::damagePlayer() {
    --lives_;
    emitSfx(SfxEvent::Hit);
    if (lives_ <= 0) {
        state_ = GameState::GameOver;
        stateTimer_ = 0.0f;
        emitSfx(SfxEvent::GameOver);
    } else {
        playerX_ = respawnX_;
        playerY_ = respawnY_;
        invincibleTimer_ = 2.0f;
        hurtCooldown_ = 0.8f;
    }
}

void GameEngine::updateCamera(float dt) {
    float target = std::clamp(playerY_ - kStageH * 0.58f, 0.0f, kWorldH - kStageH);
    camY_ += (target - camY_) * std::min(1.0f, dt * 8.0f);
}

ColorRGB GameEngine::laneColor(std::uint8_t env, std::uint8_t tileId, int laneIdx) const {
    if (laneIdx == 0) return {0.18f, 0.42f, 0.24f}; // Goal strip
    if (laneIdx == kLaneCount - 1) return {0.20f, 0.30f, 0.22f}; // Start strip
    // Subtle theme palette per world environment
    float tint = static_cast<float>(env % 5) * 0.025f;
    if (tileId >= 30 && tileId <= 36) return {0.16f, 0.28f + tint, 0.44f}; // Water
    if (tileId >= 14 && tileId <= 23) return {0.22f + tint, 0.23f, 0.26f}; // Road
    if (laneIdx % 2 == 0) return {0.16f + tint, 0.31f, 0.18f};
    return {0.19f + tint, 0.35f, 0.20f};
}

bool GameEngine::overlaps(float ax, float ay, float aw, float ah,
                          float bx, float by, float bw, float bh, float pad) const {
    float al = ax - aw * 0.5f + pad;
    float ar = ax + aw * 0.5f - pad;
    float at = ay - ah * 0.5f + pad;
    float ab = ay + ah * 0.5f - pad;
    float bl = bx - bw * 0.5f + pad;
    float br = bx + bw * 0.5f - pad;
    float bt = by - bh * 0.5f + pad;
    float bb = by + bh * 0.5f - pad;
    return al < br && ar > bl && at < bb && ab > bt;
}

void GameEngine::emitSfx(SfxEvent ev) const {
    if (sfxCb_) sfxCb_(ev);
}

void GameEngine::buildRenderList(std::vector<RenderQuad>& out) const {
    out.clear();
    out.reserve(256);

    // 1. Visible lane backgrounds
    int firstLane = std::max(0, static_cast<int>(std::floor(camY_ / kLaneH)));
    int lastLane = std::min(kLaneCount - 1, static_cast<int>(std::ceil((camY_ + kStageH) / kLaneH)));
    for (int i = firstLane; i <= lastLane; ++i) {
        ColorRGB c = laneColor(environment_, laneTiles_[i], i);
        float sy = static_cast<float>(i) * kLaneH - camY_;
        out.push_back({0.0f, sy, kStageW, kLaneH + 1.0f, c.r, c.g, c.b, 1.0f, -1, -100, false, false});
        // Subtle dashed road divider for road lanes
        if (laneTiles_[i] >= 14 && laneTiles_[i] <= 23) {
            for (int d = 0; d < 10; ++d) {
                out.push_back({d * 68.0f + 12.0f, sy + kLaneH * 0.47f, 28.0f, 3.0f,
                               0.72f, 0.72f, 0.65f, 0.45f, -1, -95, false, false});
            }
        }
    }

    // 2. Entities in viewport
    for (const auto& e : entities_) {
        if (e.collected) continue;
        float sy = e.y - e.h * 0.5f - camY_;
        if (sy + e.h < -32.0f || sy > kStageH + 32.0f) continue;
        int z = (e.kind == 0) ? -50 : (e.kind == 1 ? 10 : (e.kind == 3 ? 20 : 30));
        bool flip = (e.kind == 2 && e.dir == 1);
        float alpha = (e.kind == 2 && freezeTimer_ > 0.0f) ? 0.72f : 1.0f;
        out.push_back({e.x - e.w * 0.5f, sy, e.w, e.h, 1.0f, 1.0f, 1.0f, alpha,
                       e.assetIndex, z, flip, true});
    }

    // 3. Player sprite
    float pAlpha = (invincibleTimer_ > 0.0f) ? 0.75f : 1.0f;
    out.push_back({playerX_ - playerW_ * 0.5f, playerY_ - playerH_ * 0.5f - camY_,
                   playerW_, playerH_, 0.95f, 0.85f, 0.30f, pAlpha,
                   playerAssetIdx_, 40, playerFlipH_, true});

    // 4. Minimal calm HUD top bar
    out.push_back({0.0f, 0.0f, kStageW, 28.0f, 0.06f, 0.08f, 0.11f, 0.82f, -1, 100, false, false});
    // Lives pips (left)
    for (int i = 0; i < lives_; ++i) {
        out.push_back({12.0f + i * 16.0f, 8.0f, 11.0f, 11.0f, 0.86f, 0.33f, 0.30f, 0.95f, -1, 105, false, false});
    }
    // Level progress bar (center)
    float prog = static_cast<float>(levelIdx_ + 1) / static_cast<float>(std::max<std::size_t>(1, gen::kWorldCount));
    out.push_back({180.0f, 10.0f, 220.0f, 8.0f, 0.20f, 0.24f, 0.29f, 0.9f, -1, 104, false, false});
    out.push_back({180.0f, 10.0f, 220.0f * prog, 8.0f, 0.38f, 0.72f, 0.48f, 0.95f, -1, 105, false, false});
    // Timer bar (right)
    float tRatio = std::clamp(timeLeft_ / std::max(1.0f, maxTime_), 0.0f, 1.0f);
    out.push_back({430.0f, 10.0f, 196.0f, 8.0f, 0.20f, 0.24f, 0.29f, 0.9f, -1, 104, false, false});
    float tr = (tRatio < 0.25f) ? 0.88f : 0.35f;
    float tg = (tRatio < 0.25f) ? 0.34f : 0.68f;
    out.push_back({430.0f, 10.0f, 196.0f * tRatio, 8.0f, tr, tg, 0.45f, 0.95f, -1, 105, false, false});

    // 5. Calm overlay card for Title / Paused / LevelClear / GameOver / Victory
    if (state_ != GameState::Playing) {
        out.push_back({0.0f, 0.0f, kStageW, kStageH, 0.04f, 0.05f, 0.07f, 0.58f, -1, 120, false, false});
        float cr = 0.16f, cg = 0.20f, cb = 0.25f;
        if (state_ == GameState::LevelClear || state_ == GameState::Victory) {
            cr = 0.18f; cg = 0.36f; cb = 0.24f;
        } else if (state_ == GameState::GameOver) {
            cr = 0.38f; cg = 0.16f; cb = 0.16f;
        }
        out.push_back({160.0f, 170.0f, 320.0f, 140.0f, cr, cg, cb, 0.92f, -1, 125, false, false});
        // Action accent strip inside card
        out.push_back({220.0f, 250.0f, 200.0f, 36.0f, 0.34f, 0.66f, 0.44f, 0.95f, -1, 126, false, false});
    }
}

} // namespace varmintz
