#include "litex/litex.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include "env/env.h"
#include "graphic/font_style.h"
#include "graphic/graphic.h"
#include "macro/macro.h"
#include "microtex.h"
#include "render/render.h"
#include "unimath/font_src.h"
#include "utils/exceptions.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace litex {
namespace {

// Global mutex protecting MicroTeX's internal static registries & parser state.
std::mutex& global_tex_mutex() {
  static std::mutex mu;
  return mu;
}

// Stable append-only glyph path table (addresses remain valid for process lifetime).
struct GlobalPathCache {
  std::mutex mu;
  std::unordered_map<int32_t, std::unique_ptr<GlyphPath>> paths;

  bool contains_locked(int32_t id) const {
    return paths.find(id) != paths.end();
  }

  const GlyphPath* get(int32_t id) {
    std::lock_guard<std::mutex> lock(mu);
    auto it = paths.find(id);
    return it == paths.end() ? nullptr : it->second.get();
  }

  void insert_if_absent(int32_t id, std::vector<PathCmd> cmds) {
    std::lock_guard<std::mutex> lock(mu);
    if (paths.find(id) == paths.end()) {
      auto gp = std::make_unique<GlyphPath>();
      gp->path_id = id;
      gp->cmds = std::move(cmds);
      paths.emplace(id, std::move(gp));
    }
  }
};

GlobalPathCache& global_path_cache() {
  static GlobalPathCache cache;
  return cache;
}

uint16_t to_litex_style_flags(microtex::FontStyle st) {
  uint16_t flags = 0;
  if (microtex::isBold(st)) flags |= static_cast<uint16_t>(FontStyle::kBold);
  if (microtex::isItalic(st)) flags |= static_cast<uint16_t>(FontStyle::kItalic);
  if (microtex::isSansSerif(st)) flags |= static_cast<uint16_t>(FontStyle::kSansSerif);
  if (microtex::isMono(st)) flags |= static_cast<uint16_t>(FontStyle::kMonospace);
  return flags;
}

// Active per-layout text measurer context (only touched while global_tex_mutex() is held).
struct ActiveTextMeasureContext {
  const TextMeasurer* measurer = nullptr;
  float fixed_scale = 1.0f;
};

ActiveTextMeasureContext& active_text_ctx() {
  static ActiveTextMeasureContext ctx;
  return ctx;
}

// 2D affine matrix:
//   x' = a*x + c*y + tx
//   y' = b*x + d*y + ty
struct Mat2D {
  float a = 1.0f;
  float b = 0.0f;
  float c = 0.0f;
  float d = 1.0f;
  float tx = 0.0f;
  float ty = 0.0f;

  void reset() {
    a = 1.0f;
    b = 0.0f;
    c = 0.0f;
    d = 1.0f;
    tx = 0.0f;
    ty = 0.0f;
  }

  void multiply(float ma, float mb, float mc, float md, float mtx, float mty) {
    const float na = a * ma + c * mb;
    const float nb = b * ma + d * mb;
    const float nc = a * mc + c * md;
    const float nd = b * mc + d * md;
    const float ntx = a * mtx + c * mty + tx;
    const float nty = b * mtx + d * mty + ty;
    a = na;
    b = nb;
    c = nc;
    d = nd;
    tx = ntx;
    ty = nty;
  }

  void translate(float dx, float dy) {
    tx += a * dx + c * dy;
    ty += b * dx + d * dy;
  }

  void scale(float sx, float sy) {
    a *= sx;
    b *= sx;
    c *= sy;
    d *= sy;
  }

  void rotate(float rad) {
    const float cs = std::cos(rad);
    const float sn = std::sin(rad);
    multiply(cs, sn, -sn, cs, 0.0f, 0.0f);
  }

  void transform_point(float x, float y, float& ox, float& oy) const {
    ox = a * x + c * y + tx;
    oy = b * x + d * y + ty;
  }

