#ifndef PREZENT_ENGINE_TEST_PATTERN_GENERATOR_HPP
#define PREZENT_ENGINE_TEST_PATTERN_GENERATOR_HPP

#include "prezent_render_c.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::calibration {

struct Rgba {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

class PatternCanvas {
public:
    PatternCanvas(uint32_t width, uint32_t height, std::vector<uint8_t>& rgba_out)
        : w_(width), h_(height), buf_(rgba_out) {
        buf_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_) * 4u, 0u);
    }

    uint32_t width() const noexcept { return w_; }
    uint32_t height() const noexcept { return h_; }

    void fill(Rgba c) noexcept {
        const size_t n = static_cast<size_t>(w_) * static_cast<size_t>(h_);
        for (size_t i = 0; i < n; ++i) {
            uint8_t* p = buf_.data() + i * 4u;
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = c.a;
        }
    }

    void set_px(int32_t x, int32_t y, Rgba c) noexcept {
        if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= w_ || static_cast<uint32_t>(y) >= h_) return;
        uint8_t* p = buf_.data() + (static_cast<size_t>(y) * w_ + static_cast<size_t>(x)) * 4u;
        if (c.a == 255) {
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = 255;
        } else if (c.a > 0) {
            const uint32_t a = c.a;
            const uint32_t inv = 255u - a;
            p[0] = static_cast<uint8_t>((c.r * a + p[0] * inv) / 255u);
            p[1] = static_cast<uint8_t>((c.g * a + p[1] * inv) / 255u);
            p[2] = static_cast<uint8_t>((c.b * a + p[2] * inv) / 255u);
            p[3] = 255;
        }
    }

    void fill_rect(int32_t x0, int32_t y0, int32_t rw, int32_t rh, Rgba c) noexcept {
        if (rw <= 0 || rh <= 0) return;
        const int32_t x1 = std::min<int32_t>(static_cast<int32_t>(w_), x0 + rw);
        const int32_t y1 = std::min<int32_t>(static_cast<int32_t>(h_), y0 + rh);
        const int32_t sx = std::max<int32_t>(0, x0);
        const int32_t sy = std::max<int32_t>(0, y0);
        for (int32_t y = sy; y < y1; ++y) {
            for (int32_t x = sx; x < x1; ++x) {
                set_px(x, y, c);
            }
        }
    }

    void stroke_rect(int32_t x0, int32_t y0, int32_t rw, int32_t rh, int32_t thickness, Rgba c) noexcept {
        if (rw <= 0 || rh <= 0 || thickness <= 0) return;
        fill_rect(x0, y0, rw, thickness, c);
        fill_rect(x0, y0 + rh - thickness, rw, thickness, c);
        fill_rect(x0, y0, thickness, rh, c);
        fill_rect(x0 + rw - thickness, y0, thickness, rh, c);
    }

    void draw_hline(int32_t x0, int32_t x1, int32_t y, int32_t thickness, Rgba c, int32_t dash = 0, int32_t gap = 0) noexcept {
        if (x0 > x1) std::swap(x0, x1);
        const int32_t half = thickness / 2;
        const int32_t cycle = (dash > 0 && gap > 0) ? (dash + gap) : 0;
        for (int32_t x = x0; x <= x1; ++x) {
            if (cycle > 0 && ((x - x0) % cycle) >= dash) continue;
            for (int32_t dy = -half; dy < thickness - half; ++dy) set_px(x, y + dy, c);
        }
    }

    void draw_vline(int32_t x, int32_t y0, int32_t y1, int32_t thickness, Rgba c, int32_t dash = 0, int32_t gap = 0) noexcept {
        if (y0 > y1) std::swap(y0, y1);
        const int32_t half = thickness / 2;
        const int32_t cycle = (dash > 0 && gap > 0) ? (dash + gap) : 0;
        for (int32_t y = y0; y <= y1; ++y) {
            if (cycle > 0 && ((y - y0) % cycle) >= dash) continue;
            for (int32_t dx = -half; dx < thickness - half; ++dx) set_px(x + dx, y, c);
        }
    }

    void draw_dashed_rect(int32_t x0, int32_t y0, int32_t rw, int32_t rh, int32_t thickness, Rgba c, int32_t dash, int32_t gap) noexcept {
        draw_hline(x0, x0 + rw - 1, y0, thickness, c, dash, gap);
        draw_hline(x0, x0 + rw - 1, y0 + rh - 1, thickness, c, dash, gap);
        draw_vline(x0, y0, y0 + rh - 1, thickness, c, dash, gap);
        draw_vline(x0 + rw - 1, y0, y0 + rh - 1, thickness, c, dash, gap);
    }

    void draw_line(double x0, double y0, double x1, double y1, double thickness, Rgba c) noexcept {
        const double dx = x1 - x0;
        const double dy = y1 - y0;
        const double len = std::hypot(dx, dy);
        if (len < 0.5) return;
        const int32_t steps = static_cast<int32_t>(std::ceil(len * 1.4));
        const double half = std::max(0.5, thickness * 0.5);
        const int32_t rad = static_cast<int32_t>(std::ceil(half));
        for (int32_t i = 0; i <= steps; ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(steps);
            const double px = x0 + dx * t;
            const double py = y0 + dy * t;
            const int32_t ix = static_cast<int32_t>(std::floor(px));
            const int32_t iy = static_cast<int32_t>(std::floor(py));
            for (int32_t oy = -rad; oy <= rad; ++oy) {
                for (int32_t ox = -rad; ox <= rad; ++ox) {
                    const double dist = std::hypot((ix + ox + 0.5) - px, (iy + oy + 0.5) - py);
                    if (dist <= half + 0.65) {
                        const double cov = std::clamp((half + 0.65 - dist) / 1.1, 0.0, 1.0);
                        Rgba aa = c;
                        aa.a = static_cast<uint8_t>(std::lround(static_cast<double>(c.a) * cov));
                        set_px(ix + ox, iy + oy, aa);
                    }
                }
            }
        }
    }

    void draw_circle(double cx, double cy, double radius, double thickness, Rgba c) noexcept {
        if (radius <= 1.0) return;
        const double half = std::max(0.5, thickness * 0.5);
        const int32_t x0 = std::max<int32_t>(0, static_cast<int32_t>(std::floor(cx - radius - half - 2.0)));
        const int32_t x1 = std::min<int32_t>(static_cast<int32_t>(w_) - 1, static_cast<int32_t>(std::ceil(cx + radius + half + 2.0)));
        const int32_t y0 = std::max<int32_t>(0, static_cast<int32_t>(std::floor(cy - radius - half - 2.0)));
        const int32_t y1 = std::min<int32_t>(static_cast<int32_t>(h_) - 1, static_cast<int32_t>(std::ceil(cy + radius + half + 2.0)));
        for (int32_t y = y0; y <= y1; ++y) {
            const double dy = (static_cast<double>(y) + 0.5) - cy;
            for (int32_t x = x0; x <= x1; ++x) {
                const double dx = (static_cast<double>(x) + 0.5) - cx;
                const double dist = std::fabs(std::hypot(dx, dy) - radius);
                if (dist <= half + 0.75) {
                    const double cov = std::clamp((half + 0.75 - dist) / 1.1, 0.0, 1.0);
                    Rgba aa = c;
                    aa.a = static_cast<uint8_t>(std::lround(static_cast<double>(c.a) * cov));
                    set_px(x, y, aa);
                }
            }
        }
    }

    // Minimal crisp 5x7 uppercase + digits + punctuation bitmap font (zero external font dependencies).
    static void glyph_5x7(char ch, uint8_t out[7]) noexcept {
        static const uint8_t kBlank[7] = {0, 0, 0, 0, 0, 0, 0};
        std::memcpy(out, kBlank, 7);
        const unsigned char u = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(ch)));
        auto set = [&](uint8_t r0, uint8_t r1, uint8_t r2, uint8_t r3, uint8_t r4, uint8_t r5, uint8_t r6) {
            out[0] = r0; out[1] = r1; out[2] = r2; out[3] = r3; out[4] = r4; out[5] = r5; out[6] = r6;
        };
        switch (u) {
            case '0': set(0x0E,0x11,0x13,0x15,0x19,0x11,0x0E); break;
            case '1': set(0x04,0x0C,0x04,0x04,0x04,0x04,0x0E); break;
            case '2': set(0x0E,0x11,0x01,0x06,0x08,0x10,0x1F); break;
            case '3': set(0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E); break;
            case '4': set(0x02,0x06,0x0A,0x12,0x1F,0x02,0x02); break;
            case '5': set(0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E); break;
            case '6': set(0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E); break;
            case '7': set(0x1F,0x01,0x02,0x04,0x08,0x08,0x08); break;
            case '8': set(0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E); break;
            case '9': set(0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C); break;
            case 'A': set(0x0E,0x11,0x11,0x1F,0x11,0x11,0x11); break;
            case 'B': set(0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E); break;
            case 'C': set(0x0E,0x11,0x10,0x10,0x10,0x11,0x0E); break;
            case 'D': set(0x1C,0x12,0x11,0x11,0x11,0x12,0x1C); break;
            case 'E': set(0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F); break;
            case 'F': set(0x1F,0x10,0x10,0x1E,0x10,0x10,0x10); break;
            case 'G': set(0x0E,0x11,0x10,0x17,0x11,0x11,0x0F); break;
            case 'H': set(0x11,0x11,0x11,0x1F,0x11,0x11,0x11); break;
            case 'I': set(0x0E,0x04,0x04,0x04,0x04,0x04,0x0E); break;
            case 'J': set(0x07,0x02,0x02,0x02,0x02,0x12,0x0C); break;
            case 'K': set(0x11,0x12,0x14,0x18,0x14,0x12,0x11); break;
            case 'L': set(0x10,0x10,0x10,0x10,0x10,0x10,0x1F); break;
            case 'M': set(0x11,0x1B,0x15,0x15,0x11,0x11,0x11); break;
            case 'N': set(0x11,0x19,0x15,0x13,0x11,0x11,0x11); break;
            case 'O': set(0x0E,0x11,0x11,0x11,0x11,0x11,0x0E); break;
            case 'P': set(0x1E,0x11,0x11,0x1E,0x10,0x10,0x10); break;
            case 'Q': set(0x0E,0x11,0x11,0x11,0x15,0x12,0x0D); break;
            case 'R': set(0x1E,0x11,0x11,0x1E,0x14,0x12,0x11); break;
            case 'S': set(0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E); break;
            case 'T': set(0x1F,0x04,0x04,0x04,0x04,0x04,0x04); break;
            case 'U': set(0x11,0x11,0x11,0x11,0x11,0x11,0x0E); break;
            case 'V': set(0x11,0x11,0x11,0x11,0x11,0x0A,0x04); break;
            case 'W': set(0x11,0x11,0x11,0x15,0x15,0x1B,0x11); break;
            case 'X': set(0x11,0x11,0x0A,0x04,0x0A,0x11,0x11); break;
            case 'Y': set(0x11,0x11,0x0A,0x04,0x04,0x04,0x04); break;
            case 'Z': set(0x1F,0x01,0x02,0x04,0x08,0x10,0x1F); break;
            case ':': set(0x00,0x04,0x04,0x00,0x04,0x04,0x00); break;
            case '.': set(0x00,0x00,0x00,0x00,0x00,0x0C,0x0C); break;
            case ',': set(0x00,0x00,0x00,0x00,0x04,0x04,0x08); break;
            case '-': set(0x00,0x00,0x00,0x1F,0x00,0x00,0x00); break;
            case '_': set(0x00,0x00,0x00,0x00,0x00,0x00,0x1F); break;
            case '/': set(0x01,0x02,0x02,0x04,0x08,0x08,0x10); break;
            case '%': set(0x18,0x19,0x02,0x04,0x08,0x13,0x03); break;
            case '+': set(0x00,0x04,0x04,0x1F,0x04,0x04,0x00); break;
            case '(': set(0x02,0x04,0x08,0x08,0x08,0x04,0x02); break;
            case ')': set(0x08,0x04,0x02,0x02,0x02,0x04,0x08); break;
            case '|': set(0x04,0x04,0x04,0x04,0x04,0x04,0x04); break;
            case '&': set(0x0C,0x12,0x14,0x08,0x15,0x12,0x0D); break;
            case '<': set(0x02,0x04,0x08,0x10,0x08,0x04,0x02); break;
            case '>': set(0x08,0x04,0x02,0x01,0x02,0x04,0x08); break;
            case '=': set(0x00,0x00,0x1F,0x00,0x1F,0x00,0x00); break;
            default: break;
        }
    }

    int32_t text_width(std::string_view text, int32_t scale) const noexcept {
        if (text.empty()) return 0;
        return static_cast<int32_t>(text.size()) * 6 * scale - scale;
    }

    void draw_text(int32_t x, int32_t y, std::string_view text, int32_t scale, Rgba c) noexcept {
        scale = std::max<int32_t>(1, scale);
        int32_t cx = x;
        for (char ch : text) {
            uint8_t rows[7];
            glyph_5x7(ch, rows);
            for (int32_t r = 0; r < 7; ++r) {
                for (int32_t col = 0; col < 5; ++col) {
                    if ((rows[r] & (1u << (4 - col))) != 0) {
                        fill_rect(cx + col * scale, y + r * scale, scale, scale, c);
                    }
                }
            }
            cx += 6 * scale;
        }
    }

    void draw_text_centered(int32_t cx, int32_t y, std::string_view text, int32_t scale, Rgba c) noexcept {
        draw_text(cx - text_width(text, scale) / 2, y, text, scale, c);
    }

    void draw_badge(int32_t cx, int32_t cy, std::string_view text, int32_t scale, Rgba fg, Rgba bg, Rgba border) noexcept {
        const int32_t tw = text_width(text, scale);
        const int32_t th = 7 * scale;
        const int32_t px = std::max<int32_t>(8, scale * 5);
        const int32_t py = std::max<int32_t>(5, scale * 3);
        const int32_t bw = tw + px * 2;
        const int32_t bh = th + py * 2;
        fill_rect(cx - bw / 2, cy - bh / 2, bw, bh, bg);
        stroke_rect(cx - bw / 2, cy - bh / 2, bw, bh, std::max<int32_t>(1, scale / 2), border);
        draw_text(cx - tw / 2, cy - th / 2, text, scale, fg);
    }

