// litex unit & regression test suite.
//
// Several MathML edge-case fixtures (glyph entities, MS Word prefixes, invisible
// operators U+2061-U+2064, fence pairing, table annotation, mmultiscripts, and
// XML security/robustness tests) are adapted from `asnunes/mathml-to-latex`
// (MIT License, https://github.com/asnunes/mathml-to-latex).

#include "litex/litex.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void expect_true(bool cond, const std::string& label, const std::string& detail = "") {
  if (!cond) {
    ++g_failures;
    std::cerr << "[FAIL] " << label;
    if (!detail.empty()) std::cerr << " -- " << detail;
    std::cerr << "\n";
  }
}

void expect_contains(const std::string& haystack,
                     const std::string& needle,
                     const std::string& label) {
  if (haystack.find(needle) == std::string::npos) {
    ++g_failures;
    std::cerr << "[FAIL] " << label << " -- expected substring '" << needle
              << "' in '" << haystack << "'\n";
  }
}

void expect_not_contains(const std::string& haystack,
                         const std::string& needle,
                         const std::string& label) {
  if (haystack.find(needle) != std::string::npos) {
    ++g_failures;
    std::cerr << "[FAIL] " << label << " -- unexpected substring '" << needle
              << "' in '" << haystack << "'\n";
  }
}

void expect_eq(const std::string& actual,
               const std::string& expected,
               const std::string& label) {
  if (actual != expected) {
    ++g_failures;
    std::cerr << "[FAIL] " << label << "\n  actual:   '" << actual
              << "'\n  expected: '" << expected << "'\n";
  }
}

// ---------------------------------------------------------------------------
// 1. Presentation MathML -> LaTeX tests (incl. asnunes/mathml-to-latex cases)
// ---------------------------------------------------------------------------