  float scale_x_mag() const { return std::hypot(a, b); }
  float scale_y_mag() const { return std::hypot(c, d); }
  float avg_scale() const { return 0.5f * (scale_x_mag() + scale_y_mag()); }
};

class DisplayListGraphics2D final : public microtex::Graphics2D {
 public:
  explicit DisplayListGraphics2D(std::vector<DrawOp>& out_ops, uint32_t default_color)
      : out_ops_(out_ops), color_(default_color) {}

  void setColor(microtex::color c) override { color_ = c; }
  microtex::color getColor() const override { return color_; }

  void setStroke(const microtex::Stroke& s) override { stroke_ = s; }
  const microtex::Stroke& getStroke() const override { return stroke_; }
  void setStrokeWidth(float w) override { stroke_.lineWidth = w; }

  void setDash(const std::vector<float>& dash) override { dash_ = dash; }
  std::vector<float> getDash() override { return dash_; }

  microtex::sptr<microtex::Font> getFont() const override { return font_; }
  void setFont(const microtex::sptr<microtex::Font>& font) override { font_ = font; }

  float getFontSize() const override { return font_size_; }
  void setFontSize(float size) override { font_size_ = size; }

  void translate(float dx, float dy) override { mat_.translate(dx, dy); }

  void scale(float sx, float sy) override {
    sx_acc_ *= sx;
    sy_acc_ *= sy;
    mat_.scale(sx, sy);
  }

  void rotate(float angle) override { mat_.rotate(angle); }

  void rotate(float angle, float px, float py) override {
    mat_.translate(px, py);
    mat_.rotate(angle);
    mat_.translate(-px, -py);
  }

  void reset() override {
    mat_.reset();
    sx_acc_ = 1.0f;
    sy_acc_ = 1.0f;
  }

  float sx() const override { return sx_acc_; }
  float sy() const override { return sy_acc_; }

  void drawGlyph(microtex::u16 /*glyph*/, float /*x*/, float /*y*/) override {
    // Unused in GLYPH_RENDER_TYPE_PATH mode.
  }

  bool beginPath(microtex::i32 id) override {
    recording_path_id_ = id;
    recording_cmds_.clear();
    if (id > 0) {
      auto& cache = global_path_cache();
      std::lock_guard<std::mutex> lock(cache.mu);
      if (cache.contains_locked(id)) {
        return true;
      }
    }
    return false;
  }

  void moveTo(float x, float y) override {
    PathCmd cmd;
    cmd.type = PathCmdType::kMoveTo;
    cmd.x1 = x;
    cmd.y1 = y;
    recording_cmds_.push_back(cmd);
  }

  void lineTo(float x, float y) override {
    PathCmd cmd;
    cmd.type = PathCmdType::kLineTo;
    cmd.x1 = x;
    cmd.y1 = y;
    recording_cmds_.push_back(cmd);
  }

  void cubicTo(float x1, float y1, float x2, float y2, float x3, float y3) override {
    PathCmd cmd;
    cmd.type = PathCmdType::kCubicTo;
    cmd.x1 = x1;
    cmd.y1 = y1;
    cmd.x2 = x2;
    cmd.y2 = y2;
    cmd.x3 = x3;
    cmd.y3 = y3;
    recording_cmds_.push_back(cmd);
  }

  void quadTo(float x1, float y1, float x2, float y2) override {
    PathCmd cmd;
    cmd.type = PathCmdType::kQuadTo;
    cmd.x1 = x1;
    cmd.y1 = y1;
    cmd.x2 = x2;
    cmd.y2 = y2;
    recording_cmds_.push_back(cmd);
  }

  void closePath() override {
    PathCmd cmd;
    cmd.type = PathCmdType::kClose;
    recording_cmds_.push_back(cmd);
  }

  void fillPath(microtex::i32 id) override {
    if (microtex::isTransparent(color_)) return;
    int32_t final_id = id;
    if (final_id <= 0) {
      // Uncacheable ad-hoc path: allocate a negative unique id.
      static std::atomic<int32_t> ad_hoc_counter{-1};
      final_id = ad_hoc_counter.fetch_sub(1);
    }
    if (!recording_cmds_.empty()) {
      global_path_cache().insert_if_absent(final_id, std::move(recording_cmds_));
    }
    DrawOp op;
    op.kind = DrawOpKind::kGlyphPath;
    op.color_argb = color_;
    op.path_id = final_id;
    op.a = mat_.a;
    op.b = mat_.b;
    op.c = mat_.c;
    op.d = mat_.d;
    op.tx = mat_.tx;
    op.ty = mat_.ty;
    out_ops_.push_back(std::move(op));
  }

