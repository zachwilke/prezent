#include "layout/text_layout.hpp"
#include "production/captions_i18n.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <unordered_map>
#include <utility>

#ifdef PREZENT_HAS_HARFBUZZ
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_STROKER_H
#include <hb.h>
#include <hb-ft.h>
#endif

namespace prezent::layout {

namespace {

struct RgbaColor {
    uint8_t r = 248;
    uint8_t g = 250;
    uint8_t b = 252;
    float a = 1.0f;
};

uint8_t hex_nibble(char c, bool& ok) {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + (c - 'a'));
    if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + (c - 'A'));
    ok = false;
    return 0;
}

RgbaColor parse_hex_color(std::string_view hex, RgbaColor fallback) {
    if (!hex.empty() && hex.front() == '#') hex.remove_prefix(1);
    if (hex.size() != 6 && hex.size() != 8) return fallback;
    bool ok = true;
    auto byte_at = [&](size_t i) -> uint8_t {
        return static_cast<uint8_t>((hex_nibble(hex[i], ok) << 4) | hex_nibble(hex[i + 1], ok));
    };
    RgbaColor c;
    c.r = byte_at(0);
    c.g = byte_at(2);
    c.b = byte_at(4);
    c.a = (hex.size() == 8) ? (static_cast<float>(byte_at(6)) / 255.0f) : 1.0f;
    return ok ? c : fallback;
}

std::string to_lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    }
    return out;
}

std::string to_upper_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - ('a' - 'A'));
    }
    return out;
}

struct FontFamilySpec {
    const char* name;
    const char* bold_candidates[5];
    const char* regular_candidates[5];
};

static constexpr FontFamilySpec kFontFamilies[] = {
    {
        "System Sans",
        {
            "assets/fonts/Inter-Bold.ttf",
            "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
            "C:/Windows/Fonts/seguisb.ttf",
            "C:/Windows/Fonts/arialbd.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
        },
        {
            "assets/fonts/Inter-SemiBold.ttf",
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "C:/Windows/Fonts/segoeui.ttf",
            "C:/Windows/Fonts/arial.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
        }
    },
    {
        "Helvetica Neue",
        {
            "/System/Library/Fonts/HelveticaNeue.ttc",
            "/System/Library/Fonts/Helvetica.ttc",
            "C:/Windows/Fonts/arialbd.ttf",
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/HelveticaNeue.ttc",
            "/System/Library/Fonts/Helvetica.ttc",
            "C:/Windows/Fonts/arial.ttf",
            nullptr,
            nullptr
        }
    },
    {
        "Avenir Next",
        {
            "/System/Library/Fonts/Avenir Next.ttc",
            "/System/Library/Fonts/Avenir.ttc",
            "C:/Windows/Fonts/seguisb.ttf",
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Avenir Next.ttc",
            "/System/Library/Fonts/Avenir.ttc",
            "C:/Windows/Fonts/segoeui.ttf",
            nullptr,
            nullptr
        }
    },
    {
        "Arial",
        {
            "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
            "C:/Windows/Fonts/arialbd.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Arial.ttf",
            "C:/Windows/Fonts/arial.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            nullptr,
            nullptr
        }
    },
    {
        "Segoe UI",
        {
            "C:/Windows/Fonts/segoeuib.ttf",
            "C:/Windows/Fonts/seguisb.ttf",
            "/System/Library/Fonts/SFNS.ttf",
            nullptr,
            nullptr
        },
        {
            "C:/Windows/Fonts/segoeui.ttf",
            "/System/Library/Fonts/SFNS.ttf",
            nullptr,
            nullptr,
            nullptr
        }
    },
    {
        "Georgia",
        {
            "/System/Library/Fonts/Supplemental/Georgia Bold.ttf",
            "C:/Windows/Fonts/georgiab.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Georgia.ttf",
            "C:/Windows/Fonts/georgia.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf",
            nullptr,
            nullptr
        }
    },
    {
        "Times New Roman",
        {
            "/System/Library/Fonts/Supplemental/Times New Roman Bold.ttf",
            "C:/Windows/Fonts/timesbd.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Times New Roman.ttf",
            "C:/Windows/Fonts/times.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf",
            nullptr,
            nullptr
        }
    },
    {
        "Trebuchet MS",
        {
            "/System/Library/Fonts/Supplemental/Trebuchet MS Bold.ttf",
            "C:/Windows/Fonts/trebucbd.ttf",
            nullptr,
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Trebuchet MS.ttf",
            "C:/Windows/Fonts/trebuc.ttf",
            nullptr,
            nullptr,
            nullptr
        }
    },
    {
        "Verdana",
        {
            "/System/Library/Fonts/Supplemental/Verdana Bold.ttf",
            "C:/Windows/Fonts/verdanab.ttf",
            nullptr,
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Verdana.ttf",
            "C:/Windows/Fonts/verdana.ttf",
            nullptr,
            nullptr,
            nullptr
        }
    },
    {
        "Impact",
        {
            "/System/Library/Fonts/Supplemental/Impact.ttf",
            "C:/Windows/Fonts/impact.ttf",
            nullptr,
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Impact.ttf",
            "C:/Windows/Fonts/impact.ttf",
            nullptr,
            nullptr,
            nullptr
        }
    },
    {
        "Futura",
        {
            "/System/Library/Fonts/Supplemental/Futura.ttc",
            nullptr,
            nullptr,
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Futura.ttc",
            nullptr,
            nullptr,
            nullptr,
            nullptr
        }
    },
    {
        "Courier New",
        {
            "/System/Library/Fonts/Supplemental/Courier New Bold.ttf",
            "C:/Windows/Fonts/courbd.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
            nullptr,
            nullptr
        },
        {
            "/System/Library/Fonts/Supplemental/Courier New.ttf",
            "C:/Windows/Fonts/cour.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
            nullptr,
            nullptr
        }
    }
};

std::string first_existing_candidate(const char* const candidates[5]) {
    namespace fs = std::filesystem;
    std::error_code ec;
    for (int i = 0; i < 5; ++i) {
        if (!candidates[i]) continue;
        if (fs::exists(fs::path(candidates[i]), ec)) {
            return candidates[i];
        }
    }
    return {};
}

std::string locate_default_font(std::string_view explicit_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!explicit_path.empty() && fs::exists(fs::path(explicit_path), ec)) {
        return std::string(explicit_path);
    }

    static constexpr const char* kCandidates[] = {
        "assets/fonts/Inter-SemiBold.ttf",
        "assets/fonts/Inter-Bold.ttf",
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    };
    for (const char* c : kCandidates) {
        if (fs::exists(fs::path(c), ec)) {
            return c;
        }
    }
    return {};
}

std::string resolve_font_path(std::string_view family, int32_t weight) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!family.empty() && fs::exists(fs::path(family), ec)) {
        return std::string(family);
    }
    const bool bold = (weight >= 600 || weight <= 0);
    const std::string needle = to_lower_ascii(family);
    if (!needle.empty()) {
        for (const auto& spec : kFontFamilies) {
            if (to_lower_ascii(spec.name) == needle) {
                std::string p = first_existing_candidate(bold ? spec.bold_candidates : spec.regular_candidates);
                if (p.empty()) p = first_existing_candidate(bold ? spec.regular_candidates : spec.bold_candidates);
                if (!p.empty()) return p;
                break;
            }
        }
    }
    return locate_default_font({});
}

// Hard limits so a hostile or accidental input cannot stall or exhaust the render path.
constexpr uint32_t kMaxCanvasDim = 8192;
constexpr float kMinFontPx = 4.0f;
constexpr float kMaxFontPx = 1024.0f;
constexpr size_t kMaxLayoutTextBytes = 8192;
constexpr size_t kMaxLineBytes = 1024;

bool canvas_size_ok(uint32_t width, uint32_t height) {
    return width > 0 && height > 0 && width <= kMaxCanvasDim && height <= kMaxCanvasDim;
}