private:
    uint32_t w_;
    uint32_t h_;
    std::vector<uint8_t>& buf_;
};

inline std::string format_resolution_tag(uint32_t w, uint32_t h) {
    char tmp[64];
    std::snprintf(tmp, sizeof(tmp), "%uX%u", w, h);
    return std::string(tmp);
}

inline std::string sanitize_label(const char* label) {
    if (!label || label[0] == '\0') return "SCREEN_MAIN";
    std::string out(label);
    if (out.size() > 36) out.resize(36);
    return out;
}

// 1. Industry-Standard Projector Alignment & Keystone Crosshatch Grid
inline void render_alignment_grid(PatternCanvas& c, const std::string& label) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540); // 2 at 1080p, 4 at 4K

    c.fill({16, 20, 28, 255});

    // Minor 32x18 grid
    const Rgba minor_col{34, 42, 56, 255};
    for (int32_t i = 1; i < 32; ++i) {
        c.draw_vline((W * i) / 32, 0, H - 1, std::max<int32_t>(1, s / 2), minor_col);
    }
    for (int32_t j = 1; j < 18; ++j) {
        c.draw_hline(0, W - 1, (H * j) / 18, std::max<int32_t>(1, s / 2), minor_col);
    }

    // Major 16x9 square grid
    const Rgba major_col{64, 78, 102, 255};
    for (int32_t i = 1; i < 16; ++i) {
        c.draw_vline((W * i) / 16, 0, H - 1, std::max<int32_t>(1, s), major_col);
    }
    for (int32_t j = 1; j < 9; ++j) {
        c.draw_hline(0, W - 1, (H * j) / 9, std::max<int32_t>(1, s), major_col);
    }

    // Corner-to-corner 45-degree diagonals (reveal trapezoidal skew immediately)
    c.draw_line(0.0, 0.0, static_cast<double>(W - 1), static_cast<double>(H - 1), static_cast<double>(s), {58, 74, 98, 255});
    c.draw_line(static_cast<double>(W - 1), 0.0, 0.0, static_cast<double>(H - 1), static_cast<double>(s), {58, 74, 98, 255});

    // SMPTE 90% Action Safe (amber dashed) & 80% Title Safe (cyan dashed)
    const int32_t ax = W / 20, ay = H / 20;
    c.draw_dashed_rect(ax, ay, W - ax * 2, H - ay * 2, std::max<int32_t>(1, s), {245, 158, 11, 210}, 10 * s, 6 * s);
    const int32_t tx = W / 10, ty = H / 10;
    c.draw_dashed_rect(tx, ty, W - tx * 2, H - ty * 2, std::max<int32_t>(1, s), {34, 211, 238, 200}, 7 * s, 5 * s);

    // Center axes in crisp Cyan
    c.draw_vline(W / 2, 0, H - 1, std::max<int32_t>(1, s), {34, 211, 238, 220});
    c.draw_hline(0, W - 1, H / 2, std::max<int32_t>(1, s), {34, 211, 238, 220});

    // True geometric aspect-ratio circles (center + 4 quadrant checks)
    const double cx = static_cast<double>(W) * 0.5;
    const double cy = static_cast<double>(H) * 0.5;
    c.draw_circle(cx, cy, static_cast<double>(H) * 0.42, static_cast<double>(s) * 1.6, {244, 246, 250, 245});
    c.draw_circle(cx, cy, static_cast<double>(H) * 0.24, static_cast<double>(s) * 1.1, {34, 211, 238, 220});
    const double qr = static_cast<double>(H) * 0.11;
    c.draw_circle(static_cast<double>(W) * 0.18, static_cast<double>(H) * 0.22, qr, static_cast<double>(s), {148, 163, 184, 210});
    c.draw_circle(static_cast<double>(W) * 0.82, static_cast<double>(H) * 0.22, qr, static_cast<double>(s), {148, 163, 184, 210});
    c.draw_circle(static_cast<double>(W) * 0.18, static_cast<double>(H) * 0.78, qr, static_cast<double>(s), {148, 163, 184, 210});
    c.draw_circle(static_cast<double>(W) * 0.82, static_cast<double>(H) * 0.78, qr, static_cast<double>(s), {148, 163, 184, 210});

    // 1 px exact perimeter frame + inner cyan accent (critical for physical screen border alignment)
    c.stroke_rect(0, 0, W, H, std::max<int32_t>(1, s / 2), {255, 255, 255, 255});
    c.stroke_rect(s, s, W - s * 2, H - s * 2, std::max<int32_t>(1, s / 2), {34, 211, 238, 200});

    // Bold corner L-brackets & labels (TL, TR, BL, BR)
    const int32_t arm = std::max<int32_t>(36, H / 16);
    const int32_t bth = std::max<int32_t>(2, s * 2);
    const Rgba brk{251, 146, 60, 255};
    // TL
    c.fill_rect(0, 0, arm, bth, brk); c.fill_rect(0, 0, bth, arm, brk);
    c.draw_badge(arm + 16 * s, 20 * s, "TL", s + 1, {255, 255, 255, 255}, {16, 22, 34, 235}, brk);
    // TR
    c.fill_rect(W - arm, 0, arm, bth, brk); c.fill_rect(W - bth, 0, bth, arm, brk);
    c.draw_badge(W - arm - 16 * s, 20 * s, "TR", s + 1, {255, 255, 255, 255}, {16, 22, 34, 235}, brk);
    // BL
    c.fill_rect(0, H - bth, arm, bth, brk); c.fill_rect(0, H - arm, bth, arm, brk);
    c.draw_badge(arm + 16 * s, H - 20 * s, "BL", s + 1, {255, 255, 255, 255}, {16, 22, 34, 235}, brk);
    // BR
    c.fill_rect(W - arm, H - bth, arm, bth, brk); c.fill_rect(W - bth, H - arm, bth, arm, brk);
    c.draw_badge(W - arm - 16 * s, H - 20 * s, "BR", s + 1, {255, 255, 255, 255}, {16, 22, 34, 235}, brk);

    // Safe zone labels
    c.draw_text(ax + 6 * s, ay + 4 * s, "90% ACTION SAFE", std::max<int32_t>(1, s), {245, 158, 11, 230});
    c.draw_text(tx + 6 * s, ty + 4 * s, "80% TITLE SAFE", std::max<int32_t>(1, s), {34, 211, 238, 230});

    // Center identification HUD plaque (dynamically sized so text never overflows at any resolution)
    const std::string title_line = "PREZENT ALIGNMENT GRID";
    const std::string res = format_resolution_tag(c.width(), c.height()) + " | 16:9 NATIVE";
    const int32_t max_text_w = std::max<int32_t>({
        c.text_width(title_line, s + 1),
        c.text_width(label, s + 1),
        c.text_width(res, std::max<int32_t>(1, s))
    });
    const int32_t card_w = std::min<int32_t>(W - 40, std::max<int32_t>(230 * s, max_text_w + 28 * s));
    const int32_t card_h = 64 * s;
    c.fill_rect(W / 2 - card_w / 2, H / 2 - card_h / 2, card_w, card_h, {11, 15, 24, 236});
    c.stroke_rect(W / 2 - card_w / 2, H / 2 - card_h / 2, card_w, card_h, std::max<int32_t>(1, s), {34, 211, 238, 235});
    c.draw_text_centered(W / 2, H / 2 - 22 * s, title_line, s + 1, {34, 211, 238, 255});
    c.draw_text_centered(W / 2, H / 2 - 4 * s, label, s + 1, {255, 255, 255, 255});
    c.draw_text_centered(W / 2, H / 2 + 14 * s, res, std::max<int32_t>(1, s), {148, 163, 184, 255});
}