  void drawLine(float x1, float y1, float x2, float y2) override {
    if (microtex::isTransparent(color_)) return;
    float wx1 = 0.0f, wy1 = 0.0f, wx2 = 0.0f, wy2 = 0.0f;
    mat_.transform_point(x1, y1, wx1, wy1);
    mat_.transform_point(x2, y2, wx2, wy2);
    const float sc = mat_.avg_scale();
    DrawOp op;
    op.kind = DrawOpKind::kLine;
    op.color_argb = color_;
    op.x = wx1;
    op.y = wy1;
    op.w = wx2;
    op.h = wy2;
    op.stroke_width = std::max(0.25f, stroke_.lineWidth * sc);
    if (!dash_.empty()) {
      op.dash.reserve(dash_.size());
      for (float dv : dash_) {
        op.dash.push_back(std::max(0.25f, dv * sc));
      }
    }
    out_ops_.push_back(std::move(op));
  }

  void emit_rect(DrawOpKind kind, float x, float y, float w, float h, float rx, float ry) {
    if (microtex::isTransparent(color_)) return;
    float p0x = 0.0f, p0y = 0.0f, p1x = 0.0f, p1y = 0.0f;
    mat_.transform_point(x, y, p0x, p0y);
    mat_.transform_point(x + w, y + h, p1x, p1y);
    const float left = std::min(p0x, p1x);
    const float top = std::min(p0y, p1y);
    const float right = std::max(p0x, p1x);
    const float bottom = std::max(p0y, p1y);
    const float sx_m = mat_.scale_x_mag();
    const float sy_m = mat_.scale_y_mag();

    DrawOp op;
    op.kind = kind;
    op.color_argb = color_;
    op.x = left;
    op.y = top;
    op.w = right - left;
    op.h = bottom - top;
    op.rx = rx * sx_m;
    op.ry = ry * sy_m;
    if (kind == DrawOpKind::kStrokeRect) {
      const float sc = mat_.avg_scale();
      op.stroke_width = std::max(0.25f, stroke_.lineWidth * sc);
      if (!dash_.empty()) {
        op.dash.reserve(dash_.size());
        for (float dv : dash_) {
          op.dash.push_back(std::max(0.25f, dv * sc));
        }
      }
    }
    out_ops_.push_back(std::move(op));
  }

  void drawRect(float x, float y, float w, float h) override {
    emit_rect(DrawOpKind::kStrokeRect, x, y, w, h, 0.0f, 0.0f);
  }

  void fillRect(float x, float y, float w, float h) override {
    emit_rect(DrawOpKind::kFillRect, x, y, w, h, 0.0f, 0.0f);
  }

  void drawRoundRect(float x, float y, float w, float h, float rx, float ry) override {
    emit_rect(DrawOpKind::kStrokeRect, x, y, w, h, rx, ry);
  }

  void fillRoundRect(float x, float y, float w, float h, float rx, float ry) override {
    emit_rect(DrawOpKind::kFillRect, x, y, w, h, rx, ry);
  }

  void emit_text_run(const std::string& text,
                     float local_x,
                     float local_baseline_y,
                     float em_width,
                     float em_font_size,
                     uint16_t style_flags) {
    if (microtex::isTransparent(color_) || text.empty()) return;
    float wx = 0.0f, wy = 0.0f;
    mat_.transform_point(local_x, local_baseline_y, wx, wy);
    const float sc_x = mat_.scale_x_mag();
    const float sc_y = mat_.scale_y_mag();
    DrawOp op;
    op.kind = DrawOpKind::kTextRun;
    op.color_argb = color_;
    op.text = text;
    op.x = wx;
    op.y = wy;
    op.w = em_width * sc_x;
    op.font_size = em_font_size * sc_y;
    op.style_flags = style_flags;
    out_ops_.push_back(std::move(op));
  }