[[maybe_unused]] float sane(float v, float lo, float hi, float fallback) {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

[[maybe_unused]] std::string_view clamp_utf8(std::string_view s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    size_t n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

template <size_t N>
[[maybe_unused]] std::string_view field_view(const char (&field)[N]) {
    return std::string_view(field, strnlen(field, N));
}

void fill_rect_premul(
    std::vector<uint8_t>& rgba,
    uint32_t canvas_w,
    uint32_t canvas_h,
    int32_t x0,
    int32_t y0,
    int32_t x1,
    int32_t y1,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    float alpha) {
    x0 = std::max(0, x0);
    y0 = std::max(0, y0);
    x1 = std::min(static_cast<int32_t>(canvas_w), x1);
    y1 = std::min(static_cast<int32_t>(canvas_h), y1);
    if (x0 >= x1 || y0 >= y1 || alpha <= 0.001f) return;

    const float sr = (static_cast<float>(r) / 255.0f) * alpha;
    const float sg = (static_cast<float>(g) / 255.0f) * alpha;
    const float sb = (static_cast<float>(b) / 255.0f) * alpha;
    const float inv_a = 1.0f - alpha;

    for (int32_t y = y0; y < y1; ++y) {
        for (int32_t x = x0; x < x1; ++x) {
            const size_t idx = (static_cast<size_t>(y) * canvas_w + static_cast<size_t>(x)) * 4;
            const float dr = static_cast<float>(rgba[idx + 0]) / 255.0f;
            const float dg = static_cast<float>(rgba[idx + 1]) / 255.0f;
            const float db = static_cast<float>(rgba[idx + 2]) / 255.0f;
            const float da = static_cast<float>(rgba[idx + 3]) / 255.0f;
            rgba[idx + 0] = static_cast<uint8_t>(std::lround(std::min(1.0f, sr + dr * inv_a) * 255.0f));
            rgba[idx + 1] = static_cast<uint8_t>(std::lround(std::min(1.0f, sg + dg * inv_a) * 255.0f));
            rgba[idx + 2] = static_cast<uint8_t>(std::lround(std::min(1.0f, sb + db * inv_a) * 255.0f));
            rgba[idx + 3] = static_cast<uint8_t>(std::lround(std::min(1.0f, alpha + da * inv_a) * 255.0f));
        }
    }
}

#ifdef PREZENT_HAS_HARFBUZZ

struct HbFontDeleter {
    void operator()(hb_font_t* f) const { hb_font_destroy(f); }
};
struct HbBufferDeleter {
    void operator()(hb_buffer_t* b) const { hb_buffer_destroy(b); }
};
using HbFontPtr = std::unique_ptr<hb_font_t, HbFontDeleter>;
using HbBufferPtr = std::unique_ptr<hb_buffer_t, HbBufferDeleter>;

HbFontPtr make_sized_font(FT_Face face, float px) {
    const auto size = static_cast<FT_UInt>(std::lround(sane(px, kMinFontPx, kMaxFontPx, kMinFontPx)));
    if (!face || FT_Set_Pixel_Sizes(face, 0, size) != 0) return nullptr;
    return HbFontPtr(hb_ft_font_create_referenced(face));
}

constexpr FT_Int32 kGlyphLoadFlags = FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL | FT_LOAD_NO_BITMAP;
constexpr FT_Int32 kGlyphOutlineFlags = FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL;

struct ShapedGlyph {
    uint32_t glyph_id = 0;
    float x_offset = 0.0f;
    float y_offset = 0.0f;
    float x_advance = 0.0f;
};

struct ShapedLine {
    std::vector<ShapedGlyph> glyphs;
    float width_px = 0.0f;
};

ShapedLine shape_single_line(hb_font_t* hb_font, std::string_view utf8) {
    ShapedLine line;
    if (utf8.empty() || !hb_font) return line;
    utf8 = clamp_utf8(utf8, kMaxLayoutTextBytes);

    const HbBufferPtr owned(hb_buffer_create());
    hb_buffer_t* buf = owned.get();
    hb_buffer_add_utf8(buf, utf8.data(), static_cast<int>(utf8.size()), 0, static_cast<int>(utf8.size()));
    hb_buffer_guess_segment_properties(buf);
    if (prezent::production::contains_rtl_script(utf8)) {
        hb_buffer_set_direction(buf, HB_DIRECTION_RTL);
    }
    hb_shape(hb_font, buf, nullptr, 0);
    if (!hb_buffer_allocation_successful(buf)) return line;

    unsigned int count = 0;
    unsigned int pos_count = 0;
    hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &count);
    hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &pos_count);
    if (!infos || !pos || pos_count != count) return line;

    line.glyphs.reserve(count);
    float pen_x = 0.0f;
    for (unsigned int i = 0; i < count; ++i) {
        ShapedGlyph g;
        g.glyph_id = infos[i].codepoint;
        g.x_offset = static_cast<float>(pos[i].x_offset) / 64.0f;
        g.y_offset = static_cast<float>(pos[i].y_offset) / 64.0f;
        g.x_advance = static_cast<float>(pos[i].x_advance) / 64.0f;
        pen_x += g.x_advance;
        line.glyphs.push_back(g);
    }
    line.width_px = pen_x;
    return line;
}

std::vector<ShapedLine> wrap_paragraph_lines(hb_font_t* hb_font, std::string_view text, float max_width) {
    std::vector<ShapedLine> out;
    if (!hb_font) return out;
    text = clamp_utf8(text, kMaxLayoutTextBytes);
    std::istringstream para_stream{std::string(text)};
    std::string para;
    while (std::getline(para_stream, para)) {
        if (!para.empty() && para.back() == '\r') para.pop_back();
        if (para.empty()) {
            out.push_back(ShapedLine{});
            continue;
        }
        std::istringstream ws(para);
        std::string word;
        std::string current;
        while (ws >> word) {
            std::string candidate = current.empty() ? word : (current + " " + word);
            ShapedLine shaped = shape_single_line(hb_font, candidate);
            if (!current.empty() && (shaped.width_px > max_width || candidate.size() > kMaxLineBytes)) {
                out.push_back(shape_single_line(hb_font, current));
                current = word;
            } else {
                current = std::move(candidate);
            }
        }
        if (!current.empty()) {
            out.push_back(shape_single_line(hb_font, current));
        }
    }
    return out;
}

void blend_glyph_mask(
    std::vector<uint8_t>& rgba,
    uint32_t canvas_w,
    uint32_t canvas_h,
    const FT_Bitmap& bmp,
    int32_t dst_x,
    int32_t dst_y,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    float alpha_scale) {
    if (!bmp.buffer || bmp.pixel_mode != FT_PIXEL_MODE_GRAY || bmp.pitch < 0 ||
        static_cast<unsigned int>(bmp.pitch) < bmp.width || alpha_scale <= 0.001f) {
        return;
    }
    for (unsigned int row = 0; row < bmp.rows; ++row) {
        const int32_t py = dst_y + static_cast<int32_t>(row);
        if (py < 0 || py >= static_cast<int32_t>(canvas_h)) continue;
        const uint8_t* src_row = bmp.buffer + static_cast<size_t>(row) * static_cast<size_t>(bmp.pitch);
        for (unsigned int col = 0; col < bmp.width; ++col) {
            const int32_t px = dst_x + static_cast<int32_t>(col);
            if (px < 0 || px >= static_cast<int32_t>(canvas_w)) continue;
            const float cov = (static_cast<float>(src_row[col]) / 255.0f) * alpha_scale;
            if (cov <= 0.001f) continue;

            const size_t idx = (static_cast<size_t>(py) * canvas_w + static_cast<size_t>(px)) * 4;
            const float src_a = cov;
            const float src_r = (static_cast<float>(r) / 255.0f) * src_a;
            const float src_g = (static_cast<float>(g) / 255.0f) * src_a;
            const float src_b = (static_cast<float>(b) / 255.0f) * src_a;

            const float dst_r = static_cast<float>(rgba[idx + 0]) / 255.0f;
            const float dst_g = static_cast<float>(rgba[idx + 1]) / 255.0f;
            const float dst_b = static_cast<float>(rgba[idx + 2]) / 255.0f;
            const float dst_a = static_cast<float>(rgba[idx + 3]) / 255.0f;

            const float inv_a = 1.0f - src_a;
            rgba[idx + 0] = static_cast<uint8_t>(std::lround(std::min(1.0f, src_r + dst_r * inv_a) * 255.0f));
            rgba[idx + 1] = static_cast<uint8_t>(std::lround(std::min(1.0f, src_g + dst_g * inv_a) * 255.0f));
            rgba[idx + 2] = static_cast<uint8_t>(std::lround(std::min(1.0f, src_b + dst_b * inv_a) * 255.0f));
            rgba[idx + 3] = static_cast<uint8_t>(std::lround(std::min(1.0f, src_a + dst_a * inv_a) * 255.0f));
        }
    }
}

struct StyledLineDrawOpts {
    float box_left = 0.0f;
    float box_width = 0.0f;
    PrezentTextAlign align = PREZENT_TEXT_ALIGN_CENTER;
    RgbaColor text_color{248, 250, 252, 1.0f};
    bool draw_shadow = true;
    RgbaColor shadow_color{0, 0, 0, 0.72f};
    float shadow_dx = 3.0f;
    float shadow_dy = 4.0f;
    float outline_px = 0.0f;
    RgbaColor outline_color{0, 0, 0, 1.0f};
};

