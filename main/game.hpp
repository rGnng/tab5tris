// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <memory>
#include "apotris/blockEngine.hpp"
#include <cstdint>

namespace tab5tris {

struct Cell { int x; int y; };
using Shape = std::array<Cell, 4>;
Shape shape(int kind, int rotation);

enum Key : uint16_t {
    Left = 1 << 0,
    Right = 1 << 1,
    Down = 1 << 2,
    RotateClockwise = 1 << 3,
    RotateAnticlockwise = 1 << 4,
    Drop = 1 << 5,
    Hold = 1 << 6,
    Play = 1 << 7,
    Pause = 1 << 8,
    Reset = 1 << 9,
};

struct Keys {
    uint16_t held = 0;
    uint16_t pressed = 0;
};

class Game {
public:
    static constexpr int columns = 10;
    static constexpr int rows = 20;
    using Board = std::array<std::array<uint8_t, columns>, rows>;

    void update(int64_t now, Keys keys = {});
    const Board& board() const { return board_; }
    Shape active() const { return shape(kind(), engine_->pawn.rotation); }
    int kind() const { return engine_->pawn.current; }
    int next() const { return engine_->queue.array[0]; }
    int heldPiece() const { return engine_->held; }
    int lines() const { return engine_->linesCleared; }
    int score() const { return engine_->score; }
    bool automatic() const { return automatic_; }
    bool paused() const { return paused_; }
    bool lost() const { return engine_->lost || engine_->won; }
    int pixelX(int64_t, int tile) const { return engine_->pawn.x * tile; }
    int pixelY(int64_t, int tile) const { return (engine_->pawn.y - rows) * tile; }
private:
    void start(int seed);
    std::unique_ptr<BlockEngine::Game> engine_;
    Board board_{};
    bool automatic_ = true;
    bool paused_ = false;
    uint16_t held_ = 0;
    int64_t last_ = 0;
    int64_t phase_ = 0;
    int demoTick_ = 0;
};
}