 private:
  std::vector<DrawOp>& out_ops_;
  uint32_t color_ = 0xFF000000u;
  microtex::Stroke stroke_;
  std::vector<float> dash_;
  microtex::sptr<microtex::Font> font_;
  float font_size_ = 16.0f;
  Mat2D mat_;
  float sx_acc_ = 1.0f;
  float sy_acc_ = 1.0f;
  int32_t recording_path_id_ = -1;
  std::vector<PathCmd> recording_cmds_;
};

// Simple UTF-8 fallback metric estimator when caller doesn't provide a TextMeasurer.
TextMetrics fallback_measure_text(const std::string& utf8, float font_size_px) {
  float units = 0.0f;
  size_t i = 0;
  while (i < utf8.size()) {
    const uint8_t b = static_cast<uint8_t>(utf8[i]);
    if (b < 0x80) {
      units += (b == ' ') ? 0.30f : 0.56f;
      i += 1;
    } else if ((b & 0xE0) == 0xC0) {
      units += 0.62f;
      i += 2;
    } else if ((b & 0xF0) == 0xE0) {
      // CJK / fullwidth characters in BMP 3-byte range.
      units += 1.0f;
      i += 3;
    } else {
      units += 1.0f;
      i += 4;
    }
  }
  TextMetrics m;
  m.width = units * font_size_px;
  m.ascent = 0.82f * font_size_px;
  m.descent = 0.22f * font_size_px;
  return m;
}

class DummyFont final : public microtex::Font {
 public:
  explicit DummyFont(std::string id) : id_(std::move(id)) {}
  bool operator==(const microtex::Font& other) const override {
    const auto* o = dynamic_cast<const DummyFont*>(&other);
    return o != nullptr && o->id_ == id_;
  }

 private:
  std::string id_;
};

class DisplayListTextLayout final : public microtex::TextLayout {
 public:
  DisplayListTextLayout(std::string src, microtex::FontStyle style, float em_size)
      : src_(std::move(src)),
        style_flags_(to_litex_style_flags(style)),
        em_size_(em_size) {
    const auto& ctx = active_text_ctx();
    const float fs = ctx.fixed_scale > 1e-6f ? ctx.fixed_scale : (16.0f / 1000.0f);
    const float px_size = em_size_ * fs;
    TextMetrics tm;
    if (ctx.measurer && *ctx.measurer) {
      tm = (*ctx.measurer)(src_, style_flags_, px_size);
    } else {
      tm = fallback_measure_text(src_, px_size);
    }
    em_width_ = tm.width / fs;
    em_ascent_ = tm.ascent / fs;
    em_descent_ = tm.descent / fs;
  }

  void getBounds(microtex::Rect& bounds) override {
    bounds.x = 0.0f;
    bounds.y = -em_ascent_;
    bounds.w = em_width_;
    bounds.h = em_ascent_ + em_descent_;
  }

  void draw(microtex::Graphics2D& g2, float x, float y) override {
    auto* dl = dynamic_cast<DisplayListGraphics2D*>(&g2);
    if (dl != nullptr) {
      dl->emit_text_run(src_, x, y, em_width_, em_size_, style_flags_);
    }
  }

 private:
  std::string src_;
  uint16_t style_flags_ = 0;
  float em_size_ = 1000.0f;
  float em_width_ = 0.0f;
  float em_ascent_ = 800.0f;
  float em_descent_ = 200.0f;
};

class LitexPlatformFactory final : public microtex::PlatformFactory {
 public:
  microtex::sptr<microtex::Font> createFont(const std::string& file) override {
    return std::make_shared<DummyFont>(file);
  }