// 2. Rec.709 SMPTE RP 219 HD Color Bars + PLUGE + Luminance Ramp
inline void render_smpte_bars(PatternCanvas& c, const std::string& label) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540);

    const int32_t side_w = W / 8; // 12.5% sidebars
    const int32_t mid_w = W - side_w * 2;
    const int32_t y1 = (H * 7) / 12;  // 58.3% top bars
    const int32_t y2 = (H * 8) / 12;  // 8.3% castellation strip
    const int32_t y3 = (H * 9) / 12;  // 8.3% smooth Y-ramp

    // Top 75% Rec.709 color bars with 40% gray pillars
    const Rgba gray40{104, 104, 104, 255};
    c.fill_rect(0, 0, side_w, y1, gray40);
    c.fill_rect(W - side_w, 0, side_w, y1, gray40);
    const Rgba top_bars[7] = {
        {191, 191, 191, 255}, // 75% White
        {191, 191,   0, 255}, // 75% Yellow
        {  0, 191, 191, 255}, // 75% Cyan
        {  0, 191,   0, 255}, // 75% Green
        {191,   0, 191, 255}, // 75% Magenta
        {191,   0,   0, 255}, // 75% Red
        {  0,   0, 191, 255}  // 75% Blue
    };
    for (int32_t i = 0; i < 7; ++i) {
        const int32_t bx0 = side_w + (mid_w * i) / 7;
        const int32_t bx1 = side_w + (mid_w * (i + 1)) / 7;
        c.fill_rect(bx0, 0, bx1 - bx0, y1, top_bars[i]);
    }

    // Strip 2: 100% Cyan/Blue pillars + reverse chroma castellation
    c.fill_rect(0, y1, side_w, y2 - y1, {0, 255, 255, 255});
    c.fill_rect(W - side_w, y1, side_w, y2 - y1, {0, 0, 255, 255});
    const Rgba strip2[7] = {
        {  0,   0, 191, 255},
        { 19,  19,  19, 255},
        {191,   0, 191, 255},
        { 19,  19,  19, 255},
        {  0, 191, 191, 255},
        { 19,  19,  19, 255},
        {191, 191, 191, 255}
    };
    for (int32_t i = 0; i < 7; ++i) {
        const int32_t bx0 = side_w + (mid_w * i) / 7;
        const int32_t bx1 = side_w + (mid_w * (i + 1)) / 7;
        c.fill_rect(bx0, y1, bx1 - bx0, y2 - y1, strip2[i]);
    }

    // Strip 3: 100% Yellow/Red pillars + continuous 0%..100% Y-ramp
    c.fill_rect(0, y2, side_w, y3 - y2, {255, 255, 0, 255});
    c.fill_rect(W - side_w, y2, side_w, y3 - y2, {255, 0, 0, 255});
    for (int32_t x = side_w; x < W - side_w; ++x) {
        const double t = static_cast<double>(x - side_w) / static_cast<double>(std::max<int32_t>(1, mid_w - 1));
        const uint8_t v = static_cast<uint8_t>(std::lround(t * 255.0));
        c.draw_vline(x, y2, y3 - 1, 1, {v, v, v, 255});
    }

    // Bottom Strip 4: 15% Gray, 0% Black, 100% White, 0% Black, PLUGE (-2%, 0%, +2%, +4%), 0% Black, 15% Gray
    const int32_t bh = H - y3;
    const Rgba gray15{38, 38, 38, 255};
    const Rgba blk0{16, 16, 16, 255}; // Video black floor so -2% sub-black is distinguishable!
    c.fill_rect(0, y3, side_w, bh, gray15);
    c.fill_rect(W - side_w, y3, side_w, bh, gray15);
    c.fill_rect(side_w, y3, mid_w, bh, blk0);

    // 100% Reference White block
    const int32_t white_w = (mid_w * 2) / 7;
    c.fill_rect(side_w + mid_w / 14, y3, white_w, bh, {255, 255, 255, 255});

    // PLUGE bars (Sub-black 0, Video Black 16, +2% 24, +4% 34)
    const int32_t pluge_x = side_w + (mid_w * 4) / 7;
    const int32_t pluge_step = std::max<int32_t>(8, mid_w / 24);
    c.fill_rect(pluge_x + pluge_step * 0, y3, pluge_step, bh, {4, 4, 4, 255});   // -2%
    c.fill_rect(pluge_x + pluge_step * 1, y3, pluge_step, bh, {16, 16, 16, 255}); // 0%
    c.fill_rect(pluge_x + pluge_step * 2, y3, pluge_step, bh, {25, 25, 25, 255}); // +2%
    c.fill_rect(pluge_x + pluge_step * 3, y3, pluge_step, bh, {36, 36, 36, 255}); // +4%
    c.draw_text_centered(pluge_x + pluge_step * 2, y3 + 8 * s, "PLUGE -2/0/+2/+4", std::max<int32_t>(1, s), {160, 175, 195, 255});

    // Top-left metadata badge inside gray sidebar
    c.draw_badge(W / 2, H / 2 - 40 * s, "SMPTE RP 219 HD | " + label + " | " + format_resolution_tag(c.width(), c.height()),
                 s, {255, 255, 255, 255}, {12, 16, 24, 220}, {255, 255, 255, 180});
}

