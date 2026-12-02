// SPDX-License-Identifier: AGPL-3.0-only
#include "game.hpp"

namespace tab5tris {
Shape shape(int kind, int rotation)
{
    Shape result{};
    int count = 0;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            if (GameInfo::tetrominos[kind][rotation][y][x])
                result[count++] = {x, y};
    return result;
}

void Game::start(int seed)
{
    engine_ = std::make_unique<BlockEngine::Game>(BlockEngine::MARATHON, seed, false);
    BlockEngine::Options options;
    options.mode = BlockEngine::MARATHON;
    options.level = 1;
    options.goal = 150;
    options.tuning.das = 11;
    engine_->setOptions(options);
    engine_->next();
    demoTick_ = 0;
    phase_ = 0;
    held_ = 0;
    paused_ = false;
}

void Game::update(int64_t now, Keys keys)
{
    if (!engine_ || (keys.pressed & (Play | Reset)) || (automatic_ && lost())) {
        if (keys.pressed & (Play | Reset)) automatic_ = false;
        start(static_cast<int>(now));
        last_ = now;
    }
    if (keys.pressed & Pause) paused_ = !paused_;
    if (!paused_ && !lost()) {
        phase_ += (now - last_) * 60;
        if (!automatic_) {
            auto edge = [&](Key key, auto fn) {
                bool was = held_ & key;
                bool down = keys.held & key;
                if (!was && (down || (keys.pressed & key))) (engine_.get()->*fn)(1);
                if (!down && (was || (keys.pressed & key))) (engine_.get()->*fn)(0);
            };
            edge(Left, &BlockEngine::Game::keyLeft);
            edge(Right, &BlockEngine::Game::keyRight);
            edge(Down, &BlockEngine::Game::keyDown);
            edge(RotateClockwise, &BlockEngine::Game::rotateCW);
            edge(RotateAnticlockwise, &BlockEngine::Game::rotateCCW);
            edge(Hold, &BlockEngine::Game::hold);
            edge(Drop, &BlockEngine::Game::keyDrop);
            held_ = keys.held;
        }
        while (phase_ >= 1000000 && !lost()) {
            if (automatic_) {
                ++demoTick_;
                if (demoTick_ % 36 == 1) engine_->keyLeft(1);
                if (demoTick_ % 36 == 5) engine_->keyLeft(0);
                if (demoTick_ % 36 == 15) engine_->keyDrop(1);
                if (demoTick_ % 36 == 16) engine_->keyDrop(0);
            }
            engine_->update();
            if (engine_->clearLock) engine_->removeClearLock();
            phase_ -= 1000000;
        }
    }
    last_ = now;
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            int color = engine_->board[y + rows][x] & 15;
            board_[y][x] = std::min(color, 7);
        }
}
}
