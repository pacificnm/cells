// The lines around and across a cell, with the same thirteen kinds of line as Excel.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace cells {

enum class LineKind : uint8_t { None, Thin, Hair, Dotted, Dashed, DashDot, DashDotDot, Double, Medium, MediumDashed, MediumDashDot, MediumDashDotDot, SlantDashDot, Thick };
constexpr int kLineKinds = 14;
// As Excel files name them
constexpr const char* kLineNames[kLineKinds] = {"none", "thin", "hair", "dotted", "dashed", "dashDot", "dashDotDot", "double", "medium", "mediumDashed", "mediumDashDot", "mediumDashDotDot", "slantDashDot", "thick"};

struct Line {
    LineKind kind = LineKind::None;
    int color = -1;  // 0xRRGGBB, -1: automatic
    explicit operator bool() const { return kind != LineKind::None; }
    bool operator==(const Line& o) const { return kind == o.kind && (kind == LineKind::None || color == o.color); }
    // How wide it is on the screen, in pixels at 100%
    int width() const { return kind == LineKind::None ? 0 : kind == LineKind::Double || kind == LineKind::Thick ? 3 : kind >= LineKind::Medium ? 2 : 1; }
    // Two cells can each have a line on the edge they share. The higher one shows.
    int rank() const {
        static constexpr int r[kLineKinds] = {0, 6, 1, 2, 5, 4, 3, 13, 11, 10, 9, 7, 8, 12};
        return r[int(kind)];
    }
};
inline LineKind lineKind(const std::string& name) {
    for (int i = 0; i < kLineKinds; ++i) if (name == kLineNames[i]) return LineKind(i);
    return LineKind::None;
}
inline const Line& stronger(const Line& a, const Line& b) { return b.rank() > a.rank() ? b : a; }

enum Side { Top, Right, Bottom, Left };
inline Side facing(Side s) { return Side((s + 2) % 4); }

struct Borders {
    std::array<Line, 4> side;         // by Side
    Line diagonal;                    // one look for both, as in Excel
    bool down = false, up = false;    // which diagonals show: down goes from the top left, up from the bottom left
    int mask() const { int m = 0; for (int i = 0; i < 4; ++i) if (side[i]) m |= 1 << i; return m; }
    bool crossed() const { return diagonal && (down || up); }
    bool any() const { return mask() || crossed(); }
    bool operator==(const Borders&) const = default;
};
std::string bordersToText(const Borders& b);
bool bordersFromText(const std::string& s, Borders& b);

// What to do with the edges of a block of cells. Nothing: leave that edge alone. A line of kind None takes it away.
struct BorderChange {
    std::optional<Line> top, right, bottom, left, insideH, insideV, down, up;
    static BorderChange outside(const Line& l) { BorderChange c; c.top = c.right = c.bottom = c.left = l; return c; }
    static BorderChange all(const Line& l) { BorderChange c = outside(l); c.insideH = c.insideV = l; return c; }
    static BorderChange none() { BorderChange c = all({}); c.down = c.up = Line{}; return c; }
    bool empty() const { return !(top || right || bottom || left || insideH || insideV || down || up); }
};

}  // namespace cells