// 3. Multi-Projector Edge-Blend, Overlap Ruler & 50% Gamma Uniformity Alignment
inline void render_edge_blend_pattern(PatternCanvas& c, const std::string& label) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540);

    // 50% mid-gray field: the gold standard for tuning projector overlap gamma (1.8 .. 2.6)
    c.fill({128, 128, 128, 255});

    // Subtle 10% grid lines across the gray uniformity field
    for (int32_t p = 10; p <= 90; p += 10) {
        const int32_t gx = (W * p) / 100;
        const int32_t gy = (H * p) / 100;
        c.draw_vline(gx, 0, H - 1, std::max<int32_t>(1, s / 2), {152, 152, 152, 255});
        c.draw_hline(0, W - 1, gy, std::max<int32_t>(1, s / 2), {152, 152, 152, 255});
    }

    // Left (Cyan) and Right (Amber) overlap alignment rulers (0%..40% in 2% steps) + diagonal phase chevrons
    const Rgba left_col{34, 211, 238, 255};
    const Rgba right_col{251, 146, 60, 255};
    const Rgba top_col{52, 211, 153, 255};
    const Rgba bot_col{244, 114, 182, 255};

    for (int32_t pct = 2; pct <= 40; pct += 2) {
        const bool major = (pct % 10 == 0);
        const bool med = (pct % 5 == 0);
        const int32_t tick_h = major ? 28 * s : (med ? 16 * s : 9 * s);
        const int32_t lx = (W * pct) / 100;
        const int32_t rx = W - 1 - lx;
        // Left ruler along top & bottom
        c.draw_vline(lx, 0, tick_h, major ? s : std::max<int32_t>(1, s / 2), left_col);
        c.draw_vline(lx, H - 1 - tick_h, H - 1, major ? s : std::max<int32_t>(1, s / 2), left_col);
        // Right ruler along top & bottom
        c.draw_vline(rx, 0, tick_h, major ? s : std::max<int32_t>(1, s / 2), right_col);
        c.draw_vline(rx, H - 1 - tick_h, H - 1, major ? s : std::max<int32_t>(1, s / 2), right_col);

        if (major) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "L%d%%", pct);
            c.draw_badge(lx, tick_h + 12 * s, buf, std::max<int32_t>(1, s), {255, 255, 255, 255}, {14, 20, 30, 220}, left_col);
            std::snprintf(buf, sizeof(buf), "R%d%%", pct);
            c.draw_badge(rx, H - tick_h - 12 * s, buf, std::max<int32_t>(1, s), {255, 255, 255, 255}, {14, 20, 30, 220}, right_col);
        }
    }

    // Top & Bottom vertical overlap rulers (0%..30%)
    for (int32_t pct = 5; pct <= 30; pct += 5) {
        const bool major = (pct % 10 == 0);
        const int32_t tick_w = major ? 24 * s : 12 * s;
        const int32_t ty = (H * pct) / 100;
        const int32_t by = H - 1 - ty;
        c.draw_hline(0, tick_w, ty, major ? s : std::max<int32_t>(1, s / 2), top_col);
        c.draw_hline(W - 1 - tick_w, W - 1, ty, major ? s : std::max<int32_t>(1, s / 2), top_col);
        c.draw_hline(0, tick_w, by, major ? s : std::max<int32_t>(1, s / 2), bot_col);
        c.draw_hline(W - 1 - tick_w, W - 1, by, major ? s : std::max<int32_t>(1, s / 2), bot_col);
    }

    // 45-degree phase-alignment chevrons in Left & Right blend zones (1 px misalignment creates visible step!)
    const int32_t zone_w = (W * 20) / 100;
    for (int32_t k = 0; k < 4; ++k) {
        const double y_base = static_cast<double>(H) * (0.26 + 0.16 * k);
        c.draw_line(0.0, y_base - 24.0 * s, static_cast<double>(zone_w), y_base + 24.0 * s, static_cast<double>(s), left_col);
        c.draw_line(0.0, y_base + 24.0 * s, static_cast<double>(zone_w), y_base - 24.0 * s, static_cast<double>(s), left_col);
        c.draw_line(static_cast<double>(W - zone_w), y_base - 24.0 * s, static_cast<double>(W - 1), y_base + 24.0 * s, static_cast<double>(s), right_col);
        c.draw_line(static_cast<double>(W - zone_w), y_base + 24.0 * s, static_cast<double>(W - 1), y_base - 24.0 * s, static_cast<double>(s), right_col);
    }

    // Exact 1 px white outer border + center crosshair
    c.stroke_rect(0, 0, W, H, std::max<int32_t>(1, s / 2), {255, 255, 255, 255});
    c.draw_vline(W / 2, H / 2 - 40 * s, H / 2 + 40 * s, s, {255, 255, 255, 255});
    c.draw_hline(W / 2 - 40 * s, W / 2 + 40 * s, H / 2, s, {255, 255, 255, 255});

    c.draw_badge(W / 2, H / 2 - 58 * s, "EDGE BLEND & GAMMA (50% GRAY) | " + label,
                 s, {255, 255, 255, 255}, {14, 20, 30, 232}, left_col);
}

