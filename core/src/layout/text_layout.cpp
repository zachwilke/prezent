#include "layout/text_layout.hpp"
#include "production/captions_i18n.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <utility>

#ifdef PREZENT_HAS_HARFBUZZ
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>
#include <hb-ft.h>
#endif

namespace prezent::layout {

namespace {

std::string locate_default_font(std::string_view explicit_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!explicit_path.empty() && fs::exists(fs::path(explicit_path), ec)) {
        return std::string(explicit_path);
    }

    static constexpr const char* kCandidates[] = {
        // Bundled project fonts if present
        "assets/fonts/Inter-SemiBold.ttf",
        "assets/fonts/Inter-Bold.ttf",
        // macOS standard crisp sans fonts
        "/System/Library/Fonts/Supplemental/Arial Bold.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "/System/Library/Fonts/SFNS.ttf",
        "/System/Library/Fonts/Helvetica.ttc",
        // Windows standard crisp sans fonts
        "C:/Windows/Fonts/seguisb.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
        "C:/Windows/Fonts/arial.ttf",
        // Linux fallback
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    };
    for (const char* c : kCandidates) {
        if (fs::exists(fs::path(c), ec)) {
            return c;
        }
    }
    return {};
}

// Hard limits so a hostile or accidental input cannot stall or exhaust the render path.
constexpr uint32_t kMaxCanvasDim = 8192;      // 8192 x 8192 x 4 = 256 MB worst case; 8K UHD is 7680 x 4320
constexpr float kMinFontPx = 4.0f;
constexpr float kMaxFontPx = 1024.0f;
constexpr size_t kMaxLayoutTextBytes = 8192;  // far beyond anything legible on one slide
constexpr size_t kMaxLineBytes = 1024;        // bounds the re-shaping work per wrapped line

bool canvas_size_ok(uint32_t width, uint32_t height) {
    return width > 0 && height > 0 && width <= kMaxCanvasDim && height <= kMaxCanvasDim;
}

// NaN / inf / out-of-range style values fall back to a usable one.
[[maybe_unused]] float sane(float v, float lo, float hi, float fallback) {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

// Cuts at `max_bytes` without splitting a UTF-8 sequence.
[[maybe_unused]] std::string_view clamp_utf8(std::string_view s, size_t max_bytes) {
    if (s.size() <= max_bytes) return s;
    size_t n = max_bytes;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

// The snapshot is a caller-supplied C struct: its text fields are not guaranteed to be terminated.
template <size_t N>
[[maybe_unused]] std::string_view field_view(const char (&field)[N]) {
    return std::string_view(field, strnlen(field, N));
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

// Sets the pixel size and returns a HarfBuzz font for it, or null when the face cannot be sized.
HbFontPtr make_sized_font(FT_Face face, float px) {
    const auto size = static_cast<FT_UInt>(std::lround(sane(px, kMinFontPx, kMaxFontPx, kMinFontPx)));
    if (!face || FT_Set_Pixel_Sizes(face, 0, size) != 0) return nullptr;
    return HbFontPtr(hb_ft_font_create_referenced(face));
}

// Embedded bitmap strikes are 1-bit (pitch = (width + 7) / 8) and would be over-read by the 8-bit
// blender, so glyphs are always rendered from outlines.
constexpr FT_Int32 kGlyphLoadFlags = FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL | FT_LOAD_NO_BITMAP;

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
            // The byte cap stops zero-advance tokens (which never exceed max_width) from growing
            // one line without bound and re-shaping all of it for every further word.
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
    // Only top-down 8-bit coverage bitmaps have one byte per pixel; reading anything else
    // (1-bit mono strikes, BGRA colour glyphs) as such runs off the end of the glyph buffer.
    if (!bmp.buffer || bmp.pixel_mode != FT_PIXEL_MODE_GRAY || bmp.pitch < 0 ||
        static_cast<unsigned int>(bmp.pitch) < bmp.width) {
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
            const float out_r = std::min(1.0f, src_r + dst_r * inv_a);
            const float out_g = std::min(1.0f, src_g + dst_g * inv_a);
            const float out_b = std::min(1.0f, src_b + dst_b * inv_a);
            const float out_a = std::min(1.0f, src_a + dst_a * inv_a);

            rgba[idx + 0] = static_cast<uint8_t>(std::lround(out_r * 255.0f));
            rgba[idx + 1] = static_cast<uint8_t>(std::lround(out_g * 255.0f));
            rgba[idx + 2] = static_cast<uint8_t>(std::lround(out_b * 255.0f));
            rgba[idx + 3] = static_cast<uint8_t>(std::lround(out_a * 255.0f));
        }
    }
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
    for (size_t li = 0; li < lines.size(); ++li) {
        const auto& line = lines[li];
        const float baseline_y = start_y + static_cast<float>(li) * line_height;
        float pen_x = (static_cast<float>(canvas_w) - line.width_px) * 0.5f;

        for (const auto& gl : line.glyphs) {
            if (FT_Load_Glyph(face, gl.glyph_id, kGlyphLoadFlags) == 0) {
                const FT_GlyphSlot slot = face->glyph;
                const int32_t gx = static_cast<int32_t>(std::lround(pen_x + gl.x_offset)) + slot->bitmap_left;
                const int32_t gy = static_cast<int32_t>(std::lround(baseline_y - gl.y_offset)) - slot->bitmap_top;

                if (draw_shadow) {
                    // Crisp soft drop-shadow pass for sanctuary video readability
                    blend_glyph_mask(rgba, canvas_w, canvas_h, slot->bitmap, gx + 3, gy + 4, 0, 0, 0, 0.72f);
                    blend_glyph_mask(rgba, canvas_w, canvas_h, slot->bitmap, gx + 1, gy + 2, 0, 0, 0, 0.45f);
                }
                blend_glyph_mask(rgba, canvas_w, canvas_h, slot->bitmap, gx, gy, r, g, b, 1.0f);
            }
            pen_x += gl.x_advance;
        }
    }
}

#endif

} // namespace

struct DeterministicTextRenderer::Impl {
#ifdef PREZENT_HAS_HARFBUZZ
    FT_Library ft_lib = nullptr;
    FT_Face ft_face = nullptr;
    std::string loaded_font_path;
#endif
};

DeterministicTextRenderer::DeterministicTextRenderer() : impl_(new Impl()) {
#ifdef PREZENT_HAS_HARFBUZZ
    if (FT_Init_FreeType(&impl_->ft_lib) == 0) {
        const std::string path = locate_default_font({});
        FT_Face face = nullptr;
        if (!path.empty() && FT_New_Face(impl_->ft_lib, path.c_str(), 0, &face) == 0) {
            // Bitmap-only faces cannot be scaled to the requested sizes.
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

RenderedBitmap DeterministicTextRenderer::render_slide(
    std::string_view main_text,
    std::string_view reference_footer,
    const SlideRenderStyle& style) {
    RenderedBitmap bmp;
    if (style.width > kMaxCanvasDim || style.height > kMaxCanvasDim) return bmp; // empty 0 x 0 bitmap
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
                FT_Done_Face(new_face); // keep the current face
            }
        }
    }
    if (!impl_->ft_face) return bmp;

    const float margin_x = sane(style.margin_x_ratio, 0.0f, 0.45f, 0.09f);
    const float margin_y = sane(style.margin_y_ratio, 0.0f, 0.45f, 0.12f);
    const float line_spacing = sane(style.line_spacing_ratio, 0.5f, 4.0f, 1.28f);
    const float max_width = static_cast<float>(style.width) * (1.0f - 2.0f * margin_x);
    const float max_height = static_cast<float>(style.height) * (1.0f - 2.2f * margin_y);

    // Auto-shrink-to-fit loop so long passages never clip off screen
    const float base_px = sane(style.base_font_size, kMinFontPx, kMaxFontPx, 66.0f);
    const float min_px = sane(style.min_font_size, kMinFontPx, base_px, kMinFontPx);
    float font_px = base_px;
    std::vector<ShapedLine> lines;
    if (!main_text.empty()) {
        for (;;) {
            const HbFontPtr hb_font = make_sized_font(impl_->ft_face, font_px);
            lines = wrap_paragraph_lines(hb_font.get(), main_text, max_width);

            const float total_h = static_cast<float>(lines.size()) * (font_px * line_spacing);
            if (total_h <= max_height || font_px <= min_px + 1.0f) {
                break;
            }
            // Never step below the minimum: an unclamped step went negative with a tiny minimum
            // and FreeType turned that into a 65535 px font.
            font_px = std::max(min_px, font_px - 4.0f);
        }

        const float line_h = font_px * line_spacing;
        const float block_h = static_cast<float>(lines.size()) * line_h;
        const float start_y = (static_cast<float>(style.height) - block_h) * 0.5f + font_px * 0.82f;

        draw_lines(
            impl_->ft_face,
            lines,
            bmp.rgba,
            style.width,
            style.height,
            start_y,
            line_h,
            248, 250, 252, // Crisp off-white #F8FAFC
            style.draw_shadow);

        bmp.lines_laid_out = static_cast<int32_t>(lines.size());
        bmp.final_font_size = font_px;
    }

    if (!reference_footer.empty()) {
        const float ref_px = std::max(20.0f, static_cast<float>(style.height) * 0.028f);
        const HbFontPtr hb_font = make_sized_font(impl_->ft_face, ref_px);
        auto ref_lines = wrap_paragraph_lines(hb_font.get(), reference_footer, max_width);

        draw_lines(
            impl_->ft_face,
            ref_lines,
            bmp.rgba,
            style.width,
            style.height,
            static_cast<float>(style.height) * 0.91f,
            ref_px * 1.2f,
            245, 158, 11, // Brand Scripture Amber #F59E0B
            true);
    }
#else
    (void)main_text;
    (void)reference_footer;
#endif
    return bmp;
}

namespace {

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

} // namespace

RenderedBitmap DeterministicTextRenderer::render_styled_overlay(
    const PrezentRenderSnapshot& snap,
    uint32_t width,
    uint32_t height) {
    RenderedBitmap bmp;
    if (width > kMaxCanvasDim || height > kMaxCanvasDim) return bmp; // empty 0 x 0 bitmap
    bmp.width = width;
    bmp.height = height;
    if (!canvas_size_ok(width, height)) return bmp;
    bmp.rgba.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
    if (snap.is_blackout) return bmp;

#ifdef PREZENT_HAS_HARFBUZZ
    if (!impl_ || !impl_->ft_face) return bmp;

    const float max_width = static_cast<float>(width) * 0.84f;

    // Layer 4: Slide Layer (or Logo) with Theme / Lower-Third Layout
    const bool show_slide = snap.is_logo_active ||
                            ((snap.active_layers_mask & PREZENT_LAYER_SLIDE) != 0 && snap.live_slide_text[0] != '\0');
    if (show_slide) {
        const std::string_view txt = snap.is_logo_active ? std::string_view("PREZENT") : field_view(snap.live_slide_text);
        const std::string_view ref = snap.is_logo_active ? std::string_view("") : field_view(snap.live_reference);

        if (!snap.is_logo_active && snap.theme_style == PREZENT_THEME_LOWER_THIRD) {
            // Broadcast Lower-Third bar along bottom 22% with crisp Prism Cyan top hairline
            const int32_t bar_top = static_cast<int32_t>(static_cast<float>(height) * 0.76f);
            const int32_t bar_bottom = static_cast<int32_t>(static_cast<float>(height) * 0.96f);
            const int32_t pad_x = static_cast<int32_t>(static_cast<float>(width) * 0.05f);
            fill_rect_premul(bmp.rgba, width, height, pad_x, bar_top, static_cast<int32_t>(width) - pad_x, bar_bottom, 11, 13, 18, 0.86f);
            fill_rect_premul(bmp.rgba, width, height, pad_x, bar_top, static_cast<int32_t>(width) - pad_x, bar_top + 4, 34, 211, 238, 0.95f);

            const float lt_px = std::max(22.0f, static_cast<float>(height) * 0.042f);
            const HbFontPtr hb_font = make_sized_font(impl_->ft_face, lt_px);
            auto lines = wrap_paragraph_lines(hb_font.get(), txt, max_width);
            if (lines.size() > 2) lines.resize(2);

            const float line_h = lt_px * 1.24f;
            const float block_h = static_cast<float>(lines.size()) * line_h;
            const float start_y = static_cast<float>(bar_top) + (static_cast<float>(bar_bottom - bar_top) - block_h) * 0.5f + lt_px * 0.80f;
            draw_lines(impl_->ft_face, lines, bmp.rgba, width, height, start_y, line_h, 248, 250, 252, true);
            bmp.lines_laid_out = static_cast<int32_t>(lines.size());
            bmp.final_font_size = lt_px;
        } else {
            SlideRenderStyle st;
            st.width = width;
            st.height = height;
            st.base_font_size = snap.is_logo_active ? (static_cast<float>(height) * 0.11f)
                                                    : std::max(28.0f, static_cast<float>(height) * 0.062f);
            st.min_font_size = std::max(18.0f, static_cast<float>(height) * 0.028f);
            bmp = render_slide(txt, ref, st);
        }
    }

    // Layer 5: Announcements Layer (e.g. Lobby Display independent of main Slide layer)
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

    // Layer 6: Persistent Props Overlay (corner watermark / live countdown banner)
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

    // Layer 8: Mask Layer (architectural / widescreen cinema letterbox mask)
    if (snap.mask_enabled && (snap.active_layers_mask & PREZENT_LAYER_MASK) != 0) {
        const int32_t bar = static_cast<int32_t>(static_cast<float>(height) * 0.09f);
        fill_rect_premul(bmp.rgba, width, height, 0, 0, static_cast<int32_t>(width), bar, 0, 0, 0, 1.0f);
        fill_rect_premul(bmp.rgba, width, height, 0, static_cast<int32_t>(height) - bar, static_cast<int32_t>(width), static_cast<int32_t>(height), 0, 0, 0, 1.0f);
    }
#endif
    return bmp;
}

} // namespace prezent::layout