void test_mathml_to_latex() {
  // Semantics / TeX annotation fast path
  {
    const auto r = litex::mathml_to_latex(
        R"(<math display="block"><semantics><mrow><mi>x</mi></mrow>)"
        R"(<annotation encoding="application/x-tex">\int_0^\infty e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2}</annotation></semantics></math>)");
    expect_true(r.ok && r.display_mode && r.from_annotation, "semantics annotation fast path");
    expect_eq(r.latex, R"(\int_0^\infty e^{-x^2}\,dx = \frac{\sqrt{\pi}}{2})", "semantics annotation value");
  }

  // Quadratic formula
  {
    const auto r = litex::mathml_to_latex(R"(
      <math xmlns="http://www.w3.org/1998/Math/MathML" display="block">
        <mi>x</mi><mo>=</mo>
        <mfrac>
          <mrow><mo>&#x2212;</mo><mi>b</mi><mo>&#x00B1;</mo>
            <msqrt><msup><mi>b</mi><mn>2</mn></msup><mo>&#x2212;</mo><mn>4</mn><mi>a</mi><mi>c</mi></msqrt>
          </mrow>
          <mrow><mn>2</mn><mi>a</mi></mrow>
        </mfrac>
      </math>)");
    expect_true(r.ok && r.display_mode, "quadratic ok");
    expect_contains(r.latex, "\\frac", "quadratic frac");
    expect_contains(r.latex, "\\sqrt", "quadratic sqrt");
    expect_contains(r.latex, "\\pm", "quadratic pm");
  }

  // Epsilon, mu, cdot in mtext, imath, blacksquare (from asnunes/mathml-to-latex)
  {
    const auto r = litex::mathml_to_latex(
        "<math><mn>2</mn><mi>\xC2\xB5</mi><mi>s</mi></math>");
    expect_contains(r.latex, "\\mu", "micro sign -> \\mu");
  }
  {
    const auto r = litex::mathml_to_latex(
        "<math><msup><mrow><mtext>kg\xE2\x8B\x85m</mtext></mrow><mn>2</mn></msup></math>");
    expect_contains(r.latex, "\\text{kg}\\cdot\\text{m}", "cdot inside mtext");
  }
  {
    const auto r = litex::mathml_to_latex(
        "<math><mi>E</mi><mo>(</mo><msub><mi>W</mi><mi>\xC4\xB1</mi></msub><mo>)</mo><mo>=</mo><mi>\xCE\xBC</mi></math>");
    expect_contains(r.latex, "\\imath", "dotless i -> \\imath");
    expect_contains(r.latex, "\\left(", "paired parens");
  }

  // Invisible operators U+2061..U+2064 must never leak
  {
    const auto r1 = litex::mathml_to_latex("<math><mi>sin</mi><mo>&#x2061;</mo><mi>x</mi></math>");
    expect_eq(r1.latex, "\\sin x", "invisible function application");
    const auto r2 = litex::mathml_to_latex("<math><mn>2</mn><mo>&#x2062;</mo><mi>x</mi></math>");
    expect_eq(r2.latex, "2 x", "invisible times");
    const auto r3 = litex::mathml_to_latex("<math><mtext>f&#x2061;x</mtext></math>");
    expect_not_contains(r3.latex, "\xE2\x81\xA1", "no leaked U+2061");
  }

  // MS Word mml: namespace prefixes
  {
    const auto r = litex::mathml_to_latex(
        R"(<mml:math><mml:mfrac><mml:mrow><mml:mi>&#x0394;</mml:mi><mml:mi>y</mml:mi></mml:mrow><mml:mrow><mml:mi>&#x0394;</mml:mi><mml:mi>x</mml:mi></mml:mrow></mml:mfrac></mml:math>)");
    expect_contains(r.latex, "\\frac{\\Delta y}{\\Delta x}", "mml namespace prefix");
  }

  // Fence pairing: mixed intervals, toggled bars |a|+|b|, nested (|x|), norm ||x||
  {
    const auto r1 = litex::mathml_to_latex("<math><mrow><mo>(</mo><mi>a</mi><mo>,</mo><mi>b</mi><mo>]</mo></mrow></math>");
    expect_contains(r1.latex, "\\left(", "mixed interval open");
    expect_contains(r1.latex, "\\right]", "mixed interval close");

    const auto r2 = litex::mathml_to_latex(
        "<math><mrow><mo>|</mo><mi>a</mi><mo>|</mo><mo>+</mo><mo>|</mo><mi>b</mi><mo>|</mo></mrow></math>");
    expect_eq(r2.latex, "\\left|a\\right| + \\left|b\\right|", "toggled |a| + |b|");

    const auto r3 = litex::mathml_to_latex(
        "<math><mrow><mo>||</mo><mi>v</mi><mo>||</mo></mrow></math>");
    expect_eq(r3.latex, "\\left\\|v\\right\\|", "norm ||v||");
  }

  // Matrices (pmatrix, bmatrix) & piecewise cases
  {
    const auto r_mat = litex::mathml_to_latex(R"(
      <math>
        <mo>(</mo>
        <mtable>
          <mtr><mtd><mi>a</mi></mtd><mtd><mi>b</mi></mtd></mtr>
          <mtr><mtd><mi>c</mi></mtd><mtd><mi>d</mi></mtd></mtr>
        </mtable>
        <mo>)</mo>
      </math>)");
    expect_contains(r_mat.latex, "\\begin{pmatrix}", "pmatrix detection");
    expect_contains(r_mat.latex, "a & b \\\\ c & d", "pmatrix cells");

    const auto r_cases = litex::mathml_to_latex(R"(
      <math>
        <mi>f</mi><mo>(</mo><mi>x</mi><mo>)</mo><mo>=</mo>
        <mrow>
          <mo>{</mo>
          <mtable>
            <mtr><mtd><mn>1</mn></mtd><mtd><mtext>if </mtext><mi>x</mi><mo>&gt;</mo><mn>0</mn></mtd></mtr>
            <mtr><mtd><mn>0</mn></mtd><mtd><mtext>otherwise</mtext></mtd></mtr>
          </mtable>
        </mrow>
      </math>)");
    expect_contains(r_cases.latex, "\\begin{cases}", "cases detection");
    expect_contains(r_cases.latex, "\\text{if }", "mtext preserves trailing space");
  }

  // Legacy <mfenced> with separators
  {
    const auto r = litex::mathml_to_latex(
        R"(<math><mfenced open="[" close="]" separators=",;"><mi>a</mi><mi>b</mi><mi>c</mi></mfenced></math>)");
    expect_eq(r.latex, "\\left[a , b ; c\\right]", "mfenced multi separators");
  }

  // <mmultiscripts> with <mprescripts/> and <none/>
  {
    const auto r = litex::mathml_to_latex(R"(
      <math>
        <mmultiscripts>
          <mi mathvariant="normal">U</mi>
          <mprescripts/>
          <mn>238</mn>
        </mmultiscripts>
      </math>)");
    expect_contains(r.latex, "{}_{238}", "mmultiscripts presubscript");
    expect_contains(r.latex, "\\mathrm{U}", "mmultiscripts base");
  }

  // <munderover> big operator limits + <mover> accent + <menclose>
  {
    const auto r = litex::mathml_to_latex(R"(
      <math>
        <munderover><mo>&#x2211;</mo><mrow><mi>i</mi><mo>=</mo><mn>1</mn></mrow><mi>n</mi></munderover>
        <mover><mi>x</mi><mo>^</mo></mover>
      </math>)");
    expect_contains(r.latex, "\\sum_{i = 1}^{n}", "sum limits");
    expect_contains(r.latex, "\\hat{x}", "hat accent");

    const auto r_box = litex::mathml_to_latex(
        R"(<math><menclose notation="box"><mi>E</mi><mo>=</mo><mi>m</mi><msup><mi>c</mi><mn>2</mn></msup></menclose></math>)");
    expect_contains(r_box.latex, "\\boxed{", "menclose box");
  }

  // Security & robustness tests (adapted from asnunes/mathml-to-latex robustness.test.ts)
  {
    const auto r_pi = litex::mathml_to_latex("<math><mrow><?foo bar?><mn>1</mn><mo>+</mo><mn>2</mn></mrow></math>");
    expect_eq(r_pi.latex, "1 + 2", "processing instruction ignored");

    const auto r_com = litex::mathml_to_latex("<math><mrow><!-- --><mn>1</mn><mo>+</mo><mn>2</mn></mrow></math>");
    expect_eq(r_com.latex, "1 + 2", "comment ignored");

    const auto r_doc = litex::mathml_to_latex(
        R"(<!DOCTYPE math [ <!ENTITY x "INJECTED"> ]><math><mn>7</mn></math>)");
    expect_eq(r_doc.latex, "7", "doctype ignored");

    // 20,000 deeply nested <mrow> tags must NOT stack-overflow!
    std::string deep = "<math>";
    deep.reserve(20000 * 14 + 32);
    for (int i = 0; i < 20000; ++i) deep.append("<mrow>");
    deep.append("<mn>1</mn>");
    for (int i = 0; i < 20000; ++i) deep.append("</mrow>");
    deep.append("</math>");
    const auto r_deep = litex::mathml_to_latex(deep);
    expect_true(r_deep.ok, "deep mrow ok");
    expect_eq(r_deep.latex, "1", "deep 20k mrow flattened");

    // Garbage / non-math XML returns empty string gracefully
    expect_eq(litex::mathml_to_latex("garbage <<< not xml").latex, "", "garbage input");
    expect_eq(litex::mathml_to_latex("<div><span>no math</span></div>").latex, "", "non-math html");
  }
}

// ---------------------------------------------------------------------------
// 2. Engine layout, DisplayList geometry, caching, and dirty LaTeX hardening
// ---------------------------------------------------------------------------

void test_engine_layout() {
  litex::Engine engine;
  std::string font_name;
  std::string err;

  const std::string xits_path = std::string(LITEX_FONTS_DIR) + "/xits/XITSMath-Regular.clm2";
  const std::string lm_path = std::string(LITEX_FONTS_DIR) + "/lm-math/latinmodern-math.clm2";
  expect_true(engine.load_math_font_file(xits_path, &font_name, &err), "load XITSMath clm2", err);
  expect_true(!font_name.empty(), "XITS font name non-empty");
  expect_true(engine.load_math_font_file(lm_path, &font_name, &err), "load LatinModern clm2", err);
  expect_true(engine.math_font_names().size() == 2, "2 math fonts loaded");

  // Calculus / Linear Algebra / AMS / CJK / MathML end-to-end suite
  const std::vector<std::pair<std::string, std::string>> latex_cases = {
      {"inline_euler", R"(e^{i\pi} + 1 = 0)"},
      {"display_integral", R"(\int_{-\infty}^{\infty} e^{-x^2}\,dx = \sqrt{\pi})"},
      {"sum_limits", R"(\sum_{n=1}^{\infty} \frac{1}{n^2} = \frac{\pi^2}{6})"},
      {"pmatrix", R"(A = \begin{pmatrix} a_{11} & a_{12} \\ a_{21} & a_{22} \end{pmatrix})"},
      {"cases_cjk", R"(f(x) = \begin{cases} x^2, & \text{若 } x \ge 0 \\ -x, & \text{若 } x < 0 \end{cases})"},
      {"aligned_star", R"(\begin{align*} \nabla \cdot \mathbf{E} &= \frac{\rho}{\varepsilon_0} \\ \nabla \times \mathbf{B} &= \mu_0 \mathbf{J} + \mu_0 \varepsilon_0 \frac{\partial \mathbf{E}}{\partial t} \end{align*})"},
      {"boxed_cancel", R"(\boxed{\frac{\cancel{(x-1)}(x+1)}{\cancel{(x-1)}} = x + 1})"},
      {"color_bb", R"(\textcolor{#1a73e8}{\mathbb{R}^n \to \mathcal{F}(\Omega)})"},
      {"roots_binom", R"(\sqrt[3]{\binom{n}{k} + \frac{1}{1+\frac{1}{x}}})"},
      {"tag_label", R"(\begin{equation*} E = mc^2 \tag{1} \label{eq:einstein} \end{equation*})"},
      {"delim_wrap", R"($$ \left\| \sum_{k=1}^n x_k \right\|_2 \le \sum_{k=1}^n \|x_k\|_2 $$)"},
  };

  litex::TextMeasurer mock_measurer = [](const std::string& utf8, uint16_t, float px) {
    litex::TextMetrics m;
    m.width = static_cast<float>(utf8.size()) * px * 0.45f;
    m.ascent = px * 0.80f;
    m.descent = px * 0.20f;
    return m;
  };

  for (const auto& [name, tex] : latex_cases) {
    litex::LayoutOptions opts;
    opts.font_size_px = 18.0f;
    opts.display_mode = (name != "inline_euler");
    opts.color_argb = 0xFF1F2328u;
    const auto res = engine.layout_latex(tex, opts, mock_measurer);
    expect_true(res.ok, "layout_latex: " + name, res.error);
    expect_true(res.width > 1.0f && res.height > 1.0f, "positive dims: " + name);
    expect_true(res.ascent >= 0.0f && res.depth >= 0.0f &&
                    std::fabs((res.ascent + res.depth) - res.height) < 0.05f,
                "ascent+depth==height: " + name);
    expect_true(!res.ops.empty(), "non-empty ops: " + name);

    // Every emitted kGlyphPath op must resolve to a valid cached GlyphPath!
    int path_ops = 0;
    for (const auto& op : res.ops) {
      if (op.kind == litex::DrawOpKind::kGlyphPath) {
        ++path_ops;
        const auto* gp = engine.get_glyph_path(op.path_id);
        expect_true(gp != nullptr && !gp->cmds.empty(), "cached glyph path valid: " + name);
      }
    }
    expect_true(path_ops > 0, "emitted glyph paths: " + name);
  }

  // Verify CJK \text{若 } emitted kTextRun ops!
  {
    litex::LayoutOptions opts;
    opts.font_size_px = 18.0f;
    const auto res = engine.layout_latex(R"(\text{若 } x > 0)", opts, mock_measurer);
    expect_true(res.ok, "cjk text layout ok", res.error);
    bool found_cjk_run = false;
    for (const auto& op : res.ops) {
      if (op.kind == litex::DrawOpKind::kTextRun && op.text.find("\xE8\x8B\xA5") != std::string::npos) {
        found_cjk_run = true;
      }
    }
    expect_true(found_cjk_run, "cjk \\text{若} produced kTextRun");
  }

  // Verify \newcommand isolation across formulas (user macro must NOT leak!)
  {
    litex::LayoutOptions opts;
    opts.font_size_px = 16.0f;
    const auto r1 = engine.layout_latex(R"(\newcommand{\myvec}[1]{\mathbf{#1}} \myvec{v})", opts);
    expect_true(r1.ok, "scoped newcommand works", r1.error);
    // Re-defining \myvec in a second formula must NOT throw "already exists"!
    const auto r2 = engine.layout_latex(R"(\newcommand{\myvec}[1]{\vec{#1}} \myvec{u})", opts);
    expect_true(r2.ok, "newcommand does not leak across formulas", r2.error);
  }

  // End-to-end MathML -> DisplayList layout
  {
    const std::string mml = R"(
      <math xmlns="http://www.w3.org/1998/Math/MathML" display="block">
        <mrow>
          <msubsup><mo>&#x222B;</mo><mn>0</mn><mi>&#x221E;</mi></msubsup>
          <msup><mi>e</mi><mrow><mo>&#x2212;</mo><msup><mi>x</mi><mn>2</mn></msup></mrow></msup>
          <mi>d</mi><mi>x</mi><mo>=</mo>
          <mfrac><msqrt><mi>&#x03C0;</mi></msqrt><mn>2</mn></mfrac>
        </mrow>
      </math>)";
    litex::LayoutOptions opts;
    opts.font_size_px = 18.0f;
    const auto res = engine.layout_mathml(mml, opts);
    expect_true(res.ok && res.display_mode, "layout_mathml ok", res.error);
    expect_true(res.width > 20.0f && res.height > 15.0f && !res.ops.empty(), "layout_mathml geometry");
    expect_contains(res.normalized_latex, "\\frac", "layout_mathml normalized_latex");
  }

  // Dirty / malformed AI LaTeX crash-resistance suite (must NEVER crash, including upstream #188!)
  const std::vector<std::string> dirty_inputs = {
      R"(\\frac{100 \\times (100 + 1)}{2} = 5050)",  // upstream MicroTeX issue #188
      R"(\frac{a})",                                  // missing 2nd arg
      R"(\sqrt)",                                     // missing arg at EOF
      R"(\left( x + y)",                              // unmatched \left
      R"(x + y \right))",                             // unmatched \right
      R"({{{ x + y)",                                 // unclosed braces
      R"(x + y }})",                                  // extra closing braces
      R"(^2 + _3)",                                   // leading scripts with null base
      R"(\begin{unknownenv} x \end{unknownenv})",     // unknown environment
      R"(\notarealcommand{1}{2})",                    // unknown command
      R"($$)",                                        // empty dollars
      R"(\)",                                         // trailing backslash
      R"(&& \\ \\)",                                  // stray alignment outside array
  };
  for (size_t i = 0; i < dirty_inputs.size(); ++i) {
    litex::LayoutOptions opts;
    opts.font_size_px = 16.0f;
    const auto res = engine.layout_latex(dirty_inputs[i], opts);
    // Whether MicroTeX recovers or reports !ok, it must never crash or leave invalid state.
    expect_true(res.ok || !res.error.empty(), "dirty input safe #" + std::to_string(i));
  }
}

}  // namespace

int main() {
  test_mathml_to_latex();
  test_engine_layout();
  if (g_failures > 0) {
    std::cerr << "\nFAILED: " << g_failures << " assertion(s) failed.\n";
    return 1;
  }
  std::cout << "ALL LITEX TESTS PASSED!\n";
  return 0;
}