// 4. Optical Lens Focus (1px/2px Nyquist Sharpness) & LED Cabinet Tile Pixel Map
inline void render_focus_led_map(PatternCanvas& c, const std::string& label) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540);
    const int32_t tile = (W >= 2560) ? 256 : 128; // Standard LED cabinet pixel module size

    // Numbered LED cabinet tile matrix (A1, B1, C1...)
    const int32_t cols = (W + tile - 1) / tile;
    const int32_t rows = (H + tile - 1) / tile;
    for (int32_t r = 0; r < rows; ++r) {
        for (int32_t col = 0; col < cols; ++col) {
            const int32_t x0 = col * tile;
            const int32_t y0 = r * tile;
            const int32_t tw = std::min<int32_t>(tile, W - x0);
            const int32_t th = std::min<int32_t>(tile, H - y0);
            const bool even = ((r + col) % 2) == 0;
            c.fill_rect(x0, y0, tw, th, even ? Rgba{24, 30, 44, 255} : Rgba{32, 42, 60, 255});
            c.stroke_rect(x0, y0, tw, th, 1, {96, 118, 150, 255});

            // Tile coordinate label (A1..P9)
            char coord[16];
            const char col_ch = static_cast<char>('A' + (col % 26));
            std::snprintf(coord, sizeof(coord), "%c%d", col_ch, r + 1);
            c.draw_text(x0 + 6 * s, y0 + 6 * s, coord, std::max<int32_t>(1, s), {180, 198, 224, 230});
        }
    }

    // 5 Optical Lens Focus Targets (Center + 4 Corners) with 1 px & 2 px Nyquist gratings
    auto draw_focus_target = [&](int32_t cx, int32_t cy, int32_t box_r) {
        const int32_t x0 = cx - box_r;
        const int32_t y0 = cy - box_r;
        c.fill_rect(x0, y0, box_r * 2, box_r * 2, {10, 12, 18, 255});
        c.stroke_rect(x0, y0, box_r * 2, box_r * 2, std::max<int32_t>(1, s), {34, 211, 238, 255});

        const int32_t q = box_r - 6 * s;
        // Top-left quadrant: 1 px vertical line pairs (highest horizontal Nyquist resolution!)
        for (int32_t x = cx - q; x < cx - 2 * s; ++x) {
            const Rgba v = ((x & 1) == 0) ? Rgba{255, 255, 255, 255} : Rgba{0, 0, 0, 255};
            c.draw_vline(x, cy - q, cy - 2 * s, 1, v);
        }
        // Top-right quadrant: 1 px horizontal line pairs (highest vertical Nyquist resolution!)
        for (int32_t y = cy - q; y < cy - 2 * s; ++y) {
            const Rgba v = ((y & 1) == 0) ? Rgba{255, 255, 255, 255} : Rgba{0, 0, 0, 255};
            c.draw_hline(cx + 2 * s, cx + q, y, 1, v);
        }
        // Bottom-left quadrant: 1 px checkerboard (instantly reveals scaling moire / soft lens)
        for (int32_t y = cy + 2 * s; y <= cy + q; ++y) {
            for (int32_t x = cx - q; x <= cx - 2 * s; ++x) {
                const bool on = (((x ^ y) & 1) == 0);
                c.set_px(x, y, on ? Rgba{255, 255, 255, 255} : Rgba{0, 0, 0, 255});
            }
        }
        // Bottom-right quadrant: 2 px alternating vertical/horizontal bars
        for (int32_t x = cx + 2 * s; x <= cx + q; ++x) {
            const bool on = (((x / 2) & 1) == 0);
            c.draw_vline(x, cy + 2 * s, cy + q, 1, on ? Rgba{255, 255, 255, 255} : Rgba{0, 0, 0, 255});
        }
        c.draw_circle(static_cast<double>(cx), static_cast<double>(cy), static_cast<double>(box_r) * 0.42, static_cast<double>(s), {251, 146, 60, 240});
    };

    const int32_t cr = std::max<int32_t>(48, H / 9);
    const int32_t mr = std::max<int32_t>(38, H / 12);
    draw_focus_target(W / 2, H / 2, cr);
    draw_focus_target(mr + 24 * s, mr + 24 * s, mr);
    draw_focus_target(W - mr - 24 * s, mr + 24 * s, mr);
    draw_focus_target(mr + 24 * s, H - mr - 24 * s, mr);
    draw_focus_target(W - mr - 24 * s, H - mr - 24 * s, mr);

    c.stroke_rect(0, 0, W, H, 1, {255, 255, 255, 255});
    c.draw_badge(W / 2, H / 2 + cr + 20 * s,
                 "1:1 FOCUS & LED MAP (" + std::to_string(tile) + "PX) | " + label + " | " + format_resolution_tag(c.width(), c.height()),
                 s, {255, 255, 255, 255}, {10, 14, 22, 238}, {251, 146, 60, 255});
}

// 5. 16-Step Grayscale + RGB Primary/Secondary Purity + Continuous Banding Ramps
inline void render_grayscale_rgb(PatternCanvas& c, const std::string& label) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540);

    const int32_t y1 = (H * 34) / 100;
    const int32_t y2 = (H * 68) / 100;

    // Top 34%: 16-step grayscale luminance patches (0% .. 100%)
    for (int32_t i = 0; i < 16; ++i) {
        const int32_t x0 = (W * i) / 16;
        const int32_t x1 = (W * (i + 1)) / 16;
        const uint8_t v = static_cast<uint8_t>(std::lround((static_cast<double>(i) / 15.0) * 255.0));
        c.fill_rect(x0, 0, x1 - x0, y1, {v, v, v, 255});
        char pct[8];
        std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround((static_cast<double>(i) / 15.0) * 100.0)));
        const Rgba fg = (v > 140) ? Rgba{16, 16, 16, 255} : Rgba{240, 240, 240, 255};
        c.draw_text_centered((x0 + x1) / 2, y1 - 14 * s, pct, std::max<int32_t>(1, s), fg);
    }

    // Middle 34%: Primary & Secondary Color Purity + White Balance Patches
    struct Patch { const char* name; Rgba col; };
    const Patch patches[9] = {
        {"RED",   {255,   0,   0, 255}},
        {"GREEN", {  0, 255,   0, 255}},
        {"BLUE",  {  0,   0, 255, 255}},
        {"CYAN",  {  0, 255, 255, 255}},
        {"MAG",   {255,   0, 255, 255}},
        {"YEL",   {255, 255,   0, 255}},
        {"WHITE", {255, 255, 255, 255}},
        {"50%",   {128, 128, 128, 255}},
        {"BLACK", {  0,   0,   0, 255}}
    };
    for (int32_t i = 0; i < 9; ++i) {
        const int32_t x0 = (W * i) / 9;
        const int32_t x1 = (W * (i + 1)) / 9;
        c.fill_rect(x0, y1, x1 - x0, y2 - y1, patches[i].col);
        const int luma = (patches[i].col.r * 3 + patches[i].col.g * 6 + patches[i].col.b) / 10;
        const Rgba fg = (luma > 140) ? Rgba{14, 14, 14, 255} : Rgba{245, 245, 245, 255};
        c.draw_text_centered((x0 + x1) / 2, (y1 + y2) / 2 - 4 * s, patches[i].name, std::max<int32_t>(1, s), fg);
    }

    // Bottom 32%: 4 continuous horizontal 0..100% ramps (Grayscale, Red, Green, Blue)
    const int32_t rh = (H - y2) / 4;
    for (int32_t band = 0; band < 4; ++band) {
        const int32_t by0 = y2 + band * rh;
        const int32_t by1 = (band == 3) ? H : (by0 + rh);
        for (int32_t x = 0; x < W; ++x) {
            const uint8_t v = static_cast<uint8_t>(std::lround((static_cast<double>(x) / static_cast<double>(std::max<int32_t>(1, W - 1))) * 255.0));
            Rgba col{v, v, v, 255};
            if (band == 1) col = {v, 0, 0, 255};
            else if (band == 2) col = {0, v, 0, 255};
            else if (band == 3) col = {0, 0, v, 255};
            c.draw_vline(x, by0, by1 - 1, 1, col);
        }
    }

    c.stroke_rect(0, 0, W, H, 1, {255, 255, 255, 255});
    c.draw_badge(W / 2, 18 * s, "GRAYSCALE & RGB COLOR MATCH | " + label,
                 s, {255, 255, 255, 255}, {12, 16, 24, 230}, {255, 255, 255, 190});
}