  microtex::sptr<microtex::TextLayout> createTextLayout(
      const std::string& src,
      microtex::FontStyle style,
      float size) override {
    return std::make_shared<DisplayListTextLayout>(src, style, size);
  }
};

void ensure_platform_factory_locked() {
  static bool registered = false;
  if (!registered) {
    microtex::PlatformFactory::registerFactory(
        "litex_dl", std::make_unique<LitexPlatformFactory>());
    microtex::PlatformFactory::activate("litex_dl");
    registered = true;
  }
}

// Strip outermost $...$, $$...$$, \(...\), \[...\] if caller included delimiters.
std::string sanitize_latex_delimiters(std::string_view raw, bool& inferred_display) {
  auto trim_ws = [](std::string_view sv) -> std::string_view {
    size_t s = 0;
    size_t e = sv.size();
    while (s < e && (sv[s] == ' ' || sv[s] == '\t' || sv[s] == '\n' || sv[s] == '\r')) ++s;
    while (e > s && (sv[e - 1] == ' ' || sv[e - 1] == '\t' || sv[e - 1] == '\n' || sv[e - 1] == '\r')) --e;
    return sv.substr(s, e - s);
  };

  std::string_view sv = trim_ws(raw);
  if (sv.size() >= 4 && sv.substr(0, 2) == "$$" && sv.substr(sv.size() - 2) == "$$") {
    inferred_display = true;
    return std::string(trim_ws(sv.substr(2, sv.size() - 4)));
  }
  if (sv.size() >= 4 && sv.substr(0, 2) == "\\[" && sv.substr(sv.size() - 2) == "\\]") {
    inferred_display = true;
    return std::string(trim_ws(sv.substr(2, sv.size() - 4)));
  }
  if (sv.size() >= 4 && sv.substr(0, 2) == "\\(" && sv.substr(sv.size() - 2) == "\\)") {
    return std::string(trim_ws(sv.substr(2, sv.size() - 4)));
  }
  if (sv.size() >= 2 && sv.front() == '$' && sv.back() == '$') {
    return std::string(trim_ws(sv.substr(1, sv.size() - 2)));
  }
  return std::string(sv);
}

struct MacroResetGuard {
  ~MacroResetGuard() {
    microtex::NewCommandMacro::resetUserMacros();
  }
};

}  // namespace

struct Engine::Impl {
  // Currently delegates to mutex-guarded MicroTeX runtime + global stable path cache.
  bool dummy = true;
};

Engine::Engine() : impl_(std::make_unique<Impl>()) {}
Engine::~Engine() = default;

bool Engine::load_math_font_memory(const uint8_t* clm2_bytes,
                                   size_t len,
                                   std::string* loaded_name,
                                   std::string* err) {
  if (clm2_bytes == nullptr || len == 0) {
    if (err) *err = "empty clm2 buffer";
    return false;
  }
  std::lock_guard<std::mutex> lock(global_tex_mutex());
  ensure_platform_factory_locked();
  try {
    microtex::FontSrcData src(len, clm2_bytes);
    microtex::FontMeta meta;
    if (!microtex::MicroTeX::isInited()) {
      meta = microtex::MicroTeX::init(src);
    } else {
      meta = microtex::MicroTeX::addFont(src);
    }
    if (loaded_name) *loaded_name = meta.name;
    return true;
  } catch (const std::exception& ex) {
    if (err) *err = ex.what();
    return false;
  } catch (...) {
    if (err) *err = "unknown error loading math font";
    return false;
  }
}

bool Engine::load_math_font_file(const std::string& clm2_path,
                                 std::string* loaded_name,
                                 std::string* err) {
  std::ifstream ifs(clm2_path, std::ios::binary | std::ios::ate);
  if (!ifs.is_open()) {
    if (err) *err = "failed to open file: " + clm2_path;
    return false;
  }
  const std::streamsize sz = ifs.tellg();
  if (sz <= 0) {
    if (err) *err = "empty file: " + clm2_path;
    return false;
  }
  std::vector<uint8_t> buf(static_cast<size_t>(sz));
  ifs.seekg(0, std::ios::beg);
  if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) {
    if (err) *err = "failed to read file: " + clm2_path;
    return false;
  }
  return load_math_font_memory(buf.data(), buf.size(), loaded_name, err);
}

