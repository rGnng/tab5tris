// SPDX-License-Identifier: AGPL-3.0-only
#include "game.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace tab5tris {
namespace {
constexpr std::array<Shape, 7> pieces{{
    {{{0,0}, {1,0}, {2,0}, {3,0}}},
    {{{0,0}, {1,0}, {0,1}, {1,1}}},
    {{{1,0}, {0,1}, {1,1}, {2,1}}},
    {{{1,0}, {2,0}, {0,1}, {1,1}}},
    {{{0,0}, {1,0}, {1,1}, {2,1}}},
    {{{0,0}, {0,1}, {1,1}, {2,1}}},
    {{{2,0}, {0,1}, {1,1}, {2,1}}},
}};

constexpr int64_t slideUs = 65'000;
constexpr int64_t fallUs = 95'000;
constexpr int64_t gravityUs = 650'000;
constexpr int64_t softDropUs = 45'000;
constexpr int64_t lockUs = 400'000;
constexpr int64_t repeatDelayUs = 140'000;
constexpr int64_t repeatUs = 35'000;

int clearRows(Game::Board& board)
{
    int target = Game::rows - 1;
    for (int y = Game::rows - 1; y >= 0; --y) {
        const auto& row = board[y];
        const bool full = std::all_of(row.begin(), row.end(), [](uint8_t tile) { return tile != 0; });
        if (!full) {
            board[target--] = row;
        }
    }
    std::fill_n(board.begin(), target + 1, Game::Board::value_type{});
    return target + 1;
}

int penalty(const Game::Board& board, int cleared)
{
    int previous = 0;
    int total = -20 * cleared;
    for (int x = 0; x < Game::columns; ++x) {
        int height = 0;
        for (int y = 0; y < Game::rows; ++y) {
            if (board[y][x] != 0) {
                if (height == 0) {
                    height = Game::rows - y;
                }
            } else if (height != 0) {
                total += 28;
            }
        }
        total += 5 * height;
        if (x != 0) {
            total += 4 * std::abs(height - previous);
        }
        previous = height;
    }
    return total;
}

int tween(int from, int to, int tile, int64_t now, int64_t begin, int64_t end)
{
    if (begin >= end) {
        return to * tile;
    }
    const auto elapsed = std::clamp(now - begin, int64_t{0}, end - begin);
    return from * tile + (to - from) * tile * elapsed / (end - begin);
}
}

Shape shape(int kind, int rotation)
{
    Shape result = pieces[kind];
    for (int turn = 0; turn < rotation; ++turn) {
        for (auto& cell : result) {
            cell = {3 - cell.y, cell.x};
        }
    }
    int left = 4;
    int top = 4;
    for (const auto cell : result) {
        left = std::min(left, cell.x);
        top = std::min(top, cell.y);
    }
    for (auto& cell : result) {
        cell.x -= left;
        cell.y -= top;
    }
    return result;
}

int Game::drawPiece()
{
    if (remaining_ == 0) {
        for (int i = 0; i < 7; ++i) {
            bag_[i] = i;
        }
        for (int i = 6; i > 0; --i) {
            random_ ^= random_ << 13;
            random_ ^= random_ >> 17;
            random_ ^= random_ << 5;
            std::swap(bag_[i], bag_[random_ % (i + 1)]);
        }
        remaining_ = 7;
    }
    return bag_[--remaining_];
}

bool Game::fits(const Shape& piece, int x, int y) const
{
    for (const auto cell : piece) {
        const int column = x + cell.x;
        const int row = y + cell.y;
        if (column < 0 || column >= columns || row >= rows ||
            (row >= 0 && board_[row][column] != 0)) {
            return false;
        }
    }
    return true;
}

std::array<int, 2> Game::placement() const
{
    int best = std::numeric_limits<int>::max();
    std::array<int, 2> result{3, 0};
    for (int rotation = 0; rotation < 4; ++rotation) {
        const auto piece = shape(kind_, rotation);
        for (int x = 0; x < columns && fits(piece, x, -4); ++x) {
            int y = -4;
            while (fits(piece, x, y + 1)) {
                ++y;
            }
            if (y < 0) {
                continue;
            }
            auto simulated = board_;
            for (const auto cell : piece) {
                simulated[y + cell.y][x + cell.x] = kind_ + 1;
            }
            const int cleared = clearRows(simulated);
            const int cost = penalty(simulated, cleared);
            if (cost < best) {
                best = cost;
                result = {x, rotation};
            }
        }
    }
    return result;
}

void Game::spawnDemo(int64_t now)
{
    kind_ = next_ < 0 ? drawPiece() : next_;
    next_ = drawPiece();
    const auto [x, rotation] = placement();
    targetX_ = x;
    rotation_ = rotation;
    priorX_ = x_ = 3;
    priorY_ = y_ = -3;
    stepStart_ = now;
    nextStep_ = now;
}

int Game::settle(const Shape& piece, int x, int y)
{
    for (const auto cell : piece) {
        board_[y + cell.y][x + cell.x] = kind_ + 1;
    }
    return clearRows(board_);
}