// 6. Broadcast Safe Areas, Aspect Ratios (16:9 / 4:3 / 2.39:1) & Lower-Third Framing
inline void render_safe_areas(PatternCanvas& c, const std::string& label) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540);

    c.fill({14, 18, 26, 255});

    // Rule of thirds subtle crosshairs
    c.draw_vline(W / 3, 0, H - 1, std::max<int32_t>(1, s / 2), {44, 54, 72, 255});
    c.draw_vline((W * 2) / 3, 0, H - 1, std::max<int32_t>(1, s / 2), {44, 54, 72, 255});
    c.draw_hline(0, W - 1, H / 3, std::max<int32_t>(1, s / 2), {44, 54, 72, 255});
    c.draw_hline(0, W - 1, (H * 2) / 3, std::max<int32_t>(1, s / 2), {44, 54, 72, 255});

    // Lower-third broadcast safe band (76% .. 92% vertical, 5% .. 95% horizontal)
    const int32_t lt_x = (W * 5) / 100;
    const int32_t lt_y = (H * 76) / 100;
    const int32_t lt_w = W - lt_x * 2;
    const int32_t lt_h = (H * 16) / 100;
    c.fill_rect(lt_x, lt_y, lt_w, lt_h, {34, 211, 238, 40});
    c.stroke_rect(lt_x, lt_y, lt_w, lt_h, std::max<int32_t>(1, s), {34, 211, 238, 210});
    c.draw_text(lt_x + 8 * s, lt_y + 6 * s, "LOWER-THIRD BROADCAST ZONE (76%-92%)", std::max<int32_t>(1, s), {34, 211, 238, 240});

    // 2.39:1 CinemaScope letterbox guide
    const int32_t scope_h = std::min<int32_t>(H, static_cast<int32_t>(std::lround(static_cast<double>(W) / 2.39)));
    const int32_t scope_y = (H - scope_h) / 2;
    c.draw_hline(0, W - 1, scope_y, std::max<int32_t>(1, s), {244, 114, 182, 210}, 12 * s, 6 * s);
    c.draw_hline(0, W - 1, scope_y + scope_h - 1, std::max<int32_t>(1, s), {244, 114, 182, 210}, 12 * s, 6 * s);
    c.draw_text(10 * s, scope_y + 4 * s, "2.39:1 SCOPE", std::max<int32_t>(1, s), {244, 114, 182, 240});

    // 4:3 Center-Cut vertical rails
    const int32_t w43 = std::min<int32_t>(W, (H * 4) / 3);
    const int32_t x43 = (W - w43) / 2;
    c.draw_vline(x43, 0, H - 1, std::max<int32_t>(1, s), {167, 139, 250, 210}, 10 * s, 6 * s);
    c.draw_vline(x43 + w43 - 1, 0, H - 1, std::max<int32_t>(1, s), {167, 139, 250, 210}, 10 * s, 6 * s);
    c.draw_text(x43 + 6 * s, 10 * s, "4:3 CENTER CUT", std::max<int32_t>(1, s), {167, 139, 250, 240});

    // 93% Action Safe (Amber), 90% Title Safe (Cyan), 80% Sanctuary Safe (Emerald)
    const int32_t a_x = (W * 35) / 1000, a_y = (H * 35) / 1000;
    c.draw_dashed_rect(a_x, a_y, W - a_x * 2, H - a_y * 2, std::max<int32_t>(1, s), {245, 158, 11, 230}, 10 * s, 6 * s);
    c.draw_text(a_x + 6 * s, a_y + 4 * s, "93% ACTION SAFE", std::max<int32_t>(1, s), {245, 158, 11, 240});

    const int32_t t_x = (W * 5) / 100, t_y = (H * 5) / 100;
    c.draw_dashed_rect(t_x, t_y, W - t_x * 2, H - t_y * 2, std::max<int32_t>(1, s), {34, 211, 238, 230}, 8 * s, 5 * s);
    const std::string title_safe_lbl = "90% TITLE SAFE";
    c.draw_text(W - t_x - c.text_width(title_safe_lbl, std::max<int32_t>(1, s)) - 6 * s, t_y + 4 * s, title_safe_lbl, std::max<int32_t>(1, s), {34, 211, 238, 240});

    const int32_t s_x = (W * 10) / 100, s_y = (H * 10) / 100;
    c.draw_dashed_rect(s_x, s_y, W - s_x * 2, H - s_y * 2, std::max<int32_t>(1, s), {52, 211, 153, 210}, 5 * s, 5 * s);
    c.draw_text(s_x + 6 * s, s_y + 4 * s, "80% SANCTUARY SAFE", std::max<int32_t>(1, s), {52, 211, 153, 235});

    // Center crosshair & 100% perimeter frame
    c.draw_vline(W / 2, H / 2 - 22 * s, H / 2 + 22 * s, std::max<int32_t>(1, s), {255, 255, 255, 220});
    c.draw_hline(W / 2 - 22 * s, W / 2 + 22 * s, H / 2, std::max<int32_t>(1, s), {255, 255, 255, 220});
    c.stroke_rect(0, 0, W, H, std::max<int32_t>(1, s / 2), {255, 255, 255, 255});

    c.draw_badge(W / 2, H / 2 - 42 * s,
                 "SAFE AREAS & FRAMING | " + label + " | " + format_resolution_tag(c.width(), c.height()),
                 s, {255, 255, 255, 255}, {12, 16, 24, 235}, {34, 211, 238, 220});
}