void draw_styled_lines(
    FT_Library ft_lib,
    FT_Face face,
    const std::vector<ShapedLine>& lines,
    std::vector<uint8_t>& rgba,
    uint32_t canvas_w,
    uint32_t canvas_h,
    float start_y,
    float line_height,
    const StyledLineDrawOpts& opts) {
    FT_Stroker stroker = nullptr;
    if (ft_lib && opts.outline_px >= 0.35f && opts.outline_color.a > 0.01f) {
        if (FT_Stroker_New(ft_lib, &stroker) == 0) {
            const FT_Fixed radius = static_cast<FT_Fixed>(std::lround(std::clamp(opts.outline_px, 0.35f, 32.0f) * 64.0f));
            FT_Stroker_Set(stroker, radius, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_ROUND, 0);
        }
    }

    const int32_t sdx = static_cast<int32_t>(std::lround(opts.shadow_dx));
    const int32_t sdy = static_cast<int32_t>(std::lround(opts.shadow_dy));

    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        const float baseline_y = start_y + static_cast<float>(li) * line_height;
        float pen_x = opts.box_left;
        if (opts.align == PREZENT_TEXT_ALIGN_CENTER) {
            pen_x = opts.box_left + (opts.box_width - line.width_px) * 0.5f;
        } else if (opts.align == PREZENT_TEXT_ALIGN_RIGHT) {
            pen_x = opts.box_left + (opts.box_width - line.width_px);
        }

        // Pass 1: Optional Drop Shadow + Optional Vector Stroke Outline behind glyph fills
        if (opts.draw_shadow || stroker) {
            float pass_x = pen_x;
            for (const auto& gl : line.glyphs) {
                if (stroker && FT_Load_Glyph(face, gl.glyph_id, kGlyphOutlineFlags) == 0) {
                    FT_Glyph glyph = nullptr;
                    if (FT_Get_Glyph(face->glyph, &glyph) == 0) {
                        if (FT_Glyph_StrokeBorder(&glyph, stroker, 0, 1) == 0 &&
                            FT_Glyph_To_Bitmap(&glyph, FT_RENDER_MODE_NORMAL, nullptr, 1) == 0) {
                            const auto bmg = reinterpret_cast<FT_BitmapGlyph>(glyph);
                            const int32_t ox = static_cast<int32_t>(std::lround(pass_x + gl.x_offset)) + bmg->left;
                            const int32_t oy = static_cast<int32_t>(std::lround(baseline_y - gl.y_offset)) - bmg->top;
                            if (opts.draw_shadow && opts.shadow_color.a > 0.01f) {
                                blend_glyph_mask(rgba, canvas_w, canvas_h, bmg->bitmap, ox + sdx, oy + sdy,
                                                 opts.shadow_color.r, opts.shadow_color.g, opts.shadow_color.b, opts.shadow_color.a);
                            }
                            blend_glyph_mask(rgba, canvas_w, canvas_h, bmg->bitmap, ox, oy,
                                             opts.outline_color.r, opts.outline_color.g, opts.outline_color.b, opts.outline_color.a);
                        }
                        FT_Done_Glyph(glyph);
                    }
                } else if (opts.draw_shadow && opts.shadow_color.a > 0.01f &&
                           FT_Load_Glyph(face, gl.glyph_id, kGlyphLoadFlags) == 0) {
                    const FT_GlyphSlot slot = face->glyph;
                    const int32_t gx = static_cast<int32_t>(std::lround(pass_x + gl.x_offset)) + slot->bitmap_left;
                    const int32_t gy = static_cast<int32_t>(std::lround(baseline_y - gl.y_offset)) - slot->bitmap_top;
                    blend_glyph_mask(rgba, canvas_w, canvas_h, slot->bitmap, gx + sdx, gy + sdy,
                                     opts.shadow_color.r, opts.shadow_color.g, opts.shadow_color.b, opts.shadow_color.a);
                    blend_glyph_mask(rgba, canvas_w, canvas_h, slot->bitmap, gx + (sdx / 2), gy + (sdy / 2),
                                     opts.shadow_color.r, opts.shadow_color.g, opts.shadow_color.b, opts.shadow_color.a * 0.55f);
                }
                pass_x += gl.x_advance;
            }
        }

        // Pass 2: Crisp Foreground Fill
        float fill_x = pen_x;
        for (const auto& gl : line.glyphs) {
            if (FT_Load_Glyph(face, gl.glyph_id, kGlyphLoadFlags) == 0) {
                const FT_GlyphSlot slot = face->glyph;
                const int32_t gx = static_cast<int32_t>(std::lround(fill_x + gl.x_offset)) + slot->bitmap_left;
                const int32_t gy = static_cast<int32_t>(std::lround(baseline_y - gl.y_offset)) - slot->bitmap_top;
                blend_glyph_mask(rgba, canvas_w, canvas_h, slot->bitmap, gx, gy,
                                 opts.text_color.r, opts.text_color.g, opts.text_color.b, opts.text_color.a);
            }
            fill_x += gl.x_advance;
        }
    }

    if (stroker) FT_Stroker_Done(stroker);
}

void draw_lines(
    FT_Face face,
    const std::vector<ShapedLine>& lines,
    std::vector<uint8_t>& rgba,
    uint32_t canvas_w,
    uint32_t canvas_h,
    float start_y,
    float line_height,
    uint8_t r,
    uint8_t g,
    uint8_t b,
    bool draw_shadow) {
    StyledLineDrawOpts opts;
    opts.box_left = 0.0f;
    opts.box_width = static_cast<float>(canvas_w);
    opts.align = PREZENT_TEXT_ALIGN_CENTER;
    opts.text_color = RgbaColor{r, g, b, 1.0f};
    opts.draw_shadow = draw_shadow;
    draw_styled_lines(nullptr, face, lines, rgba, canvas_w, canvas_h, start_y, line_height, opts);
}

#endif

} // namespace

struct DeterministicTextRenderer::Impl {
#ifdef PREZENT_HAS_HARFBUZZ
    FT_Library ft_lib = nullptr;
    FT_Face ft_face = nullptr;
    std::string loaded_font_path;
    std::unordered_map<std::string, FT_Face> face_cache;

    FT_Face face_for(std::string_view family, int32_t weight) {
        if (!ft_lib) return nullptr;
        const std::string path = resolve_font_path(family, weight);
        if (path.empty() || path == loaded_font_path) return ft_face;
        if (auto it = face_cache.find(path); it != face_cache.end()) return it->second;
        FT_Face f = nullptr;
        if (FT_New_Face(ft_lib, path.c_str(), 0, &f) == 0) {
            if (FT_IS_SCALABLE(f)) {
                if (face_cache.size() >= 32) {
                    auto victim = face_cache.begin();
                    FT_Done_Face(victim->second);
                    face_cache.erase(victim);
                }
                face_cache.emplace(path, f);
                return f;
            }
            FT_Done_Face(f);
        }
        return ft_face;
    }
#endif
};

DeterministicTextRenderer::DeterministicTextRenderer() : impl_(new Impl()) {
#ifdef PREZENT_HAS_HARFBUZZ
    if (FT_Init_FreeType(&impl_->ft_lib) == 0) {
        const std::string path = locate_default_font({});
        FT_Face face = nullptr;
        if (!path.empty() && FT_New_Face(impl_->ft_lib, path.c_str(), 0, &face) == 0) {
            if (FT_IS_SCALABLE(face)) {
                impl_->ft_face = face;
                impl_->loaded_font_path = path;
            } else {
                FT_Done_Face(face);
            }
        }
    }
#endif
}

DeterministicTextRenderer::~DeterministicTextRenderer() {
#ifdef PREZENT_HAS_HARFBUZZ
    for (auto& [path, f] : impl_->face_cache) {
        if (f) FT_Done_Face(f);
    }
    impl_->face_cache.clear();
    if (impl_->ft_face) FT_Done_Face(impl_->ft_face);
    if (impl_->ft_lib) FT_Done_FreeType(impl_->ft_lib);
#endif
    delete impl_;
}

bool DeterministicTextRenderer::is_available() const {
#ifdef PREZENT_HAS_HARFBUZZ
    return impl_ && impl_->ft_face != nullptr;
#else
    return false;
#endif
}

std::string DeterministicTextRenderer::active_font_path() const {
#ifdef PREZENT_HAS_HARFBUZZ
    return impl_ ? impl_->loaded_font_path : std::string{};
#else
    return {};
#endif
}

std::vector<std::string> DeterministicTextRenderer::available_font_families() const {
    std::vector<std::string> out;
    out.push_back("System Sans");
    for (size_t i = 1; i < std::size(kFontFamilies); ++i) {
        const auto& spec = kFontFamilies[i];
        if (!first_existing_candidate(spec.bold_candidates).empty() ||
            !first_existing_candidate(spec.regular_candidates).empty()) {
            out.emplace_back(spec.name);
        }
    }
    return out;
}

RenderedBitmap DeterministicTextRenderer::render_slide(
    std::string_view main_text,
    std::string_view reference_footer,
    const SlideRenderStyle& style) {
    RenderedBitmap bmp;
    if (style.width > kMaxCanvasDim || style.height > kMaxCanvasDim) return bmp;
    bmp.width = style.width;
    bmp.height = style.height;
    if (!canvas_size_ok(style.width, style.height)) return bmp;
    bmp.rgba.assign(static_cast<size_t>(style.width) * static_cast<size_t>(style.height) * 4, 0);

#ifdef PREZENT_HAS_HARFBUZZ
    if (!impl_ || !impl_->ft_lib) return bmp;
    if (!style.font_path.empty() && style.font_path != impl_->loaded_font_path) {
        FT_Face new_face = nullptr;
        if (FT_New_Face(impl_->ft_lib, style.font_path.c_str(), 0, &new_face) == 0) {
            if (FT_IS_SCALABLE(new_face)) {
                if (impl_->ft_face) FT_Done_Face(impl_->ft_face);
                impl_->ft_face = new_face;
                impl_->loaded_font_path = style.font_path;
            } else {
                FT_Done_Face(new_face);
            }
        }
    }
    if (!impl_->ft_face) return bmp;

    const float margin_x = sane(style.margin_x_ratio, 0.0f, 0.45f, 0.09f);
    const float margin_y = sane(style.margin_y_ratio, 0.0f, 0.45f, 0.12f);
    const float line_spacing = sane(style.line_spacing_ratio, 0.5f, 4.0f, 1.28f);
    const float max_width = static_cast<float>(style.width) * (1.0f - 2.0f * margin_x);
    const float max_height = static_cast<float>(style.height) * (1.0f - 2.2f * margin_y);

    const float base_px = sane(style.base_font_size, kMinFontPx, kMaxFontPx, 66.0f);
    const float min_px = sane(style.min_font_size, kMinFontPx, base_px, kMinFontPx);
    float font_px = base_px;
    std::vector<ShapedLine> lines;
    if (!main_text.empty()) {
        for (;;) {
            const HbFontPtr hb_font = make_sized_font(impl_->ft_face, font_px);
            lines = wrap_paragraph_lines(hb_font.get(), main_text, max_width);
            const float total_h = static_cast<float>(lines.size()) * (font_px * line_spacing);
            if (total_h <= max_height || font_px <= min_px + 1.0f) break;
            font_px = std::max(min_px, font_px - 4.0f);
        }

        const float line_h = font_px * line_spacing;
        const float block_h = static_cast<float>(lines.size()) * line_h;
        const float start_y = (static_cast<float>(style.height) - block_h) * 0.5f + font_px * 0.82f;

        draw_lines(impl_->ft_face, lines, bmp.rgba, style.width, style.height, start_y, line_h, 248, 250, 252, style.draw_shadow);
        bmp.lines_laid_out = static_cast<int32_t>(lines.size());
        bmp.final_font_size = font_px;
    }

    if (!reference_footer.empty()) {
        const float ref_px = std::max(20.0f, static_cast<float>(style.height) * 0.028f);
        const HbFontPtr hb_font = make_sized_font(impl_->ft_face, ref_px);
        auto ref_lines = wrap_paragraph_lines(hb_font.get(), reference_footer, max_width);
        draw_lines(impl_->ft_face, ref_lines, bmp.rgba, style.width, style.height,
                   static_cast<float>(style.height) * 0.91f, ref_px * 1.2f, 245, 158, 11, true);
    }
#else
    (void)main_text;
    (void)reference_footer;
#endif
    return bmp;
}