void Game::updateDemo(int64_t now)
{
    if (now < nextStep_) {
        return;
    }
    if (kind_ < 0) {
        spawnDemo(now);
    }
    priorX_ = x_;
    priorY_ = y_;
    stepStart_ = now;
    if (x_ != targetX_) {
        x_ += targetX_ > x_ ? 1 : -1;
        nextStep_ = now + slideUs;
    } else if (fits(active(), x_, y_ + 1)) {
        ++y_;
        nextStep_ = now + fallUs;
    } else if (y_ < 0) {
        board_ = {};
        score_ = lines_ = 0;
        spawnDemo(now);
        nextStep_ = now + fallUs;
    } else {
        const int cleared = settle(active(), x_, y_);
        lines_ += cleared;
        score_ += 8 + 70 * cleared * cleared;
        spawnDemo(now);
    }
}

void Game::update(int64_t now, Keys keys)
{
    if (keys.pressed & Play) {
        const bool playDemo = !automatic_;
        *this = Game{};
        automatic_ = playDemo;
        keys = {};
    }
    if (automatic_) {
        updateDemo(now);
        return;
    }
    if (keys.pressed & Reset) {
        *this = Game{};
        automatic_ = false;
    }
    if ((keys.pressed & Pause) && !lost_) {
        paused_ = !paused_;
        nextGravity_ = now + gravityUs;
        groundedSince_ = -1;
        repeatDirection_ = 0;
    }
    if (kind_ < 0) {
        spawnManual(now);
    }
    if (!paused_ && !lost_) {
        updateManual(now, keys);
    }
}

void Game::spawnManual(int64_t now, int savedPiece)
{
    if (savedPiece >= 0) {
        kind_ = savedPiece;
    } else {
        kind_ = next_ < 0 ? drawPiece() : next_;
        next_ = drawPiece();
    }
    rotation_ = 0;
    x_ = 3;
    y_ = -1;
    nextGravity_ = now + gravityUs;
    groundedSince_ = -1;
    lost_ = !fits(active(), x_, y_);
}

void Game::moveHorizontal(int64_t now, Keys keys)
{
    const auto motion = (keys.held | keys.pressed) & (Left | Right);
    const int direction = motion == Left ? -1 : motion == Right ? 1 : 0;
    if (!direction) {
        repeatDirection_ = 0;
        return;
    }
    if (direction == repeatDirection_ && !(keys.pressed & motion) && now < nextRepeat_) {
        return;
    }
    if (fits(active(), x_ + direction, y_)) {
        x_ += direction;
    }
    nextRepeat_ = now + (direction == repeatDirection_ ? repeatUs : repeatDelayUs);
    repeatDirection_ = direction;
}

void Game::rotateManual(int direction)
{
    const int rotation = (rotation_ + direction + 4) % 4;
    const auto piece = shape(kind_, rotation);
    for (int offset : {0, -1, 1, -2, 2}) {
        if (fits(piece, x_ + offset, y_)) {
            rotation_ = rotation;
            x_ += offset;
            return;
        }
    }
}

void Game::lockManual(int64_t now)
{
    if (y_ < 0) {
        lost_ = true;
        return;
    }
    const int cleared = settle(active(), x_, y_);
    lines_ += cleared;
    score_ += 8 + 70 * cleared * cleared;
    usedHold_ = false;
    spawnManual(now);
}

void Game::updateManual(int64_t now, Keys keys)
{
    if ((keys.pressed & Hold) && !usedHold_) {
        const int saved = heldPiece_;
        heldPiece_ = kind_;
        usedHold_ = true;
        spawnManual(now, saved);
        if (lost_) {
            return;
        }
    }
    moveHorizontal(now, keys);
    const auto rotation = keys.pressed & (RotateClockwise | RotateAnticlockwise);
    if (rotation == RotateClockwise || rotation == RotateAnticlockwise) {
        rotateManual(rotation == RotateClockwise ? 1 : -1);
    }
    if (keys.pressed & Drop) {
        while (fits(active(), x_, y_ + 1)) {
            ++y_;
        }
        lockManual(now);
        return;
    }

    const bool softDrop = (keys.held | keys.pressed) & Down;
    if ((keys.pressed & Down) || now >= nextGravity_) {
        if (fits(active(), x_, y_ + 1)) {
            ++y_;
        }
        nextGravity_ = now + (softDrop ? softDropUs : gravityUs);
    }
    if (fits(active(), x_, y_ + 1)) {
        groundedSince_ = -1;
    } else if (groundedSince_ < 0) {
        groundedSince_ = now;
    } else if (now - groundedSince_ >= lockUs) {
        lockManual(now);
    }
}

int Game::pixelX(int64_t now, int tile) const
{
    return automatic_ ? tween(priorX_, x_, tile, now, stepStart_, nextStep_) : x_ * tile;
}

int Game::pixelY(int64_t now, int tile) const
{
    return automatic_ ? tween(priorY_, y_, tile, now, stepStart_, nextStep_) : y_ * tile;
}

}