bool Engine::has_math_font() const {
  std::lock_guard<std::mutex> lock(global_tex_mutex());
  return microtex::MicroTeX::isInited() && !microtex::MicroTeX::mathFontNames().empty();
}

std::vector<std::string> Engine::math_font_names() const {
  std::lock_guard<std::mutex> lock(global_tex_mutex());
  if (!microtex::MicroTeX::isInited()) return {};
  return microtex::MicroTeX::mathFontNames();
}

bool Engine::set_default_math_font(const std::string& name) {
  std::lock_guard<std::mutex> lock(global_tex_mutex());
  if (!microtex::MicroTeX::isInited()) return false;
  return microtex::MicroTeX::setDefaultMathFont(name);
}

LayoutResult Engine::layout_latex(std::string_view latex_utf8,
                                  const LayoutOptions& opts,
                                  const TextMeasurer& measurer) const {
  LayoutResult res;
  bool inferred_display = opts.display_mode;
  const std::string body = sanitize_latex_delimiters(latex_utf8, inferred_display);
  res.normalized_latex = body;
  res.display_mode = inferred_display;

  if (body.empty()) {
    res.ok = true;
    return res;
  }

  std::lock_guard<std::mutex> lock(global_tex_mutex());
  ensure_platform_factory_locked();

  if (!microtex::MicroTeX::isInited()) {
    res.error = "no math font loaded; call load_math_font_memory() first";
    return res;
  }

  const float font_size = std::max(1.0f, opts.font_size_px);
  const float max_width = std::max(0.0f, opts.max_width_px);
  const float line_space = std::max(0.0f, opts.line_space_px);

  active_text_ctx().measurer = measurer ? &measurer : nullptr;
  active_text_ctx().fixed_scale = font_size / microtex::Env::fixedTextSize();

  MacroResetGuard macro_guard;
  std::unique_ptr<microtex::Render> render;
  try {
    const microtex::OverrideTeXStyle style_override{
        true,
        inferred_display ? microtex::TexStyle::display : microtex::TexStyle::text,
    };
    render.reset(microtex::MicroTeX::parse(
        body,
        max_width,
        font_size,
        line_space,
        opts.color_argb,
        opts.fill_width,
        style_override,
        opts.math_font_name,
        ""));
  } catch (const std::exception& ex) {
    active_text_ctx().measurer = nullptr;
    res.error = ex.what();
    return res;
  } catch (...) {
    active_text_ctx().measurer = nullptr;
    res.error = "unknown parse error";
    return res;
  }

  if (!render) {
    active_text_ctx().measurer = nullptr;
    res.error = "null render returned";
    return res;
  }

  try {
    res.width = std::max(0.0f, render->getWidthF());
    res.ascent = std::max(0.0f, render->getAscentF());
    res.depth = std::max(0.0f, render->getDepthF());
    res.height = std::max(0.0f, render->getHeightF());

    DisplayListGraphics2D g2(res.ops, opts.color_argb);
    render->draw(g2, 0, 0);
    res.ok = true;
  } catch (const std::exception& ex) {
    res.ops.clear();
    res.error = ex.what();
  } catch (...) {
    res.ops.clear();
    res.error = "unknown draw error";
  }

  active_text_ctx().measurer = nullptr;
  return res;
}

LayoutResult Engine::layout_mathml(std::string_view mathml_xml,
                                   const LayoutOptions& opts,
                                   const TextMeasurer& measurer) const {
  const MathMlResult conv = mathml_to_latex(mathml_xml);
  if (!conv.ok) {
    LayoutResult res;
    res.ok = false;
    res.error = conv.error;
    res.display_mode = opts.display_mode || conv.display_mode;
    return res;
  }
  LayoutOptions eff = opts;
  if (conv.display_mode) {
    eff.display_mode = true;
  }
  LayoutResult res = layout_latex(conv.latex, eff, measurer);
  res.normalized_latex = conv.latex;
  return res;
}

const GlyphPath* Engine::get_glyph_path(int32_t path_id) const {
  return global_path_cache().get(path_id);
}

}  // namespace litex