// 8. Broadcast Audio/Video Sync Calibration Plate (1 Hz / 1 kHz Pip + Millisecond Vernier + 60fps Frame Stepper)
// Static high-precision ruler plate rendered once & cached on GPU; the moving vernier needle, 0 ms white flash,
// and active 60fps frame cell are composited in the Metal/D3D11 fragment shader at native VSync rate (~0% CPU).
inline void render_av_sync_plate(
    PatternCanvas& c,
    const std::string& label,
    int32_t delay_ms = 0,
    bool draw_static_zero_reference = false) {
    const int32_t W = static_cast<int32_t>(c.width());
    const int32_t H = static_cast<int32_t>(c.height());
    const int32_t s = std::max<int32_t>(1, H / 540);

    c.fill({11, 14, 22, 255});

    // Subtle background alignment grid
    for (int32_t i = 1; i < 16; ++i) {
        c.draw_vline((W * i) / 16, 0, H - 1, 1, {22, 28, 40, 255});
    }
    for (int32_t j = 1; j < 9; ++j) {
        c.draw_hline(0, W - 1, (H * j) / 9, 1, {22, 28, 40, 255});
    }

    // Exact 1 px white outer frame
    c.stroke_rect(0, 0, W, H, std::max<int32_t>(1, s / 2), {255, 255, 255, 255});

    // Header HUD plaque (dynamically sized)
    char delay_buf[48];
    std::snprintf(delay_buf, sizeof(delay_buf), "AUDIO DELAY: +%d MS", std::clamp(delay_ms, 0, 500));
    const std::string title_line = "PREZENT A/V SYNC CALIBRATION (1 HZ / 1 KHZ PIP)";
    const std::string sub_line = label + " | " + format_resolution_tag(c.width(), c.height()) + " | " + delay_buf;
    const int32_t hdr_w = std::min<int32_t>(
        W - 40,
        std::max<int32_t>(c.text_width(title_line, s + 1), c.text_width(sub_line, std::max<int32_t>(1, s))) + 30 * s);
    const int32_t hdr_h = 46 * s;
    const int32_t hdr_y = (H * 4) / 100;
    c.fill_rect(W / 2 - hdr_w / 2, hdr_y, hdr_w, hdr_h, {15, 20, 32, 240});
    c.stroke_rect(W / 2 - hdr_w / 2, hdr_y, hdr_w, hdr_h, std::max<int32_t>(1, s), {34, 211, 238, 225});
    c.draw_text_centered(W / 2, hdr_y + 9 * s, title_line, s + 1, {34, 211, 238, 255});
    c.draw_text_centered(W / 2, hdr_y + 28 * s, sub_line, std::max<int32_t>(1, s), {244, 246, 250, 255});

    // 1. Center 0 ms Optical Flash Target Box (UV x: 0.34..0.66, y: 0.20..0.42)
    const int32_t fx0 = (W * 34) / 100;
    const int32_t fy0 = (H * 20) / 100;
    const int32_t fw  = (W * 32) / 100;
    const int32_t fh  = (H * 22) / 100;
    c.fill_rect(fx0, fy0, fw, fh, {18, 23, 36, 255});
    c.stroke_rect(fx0, fy0, fw, fh, std::max<int32_t>(2, s * 2), {244, 246, 250, 245});
    // Corner crosshair ticks around flash box
    c.draw_vline(W / 2, fy0 - 10 * s, fy0 - 2 * s, std::max<int32_t>(1, s), {245, 158, 11, 255});
    c.draw_vline(W / 2, fy0 + fh + 2 * s, fy0 + fh + 10 * s, std::max<int32_t>(1, s), {245, 158, 11, 255});
    if (draw_static_zero_reference) {
        c.fill_rect(fx0 + 4 * s, fy0 + 4 * s, fw - 8 * s, fh - 8 * s, {255, 255, 255, 255});
        c.draw_text_centered(W / 2, fy0 + fh / 2 - 6 * s, "0 MS FLASH + 1 KHZ BEEP", s + 1, {12, 16, 24, 255});
    } else {
        c.draw_text_centered(W / 2, fy0 + fh / 2 - 12 * s, "0 MS OPTICAL FLASH TARGET", s + 1, {148, 163, 184, 210});
        c.draw_text_centered(W / 2, fy0 + fh / 2 + 8 * s, "1 KHZ PIP FIRES AT 0 MS", std::max<int32_t>(1, s), {100, 116, 139, 200});
    }

    // 2. Calibrated Millisecond Vernier Ruler (-500 ms .. 0 ms .. +500 ms; UV x: 0.08..0.92, y: 0.50..0.70)
    const int32_t rx0 = (W * 8) / 100;
    const int32_t rx1 = (W * 92) / 100;
    const int32_t rw  = rx1 - rx0;
    const int32_t ry0 = (H * 50) / 100;
    const int32_t ry1 = (H * 70) / 100;
    const int32_t rh  = ry1 - ry0;

    // Directional guidance directly above ruler
    c.draw_text(rx0, ry0 - 18 * s, "<-- BEEP HERE = AUDIO EARLY (ADD DELAY)", std::max<int32_t>(1, s), {34, 211, 238, 240});
    const std::string right_hint = "BEEP HERE = AUDIO LATE (REDUCE DELAY) -->";
    c.draw_text(rx1 - c.text_width(right_hint, std::max<int32_t>(1, s)), ry0 - 18 * s, right_hint, std::max<int32_t>(1, s), {251, 146, 60, 240});

    c.fill_rect(rx0, ry0, rw, rh, {16, 21, 32, 255});
    c.stroke_rect(rx0, ry0, rw, rh, std::max<int32_t>(1, s), {71, 85, 105, 255});
    c.draw_hline(rx0, rx1, (ry0 + ry1) / 2, std::max<int32_t>(1, s / 2), {36, 46, 66, 255});

    // Millisecond scale ticks (-500 .. +500 in 10 ms increments)
    for (int32_t ms = -500; ms <= 500; ms += 10) {
        const double norm = (static_cast<double>(ms) + 500.0) / 1000.0;
        const int32_t x = rx0 + static_cast<int32_t>(std::lround(norm * static_cast<double>(rw)));
        const bool is_zero = (ms == 0);
        const bool is_100 = (ms % 100 == 0);
        const bool is_50 = (ms % 50 == 0);
        const int32_t tick_len = is_zero ? (rh / 2) : (is_100 ? (rh * 34) / 100 : (is_50 ? (rh * 24) / 100 : (rh * 12) / 100));
        const Rgba col = is_zero
            ? Rgba{245, 158, 11, 255}
            : (is_100 ? Rgba{203, 213, 225, 235} : (is_50 ? Rgba{148, 163, 184, 200} : Rgba{71, 85, 105, 180}));
        const int32_t th = is_zero ? std::max<int32_t>(2, s * 2) : (is_100 ? std::max<int32_t>(1, s) : 1);
        c.draw_vline(x, ry0, ry0 + tick_len, th, col);
        c.draw_vline(x, ry1 - tick_len, ry1, th, col);

        if (is_zero || is_100 || ms == -50 || ms == 50) {
            char lbl[16];
            if (is_zero) std::snprintf(lbl, sizeof(lbl), "0 MS");
            else std::snprintf(lbl, sizeof(lbl), "%+d", ms);
            const Rgba tcol = is_zero ? Rgba{245, 158, 11, 255} : Rgba{203, 213, 225, 240};
            c.draw_text_centered(x, ry1 + 7 * s, lbl, std::max<int32_t>(1, s), tcol);
        }
    }

    if (draw_static_zero_reference) {
        c.fill_rect(W / 2 - 2 * s, ry0 + 2 * s, 4 * s, rh - 4 * s, {34, 211, 238, 255});
    }

    // 3. 60-fps Discrete Frame-Stepper Strip (-15f .. 0f .. +14f; UV x: 0.08..0.92, y: 0.77..0.85)
    const int32_t sy0 = (H * 77) / 100;
    const int32_t sy1 = (H * 85) / 100;
    const int32_t sh  = sy1 - sy0;
    constexpr int32_t kCells = 30;
    for (int32_t i = 0; i < kCells; ++i) {
        const int32_t cx0 = rx0 + (rw * i) / kCells;
        const int32_t cx1 = rx0 + (rw * (i + 1)) / kCells;
        const bool is_center = (i == 15);
        const Rgba fill_c = (is_center && draw_static_zero_reference)
            ? Rgba{245, 158, 11, 255}
            : (is_center ? Rgba{36, 30, 18, 255} : ((i % 2 == 0) ? Rgba{18, 24, 36, 255} : Rgba{22, 30, 44, 255}));
        c.fill_rect(cx0 + 1, sy0, std::max<int32_t>(1, cx1 - cx0 - 2), sh, fill_c);
        c.stroke_rect(cx0 + 1, sy0, std::max<int32_t>(1, cx1 - cx0 - 2), sh,
                      is_center ? std::max<int32_t>(2, s) : 1,
                      is_center ? Rgba{245, 158, 11, 255} : Rgba{64, 78, 102, 220});
        const int32_t frame_rel = i - 15;
        if (frame_rel == -15 || frame_rel == -10 || frame_rel == -5 || frame_rel == 0 || frame_rel == 5 || frame_rel == 10 || frame_rel == 14) {
            char flbl[12];
            if (frame_rel == 0) std::snprintf(flbl, sizeof(flbl), "0F");
            else std::snprintf(flbl, sizeof(flbl), "%+dF", frame_rel);
            c.draw_text_centered((cx0 + cx1) / 2, sy1 + 6 * s, flbl, std::max<int32_t>(1, s),
                                 is_center ? Rgba{245, 158, 11, 255} : Rgba{148, 163, 184, 225});
        }
    }

    // Bottom calibration tip
    c.draw_text_centered(
        W / 2,
        (H * 93) / 100,
        "ADJUST AUDIO DELAY UNTIL 1 KHZ BEEP HITS 0 MS WHITE FLASH | RECORD 240 FPS FOR +/-2 MS CHECK",
        std::max<int32_t>(1, s),
        {148, 163, 184, 220});
}

