#ifndef LITEX_MATHML_H_
#define LITEX_MATHML_H_

#include <cstdint>
#include <string>
#include <string_view>

namespace litex {

struct MathMlResult {
  bool ok = false;
  std::string latex;
  bool display_mode = false;
  bool from_annotation = false;
  std::string error;
};

// Convert Presentation MathML XML (e.g. "<math>...</math>") to normalized LaTeX.
// Priority:
//   1. <semantics><annotation encoding="application/x-tex|TeX|LaTeX">
//   2. <math alttext="..."> when it looks like genuine TeX math
//   3. Full recursive Presentation MathML -> LaTeX transpiler
MathMlResult mathml_to_latex(std::string_view mathml_xml);

// Map a Unicode math codepoint to a canonical LaTeX command name (e.g. U+2211 -> "\\sum")
// using curated priority overrides backed by MicroTeX's built-in 2,500+ symbol table.
// Returns empty string if no LaTeX command mapping exists.
std::string unicode_to_latex_symbol(char32_t cp);

}  // namespace litex

#endif  // LITEX_MATHML_H_
