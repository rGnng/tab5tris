// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cstdint>

namespace tab5tris {

struct Cell { int x; int y; };
using Shape = std::array<Cell, 4>;
Shape shape(int kind, int rotation);

class Demo {
public:
    static constexpr int columns = 10;
    static constexpr int rows = 20;
    using Board = std::array<std::array<uint8_t, columns>, rows>;

    void update(int64_t now);
    const Board& board() const { return board_; }
    Shape active() const { return shape(kind_, rotation_); }
    int kind() const { return kind_; }
    int next() const { return next_; }
    int lines() const { return lines_; }
    int score() const { return score_; }
    int pixelX(int64_t now, int tile) const;
    int pixelY(int64_t now, int tile) const;

private:
    void spawn(int64_t now);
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
};

}