RenderedBitmap DeterministicTextRenderer::render_styled_overlay(
    const PrezentRenderSnapshot& snap,
    uint32_t width,
    uint32_t height) {
    RenderedBitmap bmp;
    if (width > kMaxCanvasDim || height > kMaxCanvasDim) return bmp;
    bmp.width = width;
    bmp.height = height;
    if (!canvas_size_ok(width, height)) return bmp;
    bmp.rgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    if (snap.is_blackout) return bmp;

#ifdef PREZENT_HAS_HARFBUZZ
    if (!impl_ || !impl_->ft_face) return bmp;

    const float scale_1080 = static_cast<float>(height) / 1080.0f;
    const bool has_theme_params = std::isfinite(snap.theme_box_w) && snap.theme_box_w > 0.05f &&
                                  std::isfinite(snap.theme_font_size_ratio) && snap.theme_font_size_ratio > 0.005f;

    // Layer 4: Slide Layer (or Logo) with Full Visual Theme Engine + Legal Copyright Footer
    const bool show_slide = snap.is_logo_active ||
                            ((snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0 && snap.live_slide_text[0] != '\0');
    if (show_slide) {
        std::string txt_storage;
        std::string_view txt = snap.is_logo_active ? std::string_view("PREZENT") : field_view(snap.live_slide_text);
        if (!snap.is_logo_active && has_theme_params && snap.theme_uppercase != 0) {
            txt_storage = to_upper_ascii(txt);
            txt = txt_storage;
        }
        const std::string_view ref = snap.is_logo_active ? std::string_view("") : field_view(snap.live_reference);
        const std::string_view copyright = snap.is_logo_active ? std::string_view("") : field_view(snap.copyright_overlay_text);

        FT_Face slide_face = (!snap.is_logo_active && has_theme_params)
            ? impl_->face_for(field_view(snap.theme_font_family), snap.theme_font_weight)
            : impl_->ft_face;
        if (!slide_face) slide_face = impl_->ft_face;

        const bool is_lower_third = (!snap.is_logo_active && snap.theme_style == PREZENT_THEME_LOWER_THIRD);
        const float def_bx = is_lower_third ? 0.05f : 0.09f;
        const float def_by = is_lower_third ? 0.76f : 0.12f;
        const float def_bw = is_lower_third ? 0.90f : 0.82f;
        const float def_bh = is_lower_third ? 0.20f : 0.76f;

        const float bx = has_theme_params ? sane(snap.theme_box_x, 0.0f, 0.90f, def_bx) : def_bx;
        const float by = has_theme_params ? sane(snap.theme_box_y, 0.0f, 0.90f, def_by) : def_by;
        const float bw = has_theme_params ? sane(snap.theme_box_w, 0.10f, 1.0f - bx, def_bw) : def_bw;
        const float bh = has_theme_params ? sane(snap.theme_box_h, 0.08f, 1.0f - by, def_bh) : def_bh;

        const float box_left = static_cast<float>(width) * bx;
        const float box_top = static_cast<float>(height) * by;
        const float box_w = static_cast<float>(width) * bw;
        const float box_h = static_cast<float>(height) * bh;

        const RgbaColor scrim = has_theme_params
            ? parse_hex_color(field_view(snap.theme_scrim_color),
                              is_lower_third ? RgbaColor{11, 13, 18, 0.86f} : RgbaColor{0, 0, 0, 0.0f})
            : (is_lower_third ? RgbaColor{11, 13, 18, 0.86f} : RgbaColor{0, 0, 0, 0.0f});

        if (!snap.is_logo_active && scrim.a > 0.01f) {
            const int32_t sx0 = static_cast<int32_t>(std::lround(box_left));
            const int32_t sy0 = static_cast<int32_t>(std::lround(box_top));
            const int32_t sx1 = static_cast<int32_t>(std::lround(box_left + box_w));
            const int32_t sy1 = static_cast<int32_t>(std::lround(box_top + box_h));
            fill_rect_premul(bmp.rgba, width, height, sx0, sy0, sx1, sy1, scrim.r, scrim.g, scrim.b, scrim.a);
            if (is_lower_third) {
                const int32_t line_h = std::max(2, static_cast<int32_t>(std::lround(4.0f * scale_1080)));
                fill_rect_premul(bmp.rgba, width, height, sx0, sy0, sx1, sy0 + line_h, 34, 211, 238, 0.95f);
            }
        }

        const float def_ratio = snap.is_logo_active ? 0.11f : (is_lower_third ? 0.042f : 0.062f);
        const float font_ratio = (!snap.is_logo_active && has_theme_params)
            ? sane(snap.theme_font_size_ratio, 0.015f, 0.25f, def_ratio)
            : def_ratio;
        const float line_spacing = (!snap.is_logo_active && has_theme_params)
            ? sane(snap.theme_line_spacing_ratio, 0.85f, 2.5f, is_lower_third ? 1.24f : 1.28f)
            : (is_lower_third ? 1.24f : 1.28f);

        const float inner_pad_x = (scrim.a > 0.01f) ? std::max(12.0f, box_w * 0.035f) : 0.0f;
        const float inner_pad_y = (scrim.a > 0.01f) ? std::max(8.0f, box_h * 0.06f) : 0.0f;
        const float text_left = box_left + inner_pad_x;
        const float text_top = box_top + inner_pad_y;
        const float text_w = std::max(32.0f, box_w - 2.0f * inner_pad_x);
        const float text_h = std::max(24.0f, box_h - 2.0f * inner_pad_y);

        const std::string_view sec_sv = (!snap.is_logo_active && snap.live_secondary_text[0] != '\0')
            ? field_view(snap.live_secondary_text)
            : std::string_view{};
        const float sec_ratio = (has_theme_params && snap.theme_secondary_font_size_ratio >= 0.015f && snap.theme_secondary_font_size_ratio <= 0.20f)
            ? snap.theme_secondary_font_size_ratio
            : 0.044f;

        const float base_px = sane(static_cast<float>(height) * font_ratio, kMinFontPx, kMaxFontPx, 48.0f);
        const float min_px = std::min(base_px, std::max(12.0f, static_cast<float>(height) * 0.022f));
        const float sec_base_px = sane(static_cast<float>(height) * sec_ratio, kMinFontPx, kMaxFontPx, 34.0f);
        float font_px = base_px;
        float sec_px = sec_base_px;
        std::vector<ShapedLine> lines;
        std::vector<ShapedLine> sec_lines;
        const float sec_gap = sec_sv.empty() ? 0.0f : std::max(8.0f, static_cast<float>(height) * 0.018f);

        for (;;) {
            const HbFontPtr hb_font = make_sized_font(slide_face, font_px);
            lines = wrap_paragraph_lines(hb_font.get(), txt, text_w);
            if (is_lower_third && lines.size() > 2) lines.resize(2);

            float total_h = static_cast<float>(lines.size()) * (font_px * line_spacing);
            if (!sec_sv.empty()) {
                const float ratio_scale = font_px / std::max(1.0f, base_px);
                sec_px = std::max(11.0f, sec_base_px * ratio_scale);
                const HbFontPtr sec_font = make_sized_font(slide_face, sec_px);
                sec_lines = wrap_paragraph_lines(sec_font.get(), sec_sv, text_w);
                if (is_lower_third && sec_lines.size() > 1) sec_lines.resize(1);
                total_h += sec_gap + static_cast<float>(sec_lines.size()) * (sec_px * line_spacing);
            }
            if (total_h <= text_h || font_px <= min_px + 1.0f) break;
            font_px = std::max(min_px, font_px - std::max(2.0f, 4.0f * scale_1080));
        }

        const float line_h = font_px * line_spacing;
        const float sec_line_h = sec_px * line_spacing;
        const float primary_block_h = static_cast<float>(lines.size()) * line_h;
        const float sec_block_h = sec_lines.empty() ? 0.0f : (sec_gap + static_cast<float>(sec_lines.size()) * sec_line_h);
        const float block_h = primary_block_h + sec_block_h;
        const auto valign = (!snap.is_logo_active && has_theme_params)
            ? static_cast<PrezentVerticalAlign>(std::clamp(snap.theme_vertical_align, 0, 2))
            : PREZENT_VALIGN_MIDDLE;

        float start_y = text_top + (text_h - block_h) * 0.5f + font_px * 0.82f;
        if (valign == PREZENT_VALIGN_TOP) {
            start_y = text_top + font_px * 0.90f;
        } else if (valign == PREZENT_VALIGN_BOTTOM) {
            start_y = text_top + std::max(0.0f, text_h - block_h) + font_px * 0.82f;
        }

        StyledLineDrawOpts opts;
        opts.box_left = text_left;
        opts.box_width = text_w;
        opts.align = (!snap.is_logo_active && has_theme_params)
            ? static_cast<PrezentTextAlign>(std::clamp(snap.theme_text_align, 0, 2))
            : PREZENT_TEXT_ALIGN_CENTER;
        opts.text_color = (!snap.is_logo_active && has_theme_params)
            ? parse_hex_color(field_view(snap.theme_text_color), RgbaColor{248, 250, 252, 1.0f})
            : RgbaColor{248, 250, 252, 1.0f};
        opts.draw_shadow = (!snap.is_logo_active && has_theme_params) ? (snap.theme_draw_shadow != 0) : true;
        opts.shadow_color = (!snap.is_logo_active && has_theme_params)
            ? parse_hex_color(field_view(snap.theme_shadow_color), RgbaColor{0, 0, 0, 0.72f})
            : RgbaColor{0, 0, 0, 0.72f};
        opts.shadow_dx = ((!snap.is_logo_active && has_theme_params) ? sane(snap.theme_shadow_offset_x, -24.0f, 24.0f, 3.0f) : 3.0f) * scale_1080;
        opts.shadow_dy = ((!snap.is_logo_active && has_theme_params) ? sane(snap.theme_shadow_offset_y, -24.0f, 24.0f, 4.0f) : 4.0f) * scale_1080;
        opts.outline_px = ((!snap.is_logo_active && has_theme_params) ? sane(snap.theme_outline_width, 0.0f, 16.0f, 0.0f) : 0.0f) * scale_1080;
        opts.outline_color = (!snap.is_logo_active && has_theme_params)
            ? parse_hex_color(field_view(snap.theme_outline_color), RgbaColor{0, 0, 0, 1.0f})
            : RgbaColor{0, 0, 0, 1.0f};

        draw_styled_lines(impl_->ft_lib, slide_face, lines, bmp.rgba, width, height, start_y, line_h, opts);
        if (!sec_lines.empty()) {
            StyledLineDrawOpts sec_opts = opts;
            sec_opts.text_color = parse_hex_color(
                field_view(snap.theme_secondary_text_color), RgbaColor{103, 232, 249, 0.96f});
            const float sec_start_y = start_y + primary_block_h + sec_gap + (sec_px - font_px) * 0.25f;
            draw_styled_lines(impl_->ft_lib, slide_face, sec_lines, bmp.rgba, width, height, sec_start_y, sec_line_h, sec_opts);
        }
        bmp.lines_laid_out = static_cast<int32_t>(lines.size() + sec_lines.size());
        bmp.final_font_size = font_px;

        // Legal Copyright / CCLI Footer Overlay (takes precedence over amber reference footer on songs)
        if (!copyright.empty() && !is_lower_third) {
            const float c_px = std::max(11.0f, static_cast<float>(height) * 0.021f);
            const HbFontPtr c_font = make_sized_font(impl_->ft_face, c_px);
            auto c_lines = wrap_paragraph_lines(c_font.get(), copyright, static_cast<float>(width) * 0.88f);
            if (c_lines.size() > 2) c_lines.resize(2);
            const float c_line_h = c_px * 1.26f;
            const float c_total_h = static_cast<float>(c_lines.size()) * c_line_h;
            const float c_start_y = static_cast<float>(height) * 0.965f - c_total_h + c_px * 0.82f;
            StyledLineDrawOpts copts;
            copts.box_left = static_cast<float>(width) * 0.06f;
            copts.box_width = static_cast<float>(width) * 0.88f;
            copts.align = opts.align;
            copts.text_color = RgbaColor{226, 232, 240, 0.84f};
            copts.draw_shadow = true;
            copts.shadow_color = RgbaColor{0, 0, 0, 0.82f};
            copts.shadow_dx = 1.5f * scale_1080;
            copts.shadow_dy = 2.0f * scale_1080;
            draw_styled_lines(impl_->ft_lib, impl_->ft_face, c_lines, bmp.rgba, width, height, c_start_y, c_line_h, copts);
        } else if (!ref.empty() && !is_lower_third) {
            const float ref_px = std::max(14.0f, static_cast<float>(height) * 0.028f);
            const HbFontPtr hb_font = make_sized_font(impl_->ft_face, ref_px);
            auto ref_lines = wrap_paragraph_lines(hb_font.get(), ref, static_cast<float>(width) * 0.84f);
            draw_lines(impl_->ft_face, ref_lines, bmp.rgba, width, height,
                       static_cast<float>(height) * 0.91f, ref_px * 1.2f, 245, 158, 11, true);
        }
    }

    // Layer 5: Announcements Layer
    if ((snap.active_layers_mask & PREZENT_LAYER_ANNOUNCEMENTS) != 0 && snap.announcement_text[0] != '\0') {
        const int32_t y0 = static_cast<int32_t>(static_cast<float>(height) * 0.16f);
        const int32_t y1 = static_cast<int32_t>(static_cast<float>(height) * 0.84f);
        const int32_t x0 = static_cast<int32_t>(static_cast<float>(width) * 0.10f);
        const int32_t x1 = static_cast<int32_t>(static_cast<float>(width) * 0.90f);
        fill_rect_premul(bmp.rgba, width, height, x0, y0, x1, y1, 18, 22, 32, 0.92f);
        fill_rect_premul(bmp.rgba, width, height, x0, y0, x1, y0 + 5, 251, 146, 60, 0.95f);

        const float px = std::max(24.0f, static_cast<float>(height) * 0.052f);
        const HbFontPtr hb_font = make_sized_font(impl_->ft_face, px);
        auto lines = wrap_paragraph_lines(hb_font.get(), field_view(snap.announcement_text), static_cast<float>(x1 - x0) * 0.86f);
        const float line_h = px * 1.28f;
        const float start_y = (static_cast<float>(y0 + y1) - static_cast<float>(lines.size()) * line_h) * 0.5f + px * 0.80f;
        draw_lines(impl_->ft_face, lines, bmp.rgba, width, height, start_y, line_h, 248, 250, 252, true);
    }

    // Layer 6: Persistent Props Overlay
    if ((snap.active_layers_mask & PREZENT_LAYER_PROPS) != 0 && snap.active_props_text[0] != '\0') {
        const int32_t py0 = static_cast<int32_t>(static_cast<float>(height) * 0.04f);
        const int32_t py1 = static_cast<int32_t>(static_cast<float>(height) * 0.115f);
        const int32_t px0 = static_cast<int32_t>(static_cast<float>(width) * 0.62f);
        const int32_t px1 = static_cast<int32_t>(static_cast<float>(width) * 0.96f);
        fill_rect_premul(bmp.rgba, width, height, px0, py0, px1, py1, 15, 23, 42, 0.85f);
        fill_rect_premul(bmp.rgba, width, height, px0, py0, px0 + 4, py1, 34, 211, 238, 1.0f);

        const float px = std::max(16.0f, static_cast<float>(height) * 0.026f);
        const HbFontPtr hb_font = make_sized_font(impl_->ft_face, px);
        auto line = shape_single_line(hb_font.get(), field_view(snap.active_props_text));

        float pen_x = static_cast<float>(px0 + 18);
        const float baseline_y = static_cast<float>(py0 + py1) * 0.5f + px * 0.34f;
        for (const auto& gl : line.glyphs) {
            if (pen_x > static_cast<float>(px1 - 12)) break;
            if (FT_Load_Glyph(impl_->ft_face, gl.glyph_id, kGlyphLoadFlags) == 0) {
                const FT_GlyphSlot slot = impl_->ft_face->glyph;
                const int32_t gx = static_cast<int32_t>(std::lround(pen_x + gl.x_offset)) + slot->bitmap_left;
                const int32_t gy = static_cast<int32_t>(std::lround(baseline_y - gl.y_offset)) - slot->bitmap_top;
                blend_glyph_mask(bmp.rgba, width, height, slot->bitmap, gx, gy, 248, 250, 252, 1.0f);
            }
            pen_x += gl.x_advance;
        }
    }

    // Layer 7: Real-Time Messages / Nursery Alerts / 2-Line Live Captions Banner
    if ((snap.active_layers_mask & PREZENT_LAYER_MESSAGES) != 0 && snap.active_message_text[0] != '\0') {
        const int32_t mx0 = static_cast<int32_t>(static_cast<float>(width) * 0.14f);
        const int32_t mx1 = static_cast<int32_t>(static_cast<float>(width) * 0.86f);
        const float px = std::max(18.0f, static_cast<float>(height) * 0.032f);
        const HbFontPtr hb_font = make_sized_font(impl_->ft_face, px);
        auto lines = wrap_paragraph_lines(hb_font.get(), field_view(snap.active_message_text), static_cast<float>(mx1 - mx0) * 0.92f);
        if (lines.size() > 2) lines.resize(2);
        if (!lines.empty()) {
            const float line_h = px * 1.24f;
            const int32_t my0 = static_cast<int32_t>(static_cast<float>(height) * 0.03f);
            const float target_h = lines.size() > 1
                ? std::max(static_cast<float>(height) * 0.125f, line_h * 2.0f + px * 0.95f)
                : static_cast<float>(height) * 0.09f;
            const int32_t my1 = std::min(static_cast<int32_t>(height), my0 + static_cast<int32_t>(std::lround(target_h)));
            fill_rect_premul(bmp.rgba, width, height, mx0, my0, mx1, my1, 180, 83, 9, 0.94f);
            fill_rect_premul(bmp.rgba, width, height, mx0, my1 - 4, mx1, my1, 251, 191, 36, 1.0f);

            const float block_h = static_cast<float>(lines.size()) * line_h;
            const float start_y = static_cast<float>(my0) + (static_cast<float>(my1 - my0 - 4) - block_h) * 0.5f + px * 0.80f;
            draw_lines(impl_->ft_face, lines, bmp.rgba, width, height, start_y, line_h, 255, 255, 255, true);
        }
    }

    // Layer 8: Mask Layer
    if (snap.mask_enabled && (snap.active_layers_mask & PREZENT_LAYER_MASK) != 0) {
        const int32_t bar = static_cast<int32_t>(static_cast<float>(height) * 0.09f);
        fill_rect_premul(bmp.rgba, width, height, 0, 0, static_cast<int32_t>(width), bar, 0, 0, 0, 1.0f);
        fill_rect_premul(bmp.rgba, width, height, 0, static_cast<int32_t>(height) - bar, static_cast<int32_t>(width), static_cast<int32_t>(height), 0, 0, 0, 1.0f);
    }
#endif
    return bmp;
}

RenderedBitmap DeterministicTextRenderer::render_theme_preview(
    const PrezentThemeConfig& theme,
    std::string_view sample_text,
    std::string_view copyright_text,
    uint32_t width,
    uint32_t height) {
    RenderedBitmap out;
    if (width > kMaxCanvasDim || height > kMaxCanvasDim) return out;
    if (!canvas_size_ok(width, height)) return out;

    PrezentRenderSnapshot snap{};
    snap.active_layers_mask = PREZENT_LAYER_SLIDE | PREZENT_LAYER_SCREEN_COLOR;
    snap.theme_style = theme.layout_style;
    snap.transparent_background = (theme.transparent_bg != 0);
    snap.theme_font_size_ratio = theme.font_size_ratio;
    snap.theme_line_spacing_ratio = theme.line_spacing_ratio;
    snap.theme_box_x = theme.box_x;
    snap.theme_box_y = theme.box_y;
    snap.theme_box_w = theme.box_w;
    snap.theme_box_h = theme.box_h;
    snap.theme_outline_width = theme.outline_width;
    snap.theme_shadow_offset_x = theme.shadow_offset_x;
    snap.theme_shadow_offset_y = theme.shadow_offset_y;
    snap.theme_text_align = static_cast<int32_t>(theme.text_align);
    snap.theme_vertical_align = static_cast<int32_t>(theme.vertical_align);
    snap.theme_font_weight = theme.font_weight;
    snap.theme_uppercase = theme.uppercase;
    snap.theme_draw_shadow = theme.draw_shadow;
    snap.theme_secondary_font_size_ratio = theme.secondary_font_size_ratio;

    auto copy_buf = [](char* dst, size_t cap, std::string_view src) {
        if (!dst || cap == 0) return;
        const size_t n = std::min(src.size(), cap - 1);
        std::memcpy(dst, src.data(), n);
        dst[n] = '\0';
    };
    copy_buf(snap.theme_id, sizeof(snap.theme_id), field_view(theme.id));
    copy_buf(snap.theme_font_family, sizeof(snap.theme_font_family), field_view(theme.font_family));
    copy_buf(snap.theme_text_color, sizeof(snap.theme_text_color), field_view(theme.text_color));
    copy_buf(snap.theme_secondary_text_color, sizeof(snap.theme_secondary_text_color), field_view(theme.secondary_text_color));
    copy_buf(snap.theme_outline_color, sizeof(snap.theme_outline_color), field_view(theme.outline_color));
    copy_buf(snap.theme_shadow_color, sizeof(snap.theme_shadow_color), field_view(theme.shadow_color));
    copy_buf(snap.theme_scrim_color, sizeof(snap.theme_scrim_color), field_view(theme.scrim_color));
    copy_buf(snap.theme_background_color, sizeof(snap.theme_background_color), field_view(theme.background_color));
    copy_buf(snap.live_slide_text, sizeof(snap.live_slide_text),
             sample_text.empty() ? std::string_view("Amazing grace, how sweet the sound\nThat saved a wretch like me") : sample_text);
    copy_buf(snap.copyright_overlay_text, sizeof(snap.copyright_overlay_text), copyright_text);

    RenderedBitmap overlay = render_styled_overlay(snap, width, height);
    out.width = width;
    out.height = height;
    out.lines_laid_out = overlay.lines_laid_out;
    out.final_font_size = overlay.final_font_size;
    out.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);

    // Fill preview backdrop (alpha checkerboard for transparent lower-third themes, else subtle atmospheric solid)
    const RgbaColor bg = parse_hex_color(field_view(theme.background_color), RgbaColor{11, 13, 18, 1.0f});
    const uint32_t tile = std::max<uint32_t>(12, height / 22);
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const size_t idx = (static_cast<size_t>(y) * width + x) * 4;
            uint8_t br = bg.r, bgc = bg.g, bb = bg.b;
            if (theme.transparent_bg != 0) {
                const bool light_sq = (((x / tile) + (y / tile)) & 1u) == 0;
                br = light_sq ? 38 : 24;
                bgc = light_sq ? 44 : 29;
                bb = light_sq ? 56 : 38;
            }
            // Composite premultiplied overlay on top of opaque preview backdrop
            const float sr = static_cast<float>(overlay.rgba[idx + 0]) / 255.0f;
            const float sg = static_cast<float>(overlay.rgba[idx + 1]) / 255.0f;
            const float sb = static_cast<float>(overlay.rgba[idx + 2]) / 255.0f;
            const float sa = static_cast<float>(overlay.rgba[idx + 3]) / 255.0f;
            const float inv = 1.0f - sa;
            out.rgba[idx + 0] = static_cast<uint8_t>(std::lround(std::min(1.0f, sr + (static_cast<float>(br) / 255.0f) * inv) * 255.0f));
            out.rgba[idx + 1] = static_cast<uint8_t>(std::lround(std::min(1.0f, sg + (static_cast<float>(bgc) / 255.0f) * inv) * 255.0f));
            out.rgba[idx + 2] = static_cast<uint8_t>(std::lround(std::min(1.0f, sb + (static_cast<float>(bb) / 255.0f) * inv) * 255.0f));
            out.rgba[idx + 3] = 255;
        }
    }
    return out;
}

