#pragma once

#include "prezent/prezent_c.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace prezent::layout {

struct SlideRenderStyle {
    uint32_t width = 1920;
    uint32_t height = 1080;
    float base_font_size = 66.0f;
    float min_font_size = 28.0f;
    float margin_x_ratio = 0.09f;
    float margin_y_ratio = 0.12f;
    float line_spacing_ratio = 1.28f;
    bool draw_shadow = true;
    std::string font_path; // Optional explicit .ttf/.otf/.ttc path
};

struct RenderedBitmap {
    uint32_t width = 0;
    uint32_t height = 0;
    int32_t lines_laid_out = 0;
    float final_font_size = 0.0f;
    // RGBA8 premultiplied pixels (width * height * 4 bytes)
    std::vector<uint8_t> rgba;
};

class DeterministicTextRenderer {
public:
    DeterministicTextRenderer();
    ~DeterministicTextRenderer();

    DeterministicTextRenderer(const DeterministicTextRenderer&) = delete;
    DeterministicTextRenderer& operator=(const DeterministicTextRenderer&) = delete;

    bool is_available() const;
    std::string active_font_path() const;
    std::vector<std::string> available_font_families() const;

    // Cross-platform deterministic HarfBuzz + FreeType slide text rasterizer.
    // Produces pixel-identical RGBA8 buffers on macOS and Windows for a given font file.
    // Limits (both renderers): a canvas side above 8192 px yields an empty 0 x 0 bitmap, text
    // beyond 8 KB per block is cut at a UTF-8 boundary, font sizes are clamped to 4..1024 px and
    // non-finite style values fall back to the defaults. Bitmap-only fonts are not used.
    RenderedBitmap render_slide(
        std::string_view main_text,
        std::string_view reference_footer,
        const SlideRenderStyle& style);

    // Phase 2+ full 8-layer overlay rasterizer (Slide w/ Full Theme Style + Copyright Footer + Announcements + Props + Messages + Mask)
    RenderedBitmap render_styled_overlay(
        const PrezentRenderSnapshot& snap,
        uint32_t width,
        uint32_t height);

    // WYSIWYG Theme Designer live preview using the exact same HarfBuzz + FreeType pipeline as live output.
    RenderedBitmap render_theme_preview(
        const PrezentThemeConfig& theme,
        std::string_view sample_text,
        std::string_view copyright_text,
        uint32_t width,
        uint32_t height);

    // Deterministic Native HDMI Stage Confidence Display (Current Slide, Next Slide, Timer, Clock, Notes, Stage Message, Progress Bar).
    RenderedBitmap render_stage_display(
        const PrezentStageSnapshot& stage,
        uint32_t width,
        uint32_t height);

    RenderedBitmap render_stage_display(
        const PrezentStageSnapshot& stage,
        const PrezentStageLayoutConfig* custom_layout,
        uint32_t width,
        uint32_t height);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace prezent::layout
