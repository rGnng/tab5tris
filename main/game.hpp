// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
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
    Shape active() const { return shape(kind_, rotation_); }
    int kind() const { return kind_; }
    int next() const { return next_; }
    int heldPiece() const { return heldPiece_; }
    int lines() const { return lines_; }
    int score() const { return score_; }
    bool automatic() const { return automatic_; }
    bool paused() const { return paused_; }
    bool lost() const { return lost_; }
    int pixelX(int64_t now, int tile) const;
    int pixelY(int64_t now, int tile) const;

private:
    void spawnDemo(int64_t now);
    void updateDemo(int64_t now);
    void spawnManual(int64_t now, int savedPiece = -1);
    void updateManual(int64_t now, Keys keys);
    void moveHorizontal(int64_t now, Keys keys);
    void rotateManual(int direction);
    void lockManual(int64_t now);
    int drawPiece();
    bool fits(const Shape& piece, int x, int y) const;
    std::array<int, 2> placement() const;
    int settle(const Shape& piece, int x, int y);

    Board board_{};
    std::array<int, 7> bag_{};
    int remaining_ = 0;
    uint32_t random_ = 0x9E3779B9;
    int kind_ = -1;
    int next_ = -1;
    int rotation_ = 0;
    int x_ = 3;
    int y_ = -3;
    int priorX_ = x_;
    int priorY_ = y_;
    int targetX_ = x_;
    int64_t stepStart_ = 0;
    int64_t nextStep_ = 0;
    int lines_ = 0;
    int score_ = 0;
    bool automatic_ = true;
    bool paused_ = false;
    bool lost_ = false;
    bool usedHold_ = false;
    int heldPiece_ = -1;
    int repeatDirection_ = 0;
    int64_t nextRepeat_ = 0;
    int64_t nextGravity_ = 0;
    int64_t groundedSince_ = -1;
};

}