RenderedBitmap DeterministicTextRenderer::render_stage_display(
    const PrezentStageSnapshot& stage,
    uint32_t width,
    uint32_t height) {
    return render_stage_display(stage, nullptr, width, height);
}

RenderedBitmap DeterministicTextRenderer::render_stage_display(
    const PrezentStageSnapshot& stage,
    const PrezentStageLayoutConfig* custom_layout,
    uint32_t width,
    uint32_t height) {
    RenderedBitmap bmp;
    if (width > kMaxCanvasDim || height > kMaxCanvasDim) return bmp;
    if (!canvas_size_ok(width, height)) return bmp;
    bmp.width = width;
    bmp.height = height;
    bmp.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);

    // 1. Deep Booth Obsidian background (#080A0F, opaque)
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < pixel_count; ++i) {
        bmp.rgba[i * 4 + 0] = 8;
        bmp.rgba[i * 4 + 1] = 10;
        bmp.rgba[i * 4 + 2] = 15;
        bmp.rgba[i * 4 + 3] = 255;
    }

    const int32_t W = static_cast<int32_t>(width);
    const int32_t H = static_cast<int32_t>(height);
    const float s = static_cast<float>(height) / 1080.0f;
    const int32_t pad = std::max(10, static_cast<int32_t>(std::lround(20.0f * s)));
    const int32_t gap = std::max(8, static_cast<int32_t>(std::lround(16.0f * s)));
    const int32_t border = std::max(1, static_cast<int32_t>(std::lround(2.0f * s)));
    const int32_t accent_w = std::max(2, static_cast<int32_t>(std::lround(4.0f * s)));
    const bool has_cur = stage.current_slide_text[0] != '\0';
    const bool has_stage_msg = stage.stage_message[0] != '\0';

    auto draw_card = [&](int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                         uint8_t fr, uint8_t fg, uint8_t fb,
                         uint8_t br, uint8_t bg, uint8_t bb, int32_t bw) {
        fill_rect_premul(bmp.rgba, width, height, x0, y0, x1, y1, br, bg, bb, 1.0f);
        fill_rect_premul(bmp.rgba, width, height, x0 + bw, y0 + bw, x1 - bw, y1 - bw, fr, fg, fb, 1.0f);
    };

