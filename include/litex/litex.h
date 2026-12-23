#ifndef LITEX_LITEX_H_
#define LITEX_LITEX_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "litex/mathml.h"

namespace litex {

enum class FontStyle : uint16_t {
  kRegular = 0,
  kBold = 1 << 0,
  kItalic = 1 << 1,
  kSansSerif = 1 << 2,
  kMonospace = 1 << 3,
};

inline uint16_t operator|(FontStyle a, FontStyle b) {
  return static_cast<uint16_t>(a) | static_cast<uint16_t>(b);
}

inline bool has_style(uint16_t flags, FontStyle bit) {
  return (flags & static_cast<uint16_t>(bit)) != 0;
}

struct TextMetrics {
  float width = 0.0f;
  float ascent = 0.0f;   // positive distance above baseline
  float descent = 0.0f;  // positive distance below baseline
};

// Host callback for measuring non-math text runs (e.g. CJK inside \text{...}).
using TextMeasurer = std::function<TextMetrics(
    const std::string& utf8,
    uint16_t style_flags,
    float font_size_px)>;

enum class PathCmdType : uint8_t {
  kMoveTo = 0,   // (x1, y1)
  kLineTo = 1,   // (x1, y1)
  kCubicTo = 2,  // (x1, y1, x2, y2, x3, y3)
  kQuadTo = 3,   // (x1, y1, x2, y2)
  kClose = 4,    // no coords
};

struct PathCmd {
  PathCmdType type = PathCmdType::kMoveTo;
  float x1 = 0.0f;
  float y1 = 0.0f;
  float x2 = 0.0f;
  float y2 = 0.0f;
  float x3 = 0.0f;
  float y3 = 0.0f;
};

struct GlyphPath {
  int32_t path_id = 0;
  std::vector<PathCmd> cmds;
};

enum class DrawOpKind : uint8_t {
  kGlyphPath = 1,   // path_id + 2D affine matrix (a, b, c, d, tx, ty) + color_argb
  kLine = 2,        // (x1, y1) -> (x2, y2), stroke_width, color_argb, dash
  kFillRect = 3,    // (x, y, w, h, rx, ry), color_argb
  kStrokeRect = 4,  // (x, y, w, h, rx, ry), stroke_width, color_argb, dash
  kTextRun = 5,     // text, (x, y = baseline_y), w, font_size, style_flags, color_argb
};

struct DrawOp {
  DrawOpKind kind = DrawOpKind::kGlyphPath;
  uint32_t color_argb = 0xFF000000u;

  // kGlyphPath fields (world coords: x' = a*x + c*y + tx, y' = b*x + d*y + ty)
  int32_t path_id = 0;
  float a = 1.0f;
  float b = 0.0f;
  float c = 0.0f;
  float d = 1.0f;
  float tx = 0.0f;
  float ty = 0.0f;

  // Geometry fields for kLine (x, y, x2, y2), kFillRect / kStrokeRect (x, y, w, h, rx, ry),
  // kTextRun (x, y=baseline_y, w=advance, font_size)
  float x = 0.0f;
  float y = 0.0f;
  float w = 0.0f;   // also x2 for kLine
  float h = 0.0f;   // also y2 for kLine
  float rx = 0.0f;
  float ry = 0.0f;
  float stroke_width = 1.0f;
  std::vector<float> dash;

  // kTextRun fields
  std::string text;
  float font_size = 0.0f;
  uint16_t style_flags = 0;
};

struct LayoutOptions {
  float font_size_px = 16.0f;
  float max_width_px = 0.0f;    // 0 = unconstrained
  float line_space_px = 4.0f;
  bool display_mode = false;    // false = inline (\textstyle), true = block (\displaystyle)
  bool fill_width = false;      // center inside max_width_px when display_mode=true
  uint32_t color_argb = 0xFF000000u;
  std::string math_font_name;   // empty = default loaded math font
};

struct LayoutResult {
  bool ok = false;
  std::string error;
  std::string normalized_latex;
  bool display_mode = false;
  float width = 0.0f;
  float height = 0.0f;   // ascent + depth
  float ascent = 0.0f;   // baseline distance from top (feed directly to litehtml get_last_baseline)
  float depth = 0.0f;    // distance below baseline
  std::vector<DrawOp> ops;
};

class Engine {
 public:
  Engine();
  ~Engine();

  Engine(const Engine&) = delete;
  Engine& operator=(const Engine&) = delete;

  // Load a .clm2 OpenType math font from memory (zero disk I/O).
  bool load_math_font_memory(const uint8_t* clm2_bytes,
                             size_t len,
                             std::string* loaded_name = nullptr,
                             std::string* err = nullptr);

  // Convenience loader from a .clm2 file path.
  bool load_math_font_file(const std::string& clm2_path,
                           std::string* loaded_name = nullptr,
                           std::string* err = nullptr);

  bool has_math_font() const;
  std::vector<std::string> math_font_names() const;
  bool set_default_math_font(const std::string& name);

  // Thread-safe, exception-safe layout returning exact float metrics + flat DisplayList.
  LayoutResult layout_latex(std::string_view latex_utf8,
                            const LayoutOptions& opts = {},
                            const TextMeasurer& measurer = {}) const;

  // Convert Presentation MathML XML to normalized LaTeX and lay it out in one call.
  // If <math display="block"> is present and opts.display_mode is false, block mode is respected.
  LayoutResult layout_mathml(std::string_view mathml_xml,
                             const LayoutOptions& opts = {},
                             const TextMeasurer& measurer = {}) const;

  // Retrieve immutable glyph path definition by path_id (valid for lifetime of Engine).
  // Returns nullptr if path_id has not been recorded yet.
  const GlyphPath* get_glyph_path(int32_t path_id) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace litex

#endif  // LITEX_LITEX_H_