inline bool generate_test_pattern_rgba(
    int32_t pattern,
    uint32_t width,
    uint32_t height,
    const char* label,
    std::vector<uint8_t>& out_rgba,
    int32_t av_sync_delay_ms = 0,
    bool av_sync_static_zero_ref = true) {
    if (width < 64 || height < 64 || width > 7680 || height > 4320) return false;
    const std::string tag = sanitize_label(label);
    PatternCanvas canvas(width, height, out_rgba);
    switch (pattern) {
        case PREZENT_TEST_PATTERN_ALIGNMENT_GRID:
            render_alignment_grid(canvas, tag);
            return true;
        case PREZENT_TEST_PATTERN_SMPTE_BARS:
            render_smpte_bars(canvas, tag);
            return true;
        case PREZENT_TEST_PATTERN_EDGE_BLEND:
            render_edge_blend_pattern(canvas, tag);
            return true;
        case PREZENT_TEST_PATTERN_FOCUS_LED_MAP:
            render_focus_led_map(canvas, tag);
            return true;
        case PREZENT_TEST_PATTERN_GRAYSCALE_RGB:
            render_grayscale_rgb(canvas, tag);
            return true;
        case PREZENT_TEST_PATTERN_SAFE_AREAS:
            render_safe_areas(canvas, tag);
            return true;
        case PREZENT_TEST_PATTERN_AV_SYNC:
            render_av_sync_plate(canvas, tag, av_sync_delay_ms, av_sync_static_zero_ref);
            return true;
        default:
            return false;
    }
}

// Pure-C++ lossless PNG writer (RFC 1950/1951 stored DEFLATE blocks, zero external dependencies).
inline bool write_rgba_png(const std::string& path, uint32_t width, uint32_t height, const uint8_t* rgba) {
    if (path.empty() || !rgba || width == 0 || height == 0) return false;

    auto crc32_calc = [](const uint8_t* data, size_t len) noexcept -> uint32_t {
        uint32_t c = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i) {
            c ^= data[i];
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1u)) : (c >> 1u);
            }
        }
        return c ^ 0xFFFFFFFFu;
    };

    auto push_be32 = [](std::vector<uint8_t>& dst, uint32_t v) {
        dst.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
        dst.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
        dst.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
        dst.push_back(static_cast<uint8_t>(v & 0xFFu));
    };

    auto append_chunk = [&](std::vector<uint8_t>& out, const char type[4], const uint8_t* payload, size_t len) {
        push_be32(out, static_cast<uint32_t>(len));
        const size_t type_pos = out.size();
        out.insert(out.end(), type, type + 4);
        if (len > 0 && payload) out.insert(out.end(), payload, payload + len);
        const uint32_t crc = crc32_calc(out.data() + type_pos, 4u + len);
        push_be32(out, crc);
    };

    // Build raw filtered scanlines (filter type 0 = None per row) and compute Adler-32 checksum.
    const size_t row_bytes = static_cast<size_t>(width) * 4u;
    const size_t raw_size = (row_bytes + 1u) * static_cast<size_t>(height);
    std::vector<uint8_t> raw;
    raw.reserve(raw_size);
    uint32_t adler_a = 1u;
    uint32_t adler_b = 0u;
    for (uint32_t y = 0; y < height; ++y) {
        raw.push_back(0u);
        adler_a = (adler_a + 0u) % 65521u;
        adler_b = (adler_b + adler_a) % 65521u;
        const uint8_t* row = rgba + static_cast<size_t>(y) * row_bytes;
        raw.insert(raw.end(), row, row + row_bytes);
        for (size_t i = 0; i < row_bytes; ++i) {
            adler_a += row[i];
            if (adler_a >= 65521u) adler_a -= 65521u;
            adler_b += adler_a;
            if (adler_b >= 65521u) adler_b -= 65521u;
        }
    }

    // Wrap raw scanlines in valid zlib stream with 65535-byte stored DEFLATE blocks.
    std::vector<uint8_t> zlib_stream;
    zlib_stream.reserve(raw.size() + (raw.size() / 65535u + 2u) * 5u + 8u);
    zlib_stream.push_back(0x78u); // CMF: deflate, 32K window
    zlib_stream.push_back(0x01u); // FLG: no dict, check bits valid (0x7801 % 31 == 0)
    size_t offset = 0;
    while (offset < raw.size()) {
        const size_t chunk = std::min<size_t>(65535u, raw.size() - offset);
        const bool is_last = (offset + chunk >= raw.size());
        zlib_stream.push_back(is_last ? 0x01u : 0x00u);
        const uint16_t len16 = static_cast<uint16_t>(chunk);
        const uint16_t nlen16 = static_cast<uint16_t>(~len16);
        zlib_stream.push_back(static_cast<uint8_t>(len16 & 0xFFu));
        zlib_stream.push_back(static_cast<uint8_t>((len16 >> 8u) & 0xFFu));
        zlib_stream.push_back(static_cast<uint8_t>(nlen16 & 0xFFu));
        zlib_stream.push_back(static_cast<uint8_t>((nlen16 >> 8u) & 0xFFu));
        zlib_stream.insert(zlib_stream.end(), raw.data() + offset, raw.data() + offset + chunk);
        offset += chunk;
    }
    push_be32(zlib_stream, (adler_b << 16u) | adler_a);

    std::vector<uint8_t> png;
    png.reserve(zlib_stream.size() + 128u);
    static const uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    png.insert(png.end(), kSig, kSig + 8);

    std::vector<uint8_t> ihdr;
    ihdr.reserve(13);
    push_be32(ihdr, width);
    push_be32(ihdr, height);
    ihdr.push_back(8u); // 8-bit depth
    ihdr.push_back(6u); // RGBA color type
    ihdr.push_back(0u); // compression
    ihdr.push_back(0u); // filter
    ihdr.push_back(0u); // interlace
    append_chunk(png, "IHDR", ihdr.data(), ihdr.size());
    append_chunk(png, "IDAT", zlib_stream.data(), zlib_stream.size());
    append_chunk(png, "IEND", nullptr, 0);

    const std::u8string u8(reinterpret_cast<const char8_t*>(path.data()), path.size());
    std::ofstream out(std::filesystem::path(u8), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return out.good();
}

} // namespace prezent::calibration

#endif /* PREZENT_ENGINE_TEST_PATTERN_GENERATOR_HPP */