#ifdef PREZENT_HAS_HARFBUZZ
    FT_Face bold_face = (impl_ && impl_->ft_face) ? impl_->face_for("System Sans", 700) : nullptr;
    if (!bold_face && impl_) bold_face = impl_->ft_face;
    FT_Face mono_face = (impl_ && impl_->ft_face) ? impl_->face_for("Courier New", 700) : nullptr;
    if (!mono_face) mono_face = bold_face;

    auto draw_fitted_box = [&](FT_Face face, std::string_view text,
                               int32_t bx0, int32_t by0, int32_t bx1, int32_t by1,
                               float max_px, float min_px, float line_spacing,
                               PrezentTextAlign align, PrezentVerticalAlign valign,
                               RgbaColor color, bool shadow) {
        if (!impl_ || !face || text.empty() || bx1 <= bx0 + 16 || by1 <= by0 + 12) return;
        const float bw = static_cast<float>(bx1 - bx0);
        const float bh = static_cast<float>(by1 - by0);
        float px = std::clamp(max_px, kMinFontPx, kMaxFontPx);
        const float floor_px = std::min(px, std::max(kMinFontPx, min_px));
        std::vector<ShapedLine> lines;
        for (;;) {
            const HbFontPtr hb_font = make_sized_font(face, px);
            lines = wrap_paragraph_lines(hb_font.get(), text, bw);
            const float total_h = static_cast<float>(lines.size()) * (px * line_spacing);
            if (total_h <= bh || px <= floor_px + 0.5f) break;
            px = std::max(floor_px, px - std::max(2.0f, 4.0f * s));
        }
        const float line_h = px * line_spacing;
        const size_t max_lines = std::max<size_t>(1, static_cast<size_t>(bh / std::max(1.0f, line_h)));
        if (lines.size() > max_lines) lines.resize(max_lines);
        const float block_h = static_cast<float>(lines.size()) * line_h;
        float start_y = static_cast<float>(by0) + (bh - block_h) * 0.5f + px * 0.82f;
        if (valign == PREZENT_VALIGN_TOP) {
            start_y = static_cast<float>(by0) + px * 0.90f;
        } else if (valign == PREZENT_VALIGN_BOTTOM) {
            start_y = static_cast<float>(by0) + std::max(0.0f, bh - block_h) + px * 0.82f;
        }
        StyledLineDrawOpts opts;
        opts.box_left = static_cast<float>(bx0);
        opts.box_width = bw;
        opts.align = align;
        opts.text_color = color;
        opts.draw_shadow = shadow;
        opts.shadow_color = RgbaColor{0, 0, 0, 0.70f};
        opts.shadow_dx = 2.0f * s;
        opts.shadow_dy = 3.0f * s;
        draw_styled_lines(impl_->ft_lib, face, lines, bmp.rgba, width, height, start_y, line_h, opts);
    };
#endif

    // Tier 3.4 Custom Stage Layout path: honor operator-edited normalized widget rectangles, visibility & font scale!
    if (custom_layout && custom_layout->widget_count > 0) {
        const int32_t count = std::min<int32_t>(custom_layout->widget_count, 8);
        const int32_t card_pad = std::max(10, static_cast<int32_t>(std::lround(20.0f * s)));
        const int32_t label_h = std::max(18, static_cast<int32_t>(std::lround(32.0f * s)));
        const float label_px = std::max(10.0f, 18.0f * s);
        for (int32_t i = 0; i < count; ++i) {
            const auto& wg = custom_layout->widgets[i];
            if (!wg.visible) continue;
            const std::string_view wid = field_view(wg.widget_id);
            const float wx = std::clamp(wg.x, 0.0f, 0.95f);
            const float wy = std::clamp(wg.y, 0.0f, 0.95f);
            const float ww = std::clamp(wg.w, 0.05f, 1.0f - wx);
            const float wh = std::clamp(wg.h, 0.02f, 1.0f - wy);
            const float fscale = std::clamp(wg.font_scale > 0.01f ? wg.font_scale : 1.0f, 0.4f, 2.5f);
            const int32_t x0 = static_cast<int32_t>(std::lround(wx * static_cast<float>(W)));
            const int32_t y0 = static_cast<int32_t>(std::lround(wy * static_cast<float>(H)));
            const int32_t x1 = static_cast<int32_t>(std::lround((wx + ww) * static_cast<float>(W)));
            const int32_t y1 = static_cast<int32_t>(std::lround((wy + wh) * static_cast<float>(H)));
            const RgbaColor custom_col = parse_hex_color(field_view(wg.color), RgbaColor{248, 250, 252, 1.0f});

            if (wid == "progress_bar") {
                draw_card(x0, y0, x1, y1, 20, 25, 36, 37, 44, 61, 1);
                const float prog = std::clamp(stage.slide_progress_0_to_1, 0.0f, 1.0f);
                const int32_t fill_x1 = x0 + static_cast<int32_t>(std::lround(static_cast<float>(x1 - x0) * prog));
                if (fill_x1 > x0 + 2) {
                    fill_rect_premul(bmp.rgba, width, height, x0 + 1, y0 + 1, fill_x1 - 1, y1 - 1,
                                     custom_col.r, custom_col.g, custom_col.b, 0.95f);
                }
                continue;
            }

            if (wid == "current_slide") {
                draw_card(x0, y0, x1, y1, 18, 22, 32,
                          has_cur ? 239 : 37, has_cur ? 68 : 44, has_cur ? 68 : 61,
                          has_cur ? std::max(2, border + 1) : border);
            } else if (wid == "stage_message" && has_stage_msg) {
                draw_card(x0, y0, x1, y1, 45, 28, 14, 245, 158, 11, std::max(2, border + 1));
            } else {
                draw_card(x0, y0, x1, y1, 18, 22, 32, 37, 44, 61, border);
            }

#ifdef PREZENT_HAS_HARFBUZZ
            if (wid == "current_slide") {
                std::string hdr = "CURRENT SLIDE";
                if (stage.current_group_label[0] != '\0') hdr += "  •  " + to_upper_ascii(field_view(stage.current_group_label));
                draw_fitted_box(bold_face, hdr, x0 + card_pad, y0 + 8, x1 - card_pad, y0 + 8 + label_h,
                                label_px, 10.0f, 1.15f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                                has_cur ? RgbaColor{248, 113, 113, 1.0f} : RgbaColor{148, 163, 184, 1.0f}, false);
                std::string body = has_cur ? std::string(field_view(stage.current_slide_text)) : "(Clear / Standby)";
                if (has_cur && stage.current_secondary_text[0] != '\0') {
                    body += "\n" + std::string(field_view(stage.current_secondary_text));
                }
                draw_fitted_box(bold_face, body, x0 + card_pad, y0 + 10 + label_h, x1 - card_pad, y1 - card_pad,
                                std::max(22.0f, 68.0f * s * fscale), 14.0f, 1.24f,
                                PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_MIDDLE, custom_col, true);
            } else if (wid == "next_slide") {
                std::string hdr = "NEXT SLIDE";
                if (stage.next_group_label[0] != '\0') hdr += "  •  " + to_upper_ascii(field_view(stage.next_group_label));
                draw_fitted_box(bold_face, hdr, x0 + card_pad, y0 + 8, x1 - card_pad, y0 + 8 + label_h,
                                label_px, 10.0f, 1.15f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                                RgbaColor{34, 211, 238, 0.92f}, false);
                const std::string_view body = stage.next_slide_text[0] != '\0' ? field_view(stage.next_slide_text) : std::string_view("—");
                draw_fitted_box(impl_->ft_face, body, x0 + card_pad, y0 + 10 + label_h, x1 - card_pad, y1 - card_pad,
                                std::max(18.0f, 44.0f * s * fscale), 13.0f, 1.26f,
                                PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP, custom_col, false);
            } else if (wid == "clock") {
                const std::string_view clk = stage.system_clock[0] != '\0' ? field_view(stage.system_clock) : std::string_view("--:--");
                draw_fitted_box(mono_face, clk, x0 + 10, y0 + 4, x1 - 10, y1 - 4,
                                std::max(18.0f, 44.0f * s * fscale), 12.0f, 1.1f,
                                PREZENT_TEXT_ALIGN_CENTER, PREZENT_VALIGN_MIDDLE, custom_col, false);
            } else if (wid == "timer") {
                const std::string_view tmr = stage.primary_timer_text[0] != '\0' ? field_view(stage.primary_timer_text) : std::string_view("00:00");
                const RgbaColor tcol = stage.timer_is_overrun ? RgbaColor{239, 68, 68, 1.0f} : custom_col;
                draw_fitted_box(mono_face, tmr, x0 + 10, y0 + 4, x1 - 10, y1 - 4,
                                std::max(20.0f, 52.0f * s * fscale), 12.0f, 1.1f,
                                PREZENT_TEXT_ALIGN_CENTER, PREZENT_VALIGN_MIDDLE, tcol, false);
            } else if (wid == "notes") {
                draw_fitted_box(bold_face, "SLIDE NOTES / CHORDS", x0 + card_pad, y0 + 6, x1 - card_pad, y0 + 6 + label_h,
                                std::max(10.0f, 16.0f * s), 10.0f, 1.1f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                                RgbaColor{148, 163, 184, 1.0f}, false);
                const std::string_view notes_sv = stage.slide_notes[0] != '\0' ? field_view(stage.slide_notes)
                    : (stage.current_chords_text[0] != '\0' ? field_view(stage.current_chords_text) : std::string_view("—"));
                draw_fitted_box(impl_->ft_face, notes_sv, x0 + card_pad, y0 + 6 + label_h, x1 - card_pad, y1 - 8,
                                std::max(14.0f, 26.0f * s * fscale), 11.0f, 1.22f,
                                PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP, custom_col, false);
            } else if (wid == "stage_message") {
                draw_fitted_box(bold_face, "STAGE MESSAGE", x0 + card_pad, y0 + 6, x1 - card_pad, y0 + 6 + label_h,
                                std::max(10.0f, 16.0f * s), 10.0f, 1.1f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                                RgbaColor{245, 158, 11, 1.0f}, false);
                const std::string_view msg_sv = has_stage_msg ? field_view(stage.stage_message) : std::string_view("—");
                draw_fitted_box(bold_face, msg_sv, x0 + card_pad, y0 + 6 + label_h, x1 - card_pad, y1 - 8,
                                std::max(16.0f, 34.0f * s * fscale), 12.0f, 1.2f,
                                PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_MIDDLE,
                                has_stage_msg ? RgbaColor{253, 224, 71, 1.0f} : RgbaColor{100, 116, 139, 1.0f}, has_stage_msg);
            }
#endif
        }
        return bmp;
    }

    // Default layout zones
    const int32_t header_y0 = pad;
    const int32_t header_h = std::max(44, static_cast<int32_t>(std::lround(104.0f * s)));
    const int32_t header_y1 = header_y0 + header_h;

    const int32_t footer_h = std::max(60, static_cast<int32_t>(std::lround(174.0f * s)));
    const int32_t footer_y1 = H - pad;
    const int32_t footer_y0 = std::max(header_y1 + gap + 60, footer_y1 - footer_h);

    const int32_t main_y0 = header_y1 + gap;
    const int32_t main_y1 = std::max(main_y0 + 40, footer_y0 - gap);

    // Top Header Bar
    draw_card(pad, header_y0, W - pad, header_y1, 18, 22, 32, 37, 44, 61, border);
    fill_rect_premul(bmp.rgba, width, height, pad, header_y0, pad + accent_w, header_y1, 34, 211, 238, 1.0f);

    // Main Split: Current Slide (58%) + Next Slide (42%)
    const int32_t inner_w = W - 2 * pad - gap;
    const int32_t cur_w = static_cast<int32_t>(std::lround(static_cast<float>(inner_w) * 0.58f));
    const int32_t cur_x0 = pad;
    const int32_t cur_x1 = cur_x0 + cur_w;
    const int32_t next_x0 = cur_x1 + gap;
    const int32_t next_x1 = W - pad;

    draw_card(cur_x0, main_y0, cur_x1, main_y1,
              18, 22, 32,
              has_cur ? 239 : 37, has_cur ? 68 : 44, has_cur ? 68 : 61,
              has_cur ? std::max(2, border + 1) : border);
    // Subtle slide progress bar along the bottom edge of the Current Slide card
    if (stage.slide_progress_0_to_1 > 0.001f) {
        const int32_t pb_h = std::max(3, static_cast<int32_t>(std::lround(6.0f * s)));
        const int32_t pb_w = static_cast<int32_t>(std::lround(static_cast<float>(cur_x1 - cur_x0 - 2 * border) * std::clamp(stage.slide_progress_0_to_1, 0.0f, 1.0f)));
        fill_rect_premul(bmp.rgba, width, height, cur_x0 + border, main_y1 - border - pb_h, cur_x0 + border + pb_w, main_y1 - border, 34, 211, 238, 0.92f);
    }
    draw_card(next_x0, main_y0, next_x1, main_y1, 16, 20, 30, 37, 44, 61, border);
    fill_rect_premul(bmp.rgba, width, height, next_x0, main_y0, next_x1, main_y0 + accent_w, 34, 211, 238, 0.85f);

    // Footer Split: Notes/Chords (50%) + Stage Message Alert (50%)
    const int32_t note_w = inner_w / 2;
    const int32_t note_x0 = pad;
    const int32_t note_x1 = note_x0 + note_w;
    const int32_t msg_x0 = note_x1 + gap;
    const int32_t msg_x1 = W - pad;

    draw_card(note_x0, footer_y0, note_x1, footer_y1, 18, 22, 32, 37, 44, 61, border);
    if (has_stage_msg) {
        draw_card(msg_x0, footer_y0, msg_x1, footer_y1, 45, 28, 14, 245, 158, 11, std::max(2, border + 1));
    } else {
        draw_card(msg_x0, footer_y0, msg_x1, footer_y1, 18, 22, 32, 37, 44, 61, border);
    }

#ifdef PREZENT_HAS_HARFBUZZ
    if (!impl_ || !impl_->ft_face) return bmp;

    const int32_t card_pad = std::max(12, static_cast<int32_t>(std::lround(26.0f * s)));
    const int32_t label_h = std::max(22, static_cast<int32_t>(std::lround(38.0f * s)));
    const float label_px = std::max(11.0f, 20.0f * s);

    // Header: Brand / Layout Name on left
    std::string header_title = "PREZENT STAGE DISPLAY";
    if (stage.layout_name[0] != '\0') {
        header_title += "  •  ";
        header_title += to_upper_ascii(field_view(stage.layout_name));
    }
    draw_fitted_box(bold_face, header_title,
                    pad + card_pad, header_y0 + 6, pad + (W - 2 * pad) / 2, header_y1 - 6,
                    std::max(14.0f, 26.0f * s), 12.0f, 1.15f,
                    PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_MIDDLE,
                    RgbaColor{34, 211, 238, 1.0f}, false);

    // Header: Timer + Clock on right
    const std::string_view clock_sv = stage.system_clock[0] != '\0' ? field_view(stage.system_clock) : std::string_view("--:--");
    const std::string_view timer_sv = stage.primary_timer_text[0] != '\0' ? field_view(stage.primary_timer_text) : std::string_view("00:00");
    const int32_t clock_w = std::max(110, static_cast<int32_t>(std::lround(270.0f * s)));
    const int32_t timer_w = std::max(120, static_cast<int32_t>(std::lround(310.0f * s)));
    draw_fitted_box(mono_face, clock_sv,
                    W - pad - card_pad - clock_w, header_y0 + 6, W - pad - card_pad, header_y1 - 6,
                    std::max(18.0f, 44.0f * s), 14.0f, 1.1f,
                    PREZENT_TEXT_ALIGN_RIGHT, PREZENT_VALIGN_MIDDLE,
                    RgbaColor{248, 250, 252, 0.95f}, false);
    draw_fitted_box(mono_face, timer_sv,
                    W - pad - card_pad - clock_w - gap - timer_w, header_y0 + 6,
                    W - pad - card_pad - clock_w - gap, header_y1 - 6,
                    std::max(20.0f, 52.0f * s), 14.0f, 1.1f,
                    PREZENT_TEXT_ALIGN_RIGHT, PREZENT_VALIGN_MIDDLE,
                    stage.timer_is_overrun ? RgbaColor{239, 68, 68, 1.0f} : RgbaColor{245, 158, 11, 1.0f}, false);

    // Current Slide Card
    std::string cur_hdr = "CURRENT SLIDE";
    if (stage.current_group_label[0] != '\0') {
        cur_hdr += "  •  " + to_upper_ascii(field_view(stage.current_group_label));
    }
    draw_fitted_box(bold_face, cur_hdr,
                    cur_x0 + card_pad, main_y0 + card_pad / 2, cur_x1 - card_pad, main_y0 + card_pad / 2 + label_h,
                    label_px, 10.0f, 1.15f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                    has_cur ? RgbaColor{248, 113, 113, 1.0f} : RgbaColor{148, 163, 184, 1.0f}, false);

    const std::string_view cur_body = has_cur ? field_view(stage.current_slide_text) : std::string_view("(Clear / Standby)");
    draw_fitted_box(bold_face, cur_body,
                    cur_x0 + card_pad, main_y0 + card_pad / 2 + label_h + 6,
                    cur_x1 - card_pad, main_y1 - card_pad,
                    std::max(24.0f, 70.0f * s), std::max(16.0f, 26.0f * s), 1.24f,
                    PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_MIDDLE,
                    has_cur ? RgbaColor{248, 250, 252, 1.0f} : RgbaColor{100, 116, 139, 1.0f}, true);

    // Next Slide Card
    std::string next_hdr = "NEXT SLIDE";
    if (stage.next_group_label[0] != '\0') {
        next_hdr += "  •  " + to_upper_ascii(field_view(stage.next_group_label));
    }
    draw_fitted_box(bold_face, next_hdr,
                    next_x0 + card_pad, main_y0 + card_pad / 2 + accent_w,
                    next_x1 - card_pad, main_y0 + card_pad / 2 + accent_w + label_h,
                    label_px, 10.0f, 1.15f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                    RgbaColor{34, 211, 238, 0.92f}, false);

    const std::string_view next_body = stage.next_slide_text[0] != '\0' ? field_view(stage.next_slide_text) : std::string_view("—");
    draw_fitted_box(impl_->ft_face, next_body,
                    next_x0 + card_pad, main_y0 + card_pad / 2 + accent_w + label_h + 6,
                    next_x1 - card_pad, main_y1 - card_pad,
                    std::max(18.0f, 46.0f * s), std::max(14.0f, 20.0f * s), 1.28f,
                    PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                    RgbaColor{203, 213, 225, 1.0f}, false);

    // Footer Left: Slide Notes / Chords
    draw_fitted_box(bold_face, "SLIDE NOTES / CHORDS",
                    note_x0 + card_pad, footer_y0 + card_pad / 2, note_x1 - card_pad, footer_y0 + card_pad / 2 + label_h,
                    std::max(10.0f, 17.0f * s), 10.0f, 1.1f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                    RgbaColor{148, 163, 184, 1.0f}, false);
    const std::string_view notes_sv = stage.slide_notes[0] != '\0' ? field_view(stage.slide_notes) : std::string_view("—");
    draw_fitted_box(impl_->ft_face, notes_sv,
                    note_x0 + card_pad, footer_y0 + card_pad / 2 + label_h,
                    note_x1 - card_pad, footer_y1 - card_pad / 2,
                    std::max(14.0f, 28.0f * s), 12.0f, 1.22f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                    RgbaColor{226, 232, 240, 1.0f}, false);

    // Footer Right: Stage Message Alert
    draw_fitted_box(bold_face, "STAGE MESSAGE",
                    msg_x0 + card_pad, footer_y0 + card_pad / 2, msg_x1 - card_pad, footer_y0 + card_pad / 2 + label_h,
                    std::max(10.0f, 17.0f * s), 10.0f, 1.1f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_TOP,
                    RgbaColor{245, 158, 11, 1.0f}, false);
    const std::string_view msg_sv = has_stage_msg ? field_view(stage.stage_message) : std::string_view("—");
    draw_fitted_box(bold_face, msg_sv,
                    msg_x0 + card_pad, footer_y0 + card_pad / 2 + label_h,
                    msg_x1 - card_pad, footer_y1 - card_pad / 2,
                    std::max(16.0f, 36.0f * s), 14.0f, 1.2f, PREZENT_TEXT_ALIGN_LEFT, PREZENT_VALIGN_MIDDLE,
                    has_stage_msg ? RgbaColor{253, 224, 71, 1.0f} : RgbaColor{100, 116, 139, 1.0f}, has_stage_msg);
#endif
    return bmp;
}

} // namespace prezent::layout
