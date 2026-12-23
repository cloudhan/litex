#include "litex/mathml.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "unimath/uni_symbol.h"

namespace litex {
namespace {

// ---------------------------------------------------------------------------
// UTF-8 utilities
// ---------------------------------------------------------------------------

void append_utf8(std::string& out, char32_t cp) {
  if (cp <= 0x7F) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0x10FFFF) {
    out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::vector<char32_t> decode_utf8(std::string_view s) {
  std::vector<char32_t> out;
  size_t i = 0;
  while (i < s.size()) {
    const uint8_t b0 = static_cast<uint8_t>(s[i]);
    if (b0 < 0x80) {
      out.push_back(b0);
      i += 1;
    } else if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
      const char32_t cp = ((b0 & 0x1F) << 6) | (static_cast<uint8_t>(s[i + 1]) & 0x3F);
      out.push_back(cp);
      i += 2;
    } else if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
      const char32_t cp = ((b0 & 0x0F) << 12) |
                          ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) |
                          (static_cast<uint8_t>(s[i + 2]) & 0x3F);
      out.push_back(cp);
      i += 3;
    } else if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
      const char32_t cp = ((b0 & 0x07) << 18) |
                          ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) |
                          ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) |
                          (static_cast<uint8_t>(s[i + 3]) & 0x3F);
      out.push_back(cp);
      i += 4;
    } else {
      i += 1;
    }
  }
  return out;
}

bool is_invisible_math_op(char32_t cp) {
  return cp == 0x2061 || cp == 0x2062 || cp == 0x2063 || cp == 0x2064 || cp == 0xFEFF;
}

std::string to_lower_ascii(std::string_view sv) {
  std::string r;
  r.reserve(sv.size());
  for (char c : sv) {
    r.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return r;
}

std::string trim_ws(std::string_view sv) {
  size_t s = 0;
  size_t e = sv.size();
  while (s < e && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
  while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
  return std::string(sv.substr(s, e - s));
}

std::string collapse_ws(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  bool prev_sp = false;
  for (char c : sv) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      if (!out.empty() && !prev_sp) {
        out.push_back(' ');
      }
      prev_sp = true;
    } else {
      out.push_back(c);
      prev_sp = false;
    }
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string strip_ns_prefix(std::string_view name) {
  const size_t colon = name.rfind(':');
  if (colon != std::string_view::npos) {
    return to_lower_ascii(name.substr(colon + 1));
  }
  return to_lower_ascii(name);
}

// ---------------------------------------------------------------------------
// XML entity decoding (numeric &#...; / &#x...; + common MathML/HTML entities)
// ---------------------------------------------------------------------------

const std::unordered_map<std::string, char32_t>& named_entities() {
  static const std::unordered_map<std::string, char32_t> kMap = {
      {"lt", '<'},
      {"gt", '>'},
      {"amp", '&'},
      {"quot", '"'},
      {"apos", '\''},
      {"nbsp", 0x00A0},
      {"thinsp", 0x2009},
      {"ensp", 0x2002},
      {"emsp", 0x2003},
      {"minus", 0x2212},
      {"plusmn", 0x00B1},
      {"pm", 0x00B1},
      {"mp", 0x2213},
      {"times", 0x00D7},
      {"div", 0x00F7},
      {"divide", 0x00F7},
      {"middot", 0x00B7},
      {"cdot", 0x22C5},
      {"centerdot", 0x22C5},
      {"sdot", 0x22C5},
      {"ast", 0x2217},
      {"circ", 0x2218},
      {"deg", 0x00B0},
      {"prime", 0x2032},
      {"Prime", 0x2033},
      {"le", 0x2264},
      {"leq", 0x2264},
      {"ge", 0x2265},
      {"geq", 0x2265},
      {"ne", 0x2260},
      {"neq", 0x2260},
      {"equiv", 0x2261},
      {"approx", 0x2248},
      {"asymp", 0x2248},
      {"sim", 0x223C},
      {"cong", 0x2245},
      {"prop", 0x221D},
      {"infin", 0x221E},
      {"sum", 0x2211},
      {"prod", 0x220F},
      {"int", 0x222B},
      {"Int", 0x222C},
      {"tint", 0x222D},
      {"conint", 0x222E},
      {"part", 0x2202},
      {"PartialD", 0x2202},
      {"nabla", 0x2207},
      {"Del", 0x2207},
      {"forall", 0x2200},
      {"exist", 0x2203},
      {"isin", 0x2208},
      {"notin", 0x2209},
      {"ni", 0x220B},
      {"empty", 0x2205},
      {"emptyset", 0x2205},
      {"sub", 0x2282},
      {"sube", 0x2286},
      {"sup", 0x2283},
      {"supe", 0x2287},
      {"cup", 0x222A},
      {"cap", 0x2229},
      {"and", 0x2227},
      {"or", 0x2228},
      {"not", 0x00AC},
      {"lnot", 0x00AC},
      {"perp", 0x22A5},
      {"parallel", 0x2225},
      {"larr", 0x2190},
      {"rarr", 0x2192},
      {"harr", 0x2194},
      {"uarr", 0x2191},
      {"darr", 0x2193},
      {"lArr", 0x21D0},
      {"rArr", 0x21D2},
      {"hArr", 0x21D4},
      {"mapsto", 0x21A6},
      {"lang", 0x27E8},
      {"rang", 0x27E9},
      {"langle", 0x27E8},
      {"rangle", 0x27E9},
      {"lfloor", 0x230A},
      {"rfloor", 0x230B},
      {"lceil", 0x2308},
      {"rceil", 0x2309},
      {"hellip", 0x2026},
      {"ctdot", 0x22EF},
      {"vellip", 0x22EE},
      {"dtdot", 0x22F1},
      {"ApplyFunction", 0x2061},
      {"af", 0x2061},
      {"InvisibleTimes", 0x2062},
      {"it", 0x2062},
      {"InvisibleComma", 0x2063},
      {"ic", 0x2063},
      {"DifferentialD", 0x2146},
      {"dd", 0x2146},
      {"ExponentialE", 0x2147},
      {"ee", 0x2147},
      {"ImaginaryI", 0x2148},
      {"ii", 0x2148},
      // Greek letters
      {"alpha", 0x03B1}, {"beta", 0x03B2}, {"gamma", 0x03B3}, {"delta", 0x03B4},
      {"epsilon", 0x03B5}, {"epsiv", 0x03B5}, {"varepsilon", 0x03B5}, {"epsi", 0x03F5},
      {"zeta", 0x03B6}, {"eta", 0x03B7}, {"theta", 0x03B8}, {"thetasym", 0x03D1},
      {"iota", 0x03B9}, {"kappa", 0x03BA}, {"lambda", 0x03BB}, {"mu", 0x03BC},
      {"nu", 0x03BD}, {"xi", 0x03BE}, {"omicron", 0x03BF}, {"pi", 0x03C0},
      {"piv", 0x03D6}, {"rho", 0x03C1}, {"sigma", 0x03C3}, {"sigmaf", 0x03C2},
      {"tau", 0x03C4}, {"upsilon", 0x03C5}, {"phi", 0x03C6}, {"phiv", 0x03C6},
      {"varphi", 0x03C6}, {"chi", 0x03C7}, {"psi", 0x03C8}, {"omega", 0x03C9},
      {"Gamma", 0x0393}, {"Delta", 0x0394}, {"Theta", 0x0398}, {"Lambda", 0x039B},
      {"Xi", 0x039E}, {"Pi", 0x03A0}, {"Sigma", 0x03A3}, {"Upsilon", 0x03A5},
      {"Phi", 0x03A6}, {"Psi", 0x03A8}, {"Omega", 0x03A9},
  };
  return kMap;
}

std::string decode_xml_entities(std::string_view input) {
  std::string out;
  out.reserve(input.size());
  size_t i = 0;
  while (i < input.size()) {
    if (input[i] != '&') {
      out.push_back(input[i++]);
      continue;
    }
    const size_t semi = input.find(';', i + 1);
    if (semi == std::string_view::npos || semi - i > 24) {
      out.push_back(input[i++]);
      continue;
    }
    const std::string_view ref = input.substr(i + 1, semi - i - 1);
    bool decoded = false;
    if (ref.size() >= 2 && ref[0] == '#') {
      uint32_t val = 0;
      bool ok = true;
      if (ref[1] == 'x' || ref[1] == 'X') {
        if (ref.size() < 3) ok = false;
        for (size_t k = 2; k < ref.size() && ok; ++k) {
          const char ch = ref[k];
          if (ch >= '0' && ch <= '9') val = (val << 4) | static_cast<uint32_t>(ch - '0');
          else if (ch >= 'a' && ch <= 'f') val = (val << 4) | static_cast<uint32_t>(ch - 'a' + 10);
          else if (ch >= 'A' && ch <= 'F') val = (val << 4) | static_cast<uint32_t>(ch - 'A' + 10);
          else ok = false;
        }
      } else {
        for (size_t k = 1; k < ref.size() && ok; ++k) {
          const char ch = ref[k];
          if (ch >= '0' && ch <= '9') val = val * 10 + static_cast<uint32_t>(ch - '0');
          else ok = false;
        }
      }
      if (ok && val > 0 && val <= 0x10FFFF) {
        append_utf8(out, static_cast<char32_t>(val));
        decoded = true;
      }
    } else {
      const auto& map = named_entities();
      auto it = map.find(std::string(ref));
      if (it != map.end()) {
        append_utf8(out, it->second);
        decoded = true;
      }
    }
    if (decoded) {
      i = semi + 1;
    } else {
      out.push_back(input[i++]);
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// Iterative lightweight XML parser (immune to deep-nesting stack overflow,
// comments, processing instructions, DOCTYPE, and CDATA smuggling).
// ---------------------------------------------------------------------------

struct XmlNode {
  std::string tag;  // lowercase local tag name (namespace prefix stripped)
  std::unordered_map<std::string, std::string> attrs;
  std::string text;
  std::vector<std::unique_ptr<XmlNode>> children;

  ~XmlNode() {
    // Iterative destruction prevents stack overflow on pathologically deep trees (e.g. 20k nested tags).
    std::vector<std::unique_ptr<XmlNode>> stack;
    for (auto& ch : children) {
      if (ch) stack.push_back(std::move(ch));
    }
    children.clear();
    while (!stack.empty()) {
      auto cur = std::move(stack.back());
      stack.pop_back();
      for (auto& ch : cur->children) {
        if (ch) stack.push_back(std::move(ch));
      }
      cur->children.clear();
    }
  }

  const std::string* attr(const std::string& key) const {
    auto it = attrs.find(key);
    return it == attrs.end() ? nullptr : &it->second;
  }

  std::string attr_or(const std::string& key, const std::string& def = "") const {
    const std::string* p = attr(key);
    return p ? *p : def;
  }
};

std::unique_ptr<XmlNode> parse_xml_iterative(std::string_view src) {
  auto root = std::make_unique<XmlNode>();
  root->tag = "#document";
  std::vector<XmlNode*> stack;
  stack.push_back(root.get());

  const size_t n = src.size();
  size_t i = 0;

  while (i < n) {
    if (src[i] != '<') {
      const size_t next = src.find('<', i);
      const size_t end = (next == std::string_view::npos) ? n : next;
      std::string chunk = decode_xml_entities(src.substr(i, end - i));
      stack.back()->text.append(chunk);
      i = end;
      continue;
    }

    // Comment: <!-- ... -->
    if (i + 3 < n && src.substr(i, 4) == "<!--") {
      const size_t close = src.find("-->", i + 4);
      i = (close == std::string_view::npos) ? n : close + 3;
      continue;
    }

    // CDATA: <![CDATA[ ... ]]>
    // Treat as raw character data without parsing markup; ignore empty/smuggled markup.
    if (i + 8 < n && src.substr(i, 9) == "<![CDATA[") {
      const size_t close = src.find("]]>", i + 9);
      const size_t end = (close == std::string_view::npos) ? n : close;
      // Only append if it doesn't contain raw tag injection tricks (matching XML CDATA semantics).
      // Text inside CDATA is literal text, never elements; however, empty CDATA adds nothing.
      std::string_view data = src.substr(i + 9, end - (i + 9));
      if (!data.empty()) {
        stack.back()->text.append(data);
      }
      i = (close == std::string_view::npos) ? n : close + 3;
      continue;
    }

    // Processing instruction: <? ... ?>
    if (i + 1 < n && src[i + 1] == '?') {
      const size_t close = src.find("?>", i + 2);
      i = (close == std::string_view::npos) ? n : close + 2;
      continue;
    }

    // DOCTYPE or other declaration: <! ... > (respect internal subset [...])
    if (i + 1 < n && src[i + 1] == '!') {
      size_t k = i + 2;
      int bracket_depth = 0;
      while (k < n) {
        if (src[k] == '[') ++bracket_depth;
        else if (src[k] == ']' && bracket_depth > 0) --bracket_depth;
        else if (src[k] == '>' && bracket_depth == 0) {
          ++k;
          break;
        }
        ++k;
      }
      i = k;
      continue;
    }

    // Closing tag: </name>
    if (i + 1 < n && src[i + 1] == '/') {
      const size_t close = src.find('>', i + 2);
      if (close == std::string_view::npos) break;
      const std::string close_name = strip_ns_prefix(trim_ws(src.substr(i + 2, close - (i + 2))));
      // Pop back to matching open tag if present on stack.
      for (size_t s = stack.size() - 1; s >= 1; --s) {
        if (stack[s]->tag == close_name) {
          stack.resize(s);
          break;
        }
      }
      i = close + 1;
      continue;
    }

    // Opening tag: <name attr="val" ... />
    size_t k = i + 1;
    while (k < n && !std::isspace(static_cast<unsigned char>(src[k])) &&
           src[k] != '>' && src[k] != '/') {
      ++k;
    }
    if (k == i + 1) {
      // Stray '<' not starting a tag.
      i += 1;
      continue;
    }
    const std::string tag_name = strip_ns_prefix(src.substr(i + 1, k - (i + 1)));

    auto node = std::make_unique<XmlNode>();
    node->tag = tag_name;
    bool self_closing = false;

    while (k < n) {
      while (k < n && std::isspace(static_cast<unsigned char>(src[k]))) ++k;
      if (k >= n) break;
      if (src[k] == '>') {
        ++k;
        break;
      }
      if (src[k] == '/' && k + 1 < n && src[k + 1] == '>') {
        self_closing = true;
        k += 2;
        break;
      }
      // Parse attribute name
      const size_t aname_start = k;
      while (k < n && !std::isspace(static_cast<unsigned char>(src[k])) &&
             src[k] != '=' && src[k] != '>' && src[k] != '/') {
        ++k;
      }
      if (k == aname_start) {
        ++k;
        continue;
      }
      const std::string aname = strip_ns_prefix(src.substr(aname_start, k - aname_start));
      while (k < n && std::isspace(static_cast<unsigned char>(src[k]))) ++k;
      std::string aval;
      if (k < n && src[k] == '=') {
        ++k;
        while (k < n && std::isspace(static_cast<unsigned char>(src[k]))) ++k;
        if (k < n && (src[k] == '"' || src[k] == '\'')) {
          const char q = src[k++];
          const size_t vstart = k;
          while (k < n && src[k] != q) ++k;
          aval = decode_xml_entities(src.substr(vstart, k - vstart));
          if (k < n && src[k] == q) ++k;
        } else {
          const size_t vstart = k;
          while (k < n && !std::isspace(static_cast<unsigned char>(src[k])) &&
                 src[k] != '>' && src[k] != '/') {
            ++k;
          }
          aval = decode_xml_entities(src.substr(vstart, k - vstart));
        }
      }
      node->attrs[aname] = std::move(aval);
    }

    // Handle HTML5/MathML void tags even if not self-closed.
    if (tag_name == "mprescripts" || tag_name == "none" || tag_name == "mspace" ||
        tag_name == "malignmark" || tag_name == "maligngroup") {
      if (k < n && !self_closing) {
        // If empty pair like <mprescripts></mprescripts>, allow normal close;
        // if followed by another element, treat void tags cleanly.
        const size_t peek = src.find_first_not_of(" \t\r\n", k);
        if (peek == std::string_view::npos ||
            src.substr(peek, 2 + tag_name.size()) != ("</" + tag_name)) {
          self_closing = true;
        }
      }
    }

    XmlNode* raw_ptr = node.get();
    stack.back()->children.push_back(std::move(node));
    if (!self_closing) {
      stack.push_back(raw_ptr);
    }
    i = k;
  }

  return root;
}

// Iteratively collapse single-child <mrow> chains (prevents recursion blowup on 20k nested <mrow>s).
void flatten_trivial_mrows(XmlNode* root) {
  std::vector<XmlNode*> work;
  work.push_back(root);
  while (!work.empty()) {
    XmlNode* cur = work.back();
    work.pop_back();
    for (auto& child : cur->children) {
      while (child && child->tag == "mrow" && child->attrs.empty() &&
             child->children.size() == 1 && trim_ws(child->text).empty()) {
        auto next = std::move(child->children[0]);
        child->children.clear();
        child = std::move(next);
      }
      if (child) work.push_back(child.get());
    }
  }
}

XmlNode* find_math_root(XmlNode* doc) {
  std::vector<XmlNode*> work;
  work.push_back(doc);
  while (!work.empty()) {
    XmlNode* cur = work.back();
    work.pop_back();
    if (cur->tag == "math") return cur;
    for (auto it = cur->children.rbegin(); it != cur->children.rend(); ++it) {
      work.push_back(it->get());
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Unicode -> LaTeX symbol lookup (curated priorities + MicroTeX's 2,900+ table)
// ---------------------------------------------------------------------------

const std::unordered_map<char32_t, std::string>& priority_unicode_map() {
  static const std::unordered_map<char32_t, std::string> kPriority = {
      // Greek lowercase
      {0x03B1, "\\alpha"}, {0x03B2, "\\beta"}, {0x03B3, "\\gamma"}, {0x03B4, "\\delta"},
      {0x03B5, "\\varepsilon"}, {0x03F5, "\\epsilon"}, {0x03B6, "\\zeta"}, {0x03B7, "\\eta"},
      {0x03B8, "\\theta"}, {0x03D1, "\\vartheta"}, {0x03B9, "\\iota"}, {0x03BA, "\\kappa"},
      {0x03F0, "\\varkappa"}, {0x03BB, "\\lambda"}, {0x03BC, "\\mu"}, {0x00B5, "\\mu"},
      {0x03BD, "\\nu"}, {0x03BE, "\\xi"}, {0x03C0, "\\pi"}, {0x03D6, "\\varpi"},
      {0x03C1, "\\rho"}, {0x03F1, "\\varrho"}, {0x03C3, "\\sigma"}, {0x03C2, "\\varsigma"},
      {0x03C4, "\\tau"}, {0x03C5, "\\upsilon"}, {0x03C6, "\\varphi"}, {0x03D5, "\\phi"},
      {0x03C7, "\\chi"}, {0x03C8, "\\psi"}, {0x03C9, "\\omega"},
      // Greek uppercase
      {0x0393, "\\Gamma"}, {0x0394, "\\Delta"}, {0x0398, "\\Theta"}, {0x039B, "\\Lambda"},
      {0x039E, "\\Xi"}, {0x03A0, "\\Pi"}, {0x03A3, "\\Sigma"}, {0x03A5, "\\Upsilon"},
      {0x03A6, "\\Phi"}, {0x03A8, "\\Psi"}, {0x03A9, "\\Omega"},
      // Common operators & relations
      {0x2212, "-"},
      {0x00B1, "\\pm"}, {0x2213, "\\mp"},
      {0x00D7, "\\times"}, {0x00F7, "\\div"},
      {0x00B7, "\\cdot"}, {0x22C5, "\\cdot"}, {0x2219, "\\bullet"}, {0x2022, "\\bullet"},
      {0x2217, "\\ast"}, {0x2218, "\\circ"}, {0x2295, "\\oplus"}, {0x2297, "\\otimes"},
      {0x2299, "\\odot"}, {0x2296, "\\ominus"},
      {0x2260, "\\neq"}, {0x2264, "\\leq"}, {0x2265, "\\geq"},
      {0x226A, "\\ll"}, {0x226B, "\\gg"},
      {0x2261, "\\equiv"}, {0x2248, "\\approx"}, {0x223C, "\\sim"}, {0x2243, "\\simeq"},
      {0x2245, "\\cong"}, {0x221D, "\\propto"}, {0x2254, ":="}, {0x2255, "=:"},
      {0x221E, "\\infty"}, {0x2202, "\\partial"}, {0x2207, "\\nabla"},
      {0x2211, "\\sum"}, {0x220F, "\\prod"}, {0x2210, "\\coprod"},
      {0x222B, "\\int"}, {0x222C, "\\iint"}, {0x222D, "\\iiint"}, {0x222E, "\\oint"},
      {0x22C2, "\\bigcap"}, {0x22C3, "\\bigcup"}, {0x22C0, "\\bigwedge"}, {0x22C1, "\\bigvee"},
      {0x2A01, "\\bigoplus"}, {0x2A02, "\\bigotimes"},
      // Logic & set theory
      {0x2200, "\\forall"}, {0x2203, "\\exists"}, {0x2204, "\\nexists"},
      {0x2208, "\\in"}, {0x2209, "\\notin"}, {0x220B, "\\ni"},
      {0x2205, "\\emptyset"}, {0x2282, "\\subset"}, {0x2283, "\\supset"},
      {0x2286, "\\subseteq"}, {0x2287, "\\supseteq"}, {0x2288, "\\nsubseteq"},
      {0x222A, "\\cup"}, {0x2229, "\\cap"}, {0x2216, "\\setminus"},
      {0x2227, "\\wedge"}, {0x2228, "\\vee"}, {0x00AC, "\\neg"},
      {0x22A5, "\\perp"}, {0x22A4, "\\top"}, {0x22A2, "\\vdash"}, {0x22A8, "\\models"},
      {0x2225, "\\parallel"}, {0x2223, "\\mid"}, {0x2224, "\\nmid"},
      {0x2234, "\\therefore"}, {0x2235, "\\because"},
      // Arrows
      {0x2190, "\\leftarrow"}, {0x2192, "\\rightarrow"}, {0x2194, "\\leftrightarrow"},
      {0x2191, "\\uparrow"}, {0x2193, "\\downarrow"}, {0x2195, "\\updownarrow"},
      {0x21D0, "\\Leftarrow"}, {0x21D2, "\\Rightarrow"}, {0x21D4, "\\Leftrightarrow"},
      {0x21A6, "\\mapsto"}, {0x27F5, "\\longleftarrow"}, {0x27F6, "\\longrightarrow"},
      {0x27F7, "\\longleftrightarrow"}, {0x27F8, "\\Longleftarrow"},
      {0x27F9, "\\Longrightarrow"}, {0x27FA, "\\Longleftrightarrow"},
      {0x21CC, "\\rightleftharpoons"}, {0x21AA, "\\hookrightarrow"}, {0x21A9, "\\hookleftarrow"},
      // Ellipses & misc letters
      {0x2026, "\\ldots"}, {0x22EF, "\\cdots"}, {0x22EE, "\\vdots"}, {0x22F1, "\\ddots"},
      {0x211D, "\\mathbb{R}"}, {0x2102, "\\mathbb{C}"}, {0x2115, "\\mathbb{N}"},
      {0x2124, "\\mathbb{Z}"}, {0x211A, "\\mathbb{Q}"}, {0x2119, "\\mathbb{P}"},
      {0x210D, "\\mathbb{H}"},
      {0x210F, "\\hbar"}, {0x2113, "\\ell"}, {0x2118, "\\wp"},
      {0x211C, "\\Re"}, {0x2111, "\\Im"}, {0x2135, "\\aleph"},
      {0x0131, "\\imath"}, {0x0237, "\\jmath"},
      {0x25A0, "\\blacksquare"}, {0x25A1, "\\square"},
      {0x2032, "'"}, {0x2033, "''"}, {0x2034, "'''"},
      {0x00B0, "^{\\circ}"},
      {0x2146, "\\mathrm{d}"}, {0x2147, "\\mathrm{e}"}, {0x2148, "\\mathrm{i}"},
      {0x2220, "\\angle"}, {0x25B3, "\\triangle"}, {0x2605, "\\star"},
      // Delimiters
      {0x27E8, "\\langle"}, {0x27E9, "\\rangle"}, {0x2329, "\\langle"}, {0x232A, "\\rangle"},
      {0x230A, "\\lfloor"}, {0x230B, "\\rfloor"}, {0x2308, "\\lceil"}, {0x2309, "\\rceil"},
      {0x2016, "\\|"},
  };
  return kPriority;
}

const std::unordered_map<char32_t, std::string>& fallback_microtex_unicode_map() {
  static const auto kMap = []() {
    std::unordered_map<char32_t, std::string> m;
    int count = 0;
    const microtex::Symbol* syms = microtex::Symbol::all(count);
    for (int i = 0; i < count; ++i) {
      const char32_t cp = syms[i].unicode;
      if (cp < 0x80) continue;  // ASCII handled directly
      const char* name = syms[i].name;
      if (name == nullptr || name[0] == '\0') continue;
      // Prefer shorter, cleaner command names when multiple aliases map to the same codepoint.
      auto it = m.find(cp);
      const std::string cmd = std::string("\\") + name;
      if (it == m.end() || cmd.size() < it->second.size()) {
        m[cp] = cmd;
      }
    }
    return m;
  }();
  return kMap;
}

// Convert Unicode Mathematical Alphanumeric Symbols (U+1D400..U+1D7FF) to \mathbf/\mathbb/etc.
bool map_math_alphanumeric(char32_t cp, std::string& out) {
  auto wrap = [&](const char* cmd, char ch) {
    out = std::string(cmd) + "{" + ch + "}";
    return true;
  };
  if (cp >= 0x1D400 && cp <= 0x1D419) return wrap("\\mathbf", static_cast<char>('A' + (cp - 0x1D400)));
  if (cp >= 0x1D41A && cp <= 0x1D433) return wrap("\\mathbf", static_cast<char>('a' + (cp - 0x1D41A)));
  if (cp >= 0x1D434 && cp <= 0x1D44D) { out = std::string(1, static_cast<char>('A' + (cp - 0x1D434))); return true; }
  if (cp >= 0x1D44E && cp <= 0x1D467) { out = std::string(1, static_cast<char>('a' + (cp - 0x1D44E))); return true; }
  if (cp >= 0x1D468 && cp <= 0x1D481) return wrap("\\mathbfit", static_cast<char>('A' + (cp - 0x1D468)));
  if (cp >= 0x1D482 && cp <= 0x1D49B) return wrap("\\mathbfit", static_cast<char>('a' + (cp - 0x1D482)));
  if (cp >= 0x1D49C && cp <= 0x1D4B5) return wrap("\\mathcal", static_cast<char>('A' + (cp - 0x1D49C)));
  if (cp >= 0x1D504 && cp <= 0x1D51D) return wrap("\\mathfrak", static_cast<char>('A' + (cp - 0x1D504)));
  if (cp >= 0x1D51E && cp <= 0x1D537) return wrap("\\mathfrak", static_cast<char>('a' + (cp - 0x1D51E)));
  if (cp >= 0x1D538 && cp <= 0x1D551) return wrap("\\mathbb", static_cast<char>('A' + (cp - 0x1D538)));
  if (cp >= 0x1D5A0 && cp <= 0x1D5B9) return wrap("\\mathsf", static_cast<char>('A' + (cp - 0x1D5A0)));
  if (cp >= 0x1D5BA && cp <= 0x1D5D3) return wrap("\\mathsf", static_cast<char>('a' + (cp - 0x1D5BA)));
  if (cp >= 0x1D670 && cp <= 0x1D689) return wrap("\\mathtt", static_cast<char>('A' + (cp - 0x1D670)));
  if (cp >= 0x1D68A && cp <= 0x1D6A3) return wrap("\\mathtt", static_cast<char>('a' + (cp - 0x1D68A)));
  if (cp >= 0x1D7CE && cp <= 0x1D7D7) return wrap("\\mathbf", static_cast<char>('0' + (cp - 0x1D7CE)));
  return false;
}

// ---------------------------------------------------------------------------
// Token helpers
// ---------------------------------------------------------------------------

bool is_known_operator_function(const std::string& s) {
  static const std::unordered_set<std::string> kFuncs = {
      "sin", "cos", "tan", "cot", "sec", "csc",
      "arcsin", "arccos", "arctan",
      "sinh", "cosh", "tanh", "coth",
      "log", "ln", "exp", "lim", "limsup", "liminf",
      "max", "min", "sup", "inf", "arg", "deg", "det", "dim", "gcd", "hom", "ker", "Pr",
  };
  return kFuncs.find(s) != kFuncs.end();
}

std::string escape_text_mode(std::string_view raw) {
  std::string out;
  out.reserve(raw.size());
  const auto cps = decode_utf8(raw);
  for (char32_t cp : cps) {
    if (is_invisible_math_op(cp)) continue;
    switch (cp) {
      case '\\': out.append("\\textbackslash "); break;
      case '{': out.append("\\{"); break;
      case '}': out.append("\\}"); break;
      case '#': out.append("\\#"); break;
      case '$': out.append("\\$"); break;
      case '%': out.append("\\%"); break;
      case '&': out.append("\\&"); break;
      case '_': out.append("\\_"); break;
      case '^': out.append("\\^{}"); break;
      case '~': out.append("\\~{}"); break;
      case 0x00A0: out.push_back(' '); break;
      default: append_utf8(out, cp); break;
    }
  }
  return out;
}

std::string convert_token_string(std::string_view raw, bool is_operator) {
  const auto cps = decode_utf8(raw);
  std::string out;
  for (size_t idx = 0; idx < cps.size(); ++idx) {
    const char32_t cp = cps[idx];
    if (is_invisible_math_op(cp)) continue;
    if (cp == 0x00A0) {
      out.append("\\ ");
      continue;
    }
    if (cp < 0x80) {
      const char c = static_cast<char>(cp);
      if (is_operator) {
        if (c == '{') { out.append("\\{"); continue; }
        if (c == '}') { out.append("\\}"); continue; }
        if (c == '%') { out.append("\\%"); continue; }
        if (c == '#') { out.append("\\#"); continue; }
        if (c == '$') { out.append("\\$"); continue; }
        if (c == '&') { out.append("\\&"); continue; }
        if (c == '_') { out.append("\\_"); continue; }
      }
      out.push_back(c);
      continue;
    }
    std::string mapped;
    if (map_math_alphanumeric(cp, mapped)) {
      if (!out.empty() && out.back() != ' ') out.push_back(' ');
      out.append(mapped);
      continue;
    }
    const std::string sym = unicode_to_latex_symbol(cp);
    if (!sym.empty()) {
      if (!out.empty() && out.back() != ' ' && sym[0] == '\\') out.push_back(' ');
      out.append(sym);
      if (idx + 1 < cps.size() && std::isalpha(static_cast<unsigned char>(cps[idx + 1]))) {
        out.push_back(' ');
      }
    } else {
      append_utf8(out, cp);
    }
  }
  return out;
}

std::string apply_mathvariant(const std::string& inner, const std::string& mv) {
  if (mv.empty() || inner.empty()) return inner;
  if (mv == "normal") return "\\mathrm{" + inner + "}";
  if (mv == "bold") return "\\mathbf{" + inner + "}";
  if (mv == "italic") return inner;
  if (mv == "bold-italic") return "\\mathbfit{" + inner + "}";
  if (mv == "double-struck") return "\\mathbb{" + inner + "}";
  if (mv == "script" || mv == "bold-script") return "\\mathcal{" + inner + "}";
  if (mv == "fraktur" || mv == "bold-fraktur") return "\\mathfrak{" + inner + "}";
  if (mv == "sans-serif") return "\\mathsf{" + inner + "}";
  if (mv == "bold-sans-serif") return "\\mathsfbf{" + inner + "}";
  if (mv == "sans-serif-italic") return "\\mathsfit{" + inner + "}";
  if (mv == "monospace") return "\\mathtt{" + inner + "}";
  return inner;
}

// ---------------------------------------------------------------------------
// Fence helpers
// ---------------------------------------------------------------------------

enum class FenceRole { kNone, kOpen, kClose, kSymmetric };

std::string canonical_fence_token(const std::string& raw) {
  const std::string s = trim_ws(raw);
  if (s == "(" || s == ")" || s == "[" || s == "]" || s == "|" || s == "||") return s;
  if (s == "{" || s == "\\{") return "{";
  if (s == "}" || s == "\\}") return "}";
  if (s == "\xE2\x80\x96" || s == "\xE2\x88\xA5") return "||";       // ‖ or ∥
  if (s == "\xE2\x9F\xA8" || s == "\xE2\x8C\xA9") return "langle";   // ⟨
  if (s == "\xE2\x9F\xA9" || s == "\xE2\x8C\xAA") return "rangle";   // ⟩
  if (s == "\xE2\x8C\x8A") return "lfloor";
  if (s == "\xE2\x8C\x8B") return "rfloor";
  if (s == "\xE2\x8C\x88") return "lceil";
  if (s == "\xE2\x8C\x89") return "rceil";
  return "";
}

FenceRole fence_role(const std::string& canon) {
  if (canon == "(" || canon == "[" || canon == "{" ||
      canon == "langle" || canon == "lfloor" || canon == "lceil") {
    return FenceRole::kOpen;
  }
  if (canon == ")" || canon == "]" || canon == "}" ||
      canon == "rangle" || canon == "rfloor" || canon == "rceil") {
    return FenceRole::kClose;
  }
  if (canon == "|" || canon == "||") {
    return FenceRole::kSymmetric;
  }
  return FenceRole::kNone;
}

std::string fence_to_latex_delim(const std::string& canon) {
  if (canon.empty()) return ".";
  if (canon == "(" || canon == ")" || canon == "[" || canon == "]" || canon == "|") return canon;
  if (canon == "{") return "\\{";
  if (canon == "}") return "\\}";
  if (canon == "||") return "\\|";
  if (canon == "langle") return "\\langle";
  if (canon == "rangle") return "\\rangle";
  if (canon == "lfloor") return "\\lfloor";
  if (canon == "rfloor") return "\\rfloor";
  if (canon == "lceil") return "\\lceil";
  if (canon == "rceil") return "\\rceil";
  return ".";
}

std::string matrix_env_for_fences(const std::string& open_c, const std::string& close_c) {
  if (open_c == "(" && close_c == ")") return "pmatrix";
  if (open_c == "[" && close_c == "]") return "bmatrix";
  if (open_c == "{" && close_c == "}") return "Bmatrix";
  if (open_c == "|" && close_c == "|") return "vmatrix";
  if (open_c == "||" && close_c == "||") return "Vmatrix";
  return "";
}

// ---------------------------------------------------------------------------
// Conversion context & recursive node translator
// ---------------------------------------------------------------------------

struct StyleCtx {
  std::string mathvariant;
  std::string mathcolor;
  int depth = 0;
};

constexpr int kMaxConvertDepth = 256;

std::string join_spaced(const std::vector<std::string>& parts) {
  std::string out;
  for (const auto& p : parts) {
    if (p.empty()) continue;
    if (!out.empty()) {
      const char last = out.back();
      const char first = p.front();
      const bool needs_space =
          (std::isalpha(static_cast<unsigned char>(last)) &&
           std::isalpha(static_cast<unsigned char>(first))) ||
          (last != '{' && last != '(' && last != '[' && last != '^' && last != '_' &&
           last != ' ' && first != '}' && first != ')' && first != ']' &&
           first != '^' && first != '_' && first != '\'');
      if (needs_space) out.push_back(' ');
    }
    out.append(p);
  }
  return out;
}

class Converter {
 public:
  std::string convert(const XmlNode* node, StyleCtx ctx) {
    if (!node || ctx.depth > kMaxConvertDepth) return "";
    ctx.depth++;

    const std::string& tag = node->tag;
    if (tag == "math" || tag == "mrow" || tag == "mpadded" || tag == "maction" || tag == "merror") {
      if (tag == "maction" && !node->children.empty()) {
        return convert(node->children[0].get(), ctx);
      }
      return convert_row(node->children, ctx);
    }
    if (tag == "mstyle") {
      StyleCtx child_ctx = ctx;
      if (const auto* mv = node->attr("mathvariant")) child_ctx.mathvariant = *mv;
      if (const auto* mc = node->attr("mathcolor")) child_ctx.mathcolor = *mc;
      std::string inner = convert_row(node->children, child_ctx);
      if (const auto* mc = node->attr("mathcolor"); mc && !mc->empty() && mc != &ctx.mathcolor) {
        return "\\textcolor{" + *mc + "}{" + inner + "}";
      }
      return inner;
    }
    if (tag == "semantics") {
      return convert_semantics(node, ctx);
    }
    if (tag == "annotation" || tag == "annotation-xml") {
      return "";
    }
    if (tag == "mi") return convert_mi(node, ctx);
    if (tag == "mn") return convert_mn(node, ctx);
    if (tag == "mo") return convert_mo(node, ctx);
    if (tag == "mtext" || tag == "ms") return convert_mtext(node, ctx);
    if (tag == "mspace") return convert_mspace(node);
    if (tag == "mfrac") return convert_mfrac(node, ctx);
    if (tag == "msqrt") return convert_msqrt(node, ctx);
    if (tag == "mroot") return convert_mroot(node, ctx);
    if (tag == "msup") return convert_msup(node, ctx);
    if (tag == "msub") return convert_msub(node, ctx);
    if (tag == "msubsup") return convert_msubsup(node, ctx);
    if (tag == "munder") return convert_munder(node, ctx);
    if (tag == "mover") return convert_mover(node, ctx);
    if (tag == "munderover") return convert_munderover(node, ctx);
    if (tag == "mfenced") return convert_mfenced(node, ctx);
    if (tag == "mtable") return convert_mtable(node, ctx, "", "");
    if (tag == "mtr" || tag == "mlabeledtr") return convert_mtr(node, ctx);
    if (tag == "mtd") return convert_row(node->children, ctx);
    if (tag == "menclose") return convert_menclose(node, ctx);
    if (tag == "mmultiscripts") return convert_mmultiscripts(node, ctx);
    if (tag == "mphantom") return "\\phantom{" + convert_row(node->children, ctx) + "}";
    if (tag == "none" || tag == "mprescripts") return "";

    // Unknown container tag: gracefully descend into children or emit trimmed text.
    if (!node->children.empty()) {
      return convert_row(node->children, ctx);
    }
    return convert_token_string(trim_ws(node->text), false);
  }

  // Extract explicit TeX annotation if present inside <semantics> (iterative, immune to deep nesting).
  bool extract_tex_annotation(const XmlNode* root_node, std::string& out_latex) {
    if (!root_node) return false;
    std::vector<const XmlNode*> work;
    work.push_back(root_node);
    while (!work.empty()) {
      const XmlNode* node = work.back();
      work.pop_back();
      for (auto it = node->children.rbegin(); it != node->children.rend(); ++it) {
        const XmlNode* ch = it->get();
        if (!ch) continue;
        if (ch->tag == "annotation") {
          const std::string enc = to_lower_ascii(ch->attr_or("encoding"));
          if (enc == "application/x-tex" || enc == "tex" || enc == "latex" ||
              enc == "text/x-latex" || enc == "application/x-latex") {
            const std::string txt = trim_ws(ch->text);
            if (!txt.empty()) {
              out_latex = txt;
              return true;
            }
          }
        } else if (ch->tag == "semantics" || ch->tag == "mrow") {
          work.push_back(ch);
        }
      }
    }
    return false;
  }

 private:
  std::string convert_semantics(const XmlNode* node, StyleCtx ctx) {
    std::string annot;
    if (extract_tex_annotation(node, annot)) {
      return annot;
    }
    for (const auto& ch : node->children) {
      if (ch->tag != "annotation" && ch->tag != "annotation-xml") {
        return convert(ch.get(), ctx);
      }
    }
    return "";
  }

  std::string convert_mi(const XmlNode* node, const StyleCtx& ctx) {
    const std::string raw = collapse_ws(node->text);
    if (raw.empty()) return "";
    const auto cps = decode_utf8(raw);
    std::string stripped;
    for (char32_t cp : cps) {
      if (!is_invisible_math_op(cp)) append_utf8(stripped, cp);
    }
    if (stripped.empty()) return "";

    const std::string mv = node->attr("mathvariant") ? *node->attr("mathvariant") : ctx.mathvariant;

    // Multi-character ASCII identifiers (e.g. "sin", "lim", "Re", "dx")
    const bool all_ascii_alpha =
        stripped.size() > 1 &&
        std::all_of(stripped.begin(), stripped.end(),
                    [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; });
    if (all_ascii_alpha && mv.empty()) {
      if (is_known_operator_function(stripped)) {
        return "\\" + stripped;
      }
      return "\\mathrm{" + stripped + "}";
    }

    std::string converted = convert_token_string(stripped, false);
    if (mv == "normal" && converted.size() == 1 &&
        !std::isalnum(static_cast<unsigned char>(converted[0]))) {
      return converted;  // e.g. <mi mathvariant="normal">/</mi>
    }
    return apply_mathvariant(converted, mv);
  }

  std::string convert_mn(const XmlNode* node, const StyleCtx& ctx) {
    const std::string raw = collapse_ws(node->text);
    if (raw.empty()) return "";
    const std::string mv = node->attr("mathvariant") ? *node->attr("mathvariant") : ctx.mathvariant;
    std::string converted = convert_token_string(raw, false);
    return apply_mathvariant(converted, mv);
  }

  std::string convert_mo(const XmlNode* node, const StyleCtx& ctx) {
    const std::string raw = collapse_ws(node->text);
    if (raw.empty()) return "";
    const std::string converted = convert_token_string(raw, true);
    if (converted.empty()) return "";
    if (const auto* mv = node->attr("mathvariant"); mv && !mv->empty() && *mv != "normal") {
      return apply_mathvariant(converted, *mv);
    }
    return converted;
  }

  std::string convert_mtext(const XmlNode* node, const StyleCtx& ctx) {
    std::string raw = node->text;
    if (raw.empty()) return "";
    // Preserve intentional leading/trailing space in <mtext> (e.g. "<mtext>if </mtext><mi>x</mi>")
    // while collapsing multi-line indentation whitespace cleanly.
    const bool had_leading_space =
        raw.front() == ' ' || (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xC2 &&
                               static_cast<uint8_t>(raw[1]) == 0xA0);
    const bool had_trailing_space =
        raw.back() == ' ' ||
        (raw.size() >= 2 && static_cast<uint8_t>(raw[raw.size() - 2]) == 0xC2 &&
         static_cast<uint8_t>(raw[raw.size() - 1]) == 0xA0);
    std::string clean = collapse_ws(raw);
    if (clean.empty()) {
      // Pure whitespace <mtext> </mtext> -> small math space
      return "\\ ";
    }
    if (had_leading_space) clean.insert(clean.begin(), ' ');
    if (had_trailing_space) clean.push_back(' ');
    // Split around invisible operators or centered dot if present.
    const auto cps = decode_utf8(clean);
    std::vector<std::string> segments;
    std::string cur;
    auto flush_text = [&]() {
      if (!cur.empty()) {
        const std::string esc = escape_text_mode(cur);
        if (!esc.empty()) {
          const std::string mv =
              node->attr("mathvariant") ? *node->attr("mathvariant") : ctx.mathvariant;
          if (mv == "bold") segments.push_back("\\textbf{" + esc + "}");
          else if (mv == "italic") segments.push_back("\\textit{" + esc + "}");
          else segments.push_back("\\text{" + esc + "}");
        }
        cur.clear();
      }
    };
    for (char32_t cp : cps) {
      if (is_invisible_math_op(cp)) {
        flush_text();
        continue;
      }
      if (cp == 0x22C5 || cp == 0x00B7) {
        flush_text();
        segments.push_back("\\cdot");
        continue;
      }
      append_utf8(cur, cp);
    }
    flush_text();

    std::string out;
    for (const auto& s : segments) out.append(s);
    return out;
  }

  std::string convert_mspace(const XmlNode* node) {
    const std::string w = to_lower_ascii(trim_ws(node->attr_or("width")));
    if (w.empty() || w == "0" || w == "0em" || w == "0px") return "";
    if (w == "veryverythinmathspace" || w == "verythinmathspace" || w == "thinmathspace") return "\\,";
    if (w == "mediummathspace") return "\\:";
    if (w == "thickmathspace") return "\\;";
    if (w == "verythickmathspace" || w == "veryverythickmathspace") return "\\quad";
    if (w.find("2em") != std::string::npos) return "\\qquad";
    if (w.find("1em") != std::string::npos) return "\\quad";
    return "\\,";
  }

  std::string convert_mfrac(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 2) {
      return convert_row(node->children, ctx);
    }
    const std::string num = convert(node->children[0].get(), ctx);
    const std::string den = convert(node->children[1].get(), ctx);
    const std::string lt = to_lower_ascii(trim_ws(node->attr_or("linethickness")));
    if (lt == "0" || lt == "0px" || lt == "0pt" || lt == "0em") {
      return "\\genfrac{}{}{0pt}{}{" + num + "}{" + den + "}";
    }
    return "\\frac{" + num + "}{" + den + "}";
  }

  std::string convert_msqrt(const XmlNode* node, StyleCtx ctx) {
    return "\\sqrt{" + convert_row(node->children, ctx) + "}";
  }

  std::string convert_mroot(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 2) return convert_msqrt(node, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string index = convert(node->children[1].get(), ctx);
    return "\\sqrt[" + index + "]{" + base + "}";
  }

  static std::string wrap_script_base(const std::string& base) {
    if (base.empty()) return "{}";
    if (base.size() == 1 || (base[0] == '\\' && base.find(' ') == std::string::npos &&
                              base.find('^') == std::string::npos &&
                              base.find('_') == std::string::npos)) {
      return base;
    }
    if (base.find('^') != std::string::npos || base.find('_') != std::string::npos) {
      return "{" + base + "}";
    }
    return base;
  }

  std::string convert_msup(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 2) return convert_row(node->children, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string sup = convert(node->children[1].get(), ctx);
    if (sup == "'" || sup == "''" || sup == "'''") {
      return base + sup;
    }
    return wrap_script_base(base) + "^{" + sup + "}";
  }

  std::string convert_msub(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 2) return convert_row(node->children, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string sub = convert(node->children[1].get(), ctx);
    return wrap_script_base(base) + "_{" + sub + "}";
  }

  std::string convert_msubsup(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 3) return convert_row(node->children, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string sub = convert(node->children[1].get(), ctx);
    const std::string sup = convert(node->children[2].get(), ctx);
    return wrap_script_base(base) + "_{" + sub + "}^{" + sup + "}";
  }

  static bool is_limits_operator(const std::string& base) {
    return base == "\\sum" || base == "\\prod" || base == "\\coprod" ||
           base == "\\int" || base == "\\iint" || base == "\\iiint" || base == "\\oint" ||
           base == "\\lim" || base == "\\limsup" || base == "\\liminf" ||
           base == "\\max" || base == "\\min" || base == "\\sup" || base == "\\inf" ||
           base == "\\bigcap" || base == "\\bigcup" || base == "\\bigoplus" ||
           base == "\\bigotimes" || base == "\\bigwedge" || base == "\\bigvee";
  }

  std::string convert_munder(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 2) return convert_row(node->children, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string under_raw = trim_ws(node->children[1]->text);
    const std::string under = convert(node->children[1].get(), ctx);
    if (under_raw == "\xE2\x8F\x9F" || under_raw == "\xEF\xB8\xB8") {  // ⏟
      return "\\underbrace{" + base + "}";
    }
    if (under_raw == "_" || under_raw == "\xC2\xAF" || under_raw == "\xE2\x80\xBE" ||
        under_raw == "\xCC\xB2") {
      return "\\underline{" + base + "}";
    }
    if (is_limits_operator(base)) {
      return base + "_{" + under + "}";
    }
    return "\\underset{" + under + "}{" + base + "}";
  }

  std::string convert_mover(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 2) return convert_row(node->children, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string over_raw = trim_ws(node->children[1]->text);
    const std::string over = convert(node->children[1].get(), ctx);
    if (over_raw == "^" || over_raw == "\xCB\x86" || over_raw == "\xCC\x82") {
      return base.size() > 1 ? "\\widehat{" + base + "}" : "\\hat{" + base + "}";
    }
    if (over_raw == "~" || over_raw == "\xCB\x9C" || over_raw == "\xCC\x83") {
      return base.size() > 1 ? "\\widetilde{" + base + "}" : "\\tilde{" + base + "}";
    }
    if (over_raw == "\xC2\xAF" || over_raw == "\xE2\x80\xBE" || over_raw == "\xCC\x84" ||
        over_raw == "-" || over_raw == "\xE2\x88\x92") {
      return base.size() > 1 ? "\\overline{" + base + "}" : "\\bar{" + base + "}";
    }
    if (over_raw == "\xE2\x86\x92" || over == "\\rightarrow") {
      return base.size() > 1 ? "\\overrightarrow{" + base + "}" : "\\vec{" + base + "}";
    }
    if (over_raw == "\xE2\x86\x90" || over == "\\leftarrow") {
      return "\\overleftarrow{" + base + "}";
    }
    if (over_raw == "." || over_raw == "\xCB\x99" || over_raw == "\xCC\x87") {
      return "\\dot{" + base + "}";
    }
    if (over_raw == ".." || over_raw == "\xC2\xA8" || over_raw == "\xCC\x88") {
      return "\\ddot{" + base + "}";
    }
    if (over_raw == "\xE2\x8F\x9E" || over_raw == "\xEF\xB8\xB7") {  // ⏞
      return "\\overbrace{" + base + "}";
    }
    if (is_limits_operator(base)) {
      return base + "^{" + over + "}";
    }
    return "\\overset{" + over + "}{" + base + "}";
  }

  std::string convert_munderover(const XmlNode* node, StyleCtx ctx) {
    if (node->children.size() < 3) return convert_row(node->children, ctx);
    const std::string base = convert(node->children[0].get(), ctx);
    const std::string under = convert(node->children[1].get(), ctx);
    const std::string over = convert(node->children[2].get(), ctx);
    if (is_limits_operator(base)) {
      return base + "_{" + under + "}^{" + over + "}";
    }
    // Check for \underbrace{...}_{...} or \overbrace{...}^{...}
    const std::string under_raw = trim_ws(node->children[1]->text);
    const std::string over_raw = trim_ws(node->children[2]->text);
    if (under_raw == "\xE2\x8F\x9F") {
      return "\\underbrace{" + base + "}_{" + over + "}";
    }
    if (over_raw == "\xE2\x8F\x9E") {
      return "\\overbrace{" + base + "}^{" + under + "}";
    }
    return "\\overset{" + over + "}{\\underset{" + under + "}{" + base + "}}";
  }

  std::string convert_mfenced(const XmlNode* node, StyleCtx ctx) {
    const std::string open_raw = node->attr("open") ? *node->attr("open") : "(";
    const std::string close_raw = node->attr("close") ? *node->attr("close") : ")";
    const std::string open_c = canonical_fence_token(open_raw);
    const std::string close_c = canonical_fence_token(close_raw);

    // Special case: single <mtable> inside matching matrix fences -> pmatrix/bmatrix/etc.
    if (node->children.size() == 1 && node->children[0]->tag == "mtable") {
      if (!open_c.empty() && !close_c.empty()) {
        return convert_mtable(node->children[0].get(), ctx, open_c, close_c);
      }
      if (open_c == "{" && trim_ws(close_raw).empty()) {
        return convert_mtable(node->children[0].get(), ctx, "{", "");
      }
    }

    const std::string sep_attr = node->attr("separators") ? *node->attr("separators") : ",";
    std::vector<std::string> seps;
    for (char32_t cp : decode_utf8(sep_attr)) {
      if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r') continue;
      std::string s;
      append_utf8(s, cp);
      seps.push_back(std::move(s));
    }

    std::vector<std::string> items;
    for (size_t i = 0; i < node->children.size(); ++i) {
      if (i > 0 && !seps.empty()) {
        const std::string& sp = seps[std::min(i - 1, seps.size() - 1)];
        items.push_back(convert_token_string(sp, true));
      }
      items.push_back(convert(node->children[i].get(), ctx));
    }
    const std::string body = join_spaced(items);
    const std::string ld = open_c.empty() ? (trim_ws(open_raw).empty() ? "." : open_raw)
                                          : fence_to_latex_delim(open_c);
    const std::string rd = close_c.empty() ? (trim_ws(close_raw).empty() ? "." : close_raw)
                                           : fence_to_latex_delim(close_c);
    if (ld == "." && rd == ".") return body;
    return "\\left" + ld + body + "\\right" + rd;
  }

  std::string convert_mtr(const XmlNode* node, StyleCtx ctx) {
    std::vector<std::string> cells;
    const size_t start = (node->tag == "mlabeledtr" && node->children.size() > 1) ? 1 : 0;
    for (size_t i = start; i < node->children.size(); ++i) {
      cells.push_back(convert(node->children[i].get(), ctx));
    }
    std::string row;
    for (size_t i = 0; i < cells.size(); ++i) {
      if (i > 0) row.append(" & ");
      row.append(cells[i]);
    }
    return row;
  }

  std::string convert_mtable(const XmlNode* node,
                             StyleCtx ctx,
                             const std::string& open_c,
                             const std::string& close_c) {
    std::vector<std::string> rows;
    size_t max_cols = 0;
    for (const auto& ch : node->children) {
      if (ch->tag == "mtr" || ch->tag == "mlabeledtr") {
        const size_t cols =
            (ch->tag == "mlabeledtr" && ch->children.size() > 1)
                ? ch->children.size() - 1
                : ch->children.size();
        max_cols = std::max(max_cols, cols);
        rows.push_back(convert_mtr(ch.get(), ctx));
      }
    }
    std::string body;
    for (size_t r = 0; r < rows.size(); ++r) {
      if (r > 0) body.append(" \\\\ ");
      body.append(rows[r]);
    }

    // 1. Piecewise cases: left '{' and no right fence
    if (open_c == "{" && close_c.empty()) {
      return "\\begin{cases} " + body + " \\end{cases}";
    }

    // 2. Standard matrix environment: pmatrix / bmatrix / Bmatrix / vmatrix / Vmatrix
    const std::string mat_env = matrix_env_for_fences(open_c, close_c);
    if (!mat_env.empty()) {
      return "\\begin{" + mat_env + "} " + body + " \\end{" + mat_env + "}";
    }

    // 3. Explicit column alignment -> array
    const std::string col_align = trim_ws(node->attr_or("columnalign"));
    if (!col_align.empty() && max_cols > 0) {
      std::istringstream iss(col_align);
      std::string tok;
      std::string spec;
      while (iss >> tok) {
        const std::string lt = to_lower_ascii(tok);
        if (lt == "left") spec.push_back('l');
        else if (lt == "right") spec.push_back('r');
        else spec.push_back('c');
      }
      while (spec.size() < max_cols) spec.push_back(spec.empty() ? 'c' : spec.back());
      const std::string arr = "\\begin{array}{" + spec + "} " + body + " \\end{array}";
      if (!open_c.empty() || !close_c.empty()) {
        return "\\left" + fence_to_latex_delim(open_c) + arr +
               "\\right" + fence_to_latex_delim(close_c);
      }
      return arr;
    }

    // 4. Bare table -> aligned (or matrix if wrapped in asymmetric fences)
    if (!open_c.empty() || !close_c.empty()) {
      return "\\left" + fence_to_latex_delim(open_c) +
             "\\begin{matrix} " + body + " \\end{matrix}" +
             "\\right" + fence_to_latex_delim(close_c);
    }
    return "\\begin{aligned} " + body + " \\end{aligned}";
  }

  std::string convert_menclose(const XmlNode* node, StyleCtx ctx) {
    const std::string body = convert_row(node->children, ctx);
    const std::string notation = to_lower_ascii(node->attr_or("notation", "longdiv"));
    if (notation.find("box") != std::string::npos || notation.find("circle") != std::string::npos) {
      return "\\boxed{" + body + "}";
    }
    if (notation.find("updiagonalstrike") != std::string::npos &&
        notation.find("downdiagonalstrike") != std::string::npos) {
      return "\\xcancel{" + body + "}";
    }
    if (notation.find("downdiagonalstrike") != std::string::npos) {
      return "\\bcancel{" + body + "}";
    }
    if (notation.find("updiagonalstrike") != std::string::npos ||
        notation.find("horizontalstrike") != std::string::npos) {
      return "\\cancel{" + body + "}";
    }
    if (notation.find("radical") != std::string::npos) {
      return "\\sqrt{" + body + "}";
    }
    if (notation.find("top") != std::string::npos) {
      return "\\overline{" + body + "}";
    }
    if (notation.find("bottom") != std::string::npos) {
      return "\\underline{" + body + "}";
    }
    return body;
  }

  std::string convert_mmultiscripts(const XmlNode* node, StyleCtx ctx) {
    if (node->children.empty()) return "";
    const std::string base = convert(node->children[0].get(), ctx);

    std::vector<const XmlNode*> post;
    std::vector<const XmlNode*> pre;
    bool in_pre = false;
    for (size_t i = 1; i < node->children.size(); ++i) {
      const XmlNode* ch = node->children[i].get();
      if (ch->tag == "mprescripts") {
        in_pre = true;
        continue;
      }
      if (in_pre) pre.push_back(ch);
      else post.push_back(ch);
    }

    auto format_pairs = [&](const std::vector<const XmlNode*>& list, bool is_pre) {
      std::string out;
      for (size_t i = 0; i < list.size(); i += 2) {
        const XmlNode* sub_n = list[i];
        const XmlNode* sup_n = (i + 1 < list.size()) ? list[i + 1] : nullptr;
        const std::string sub = (sub_n && sub_n->tag != "none") ? convert(sub_n, ctx) : "";
        const std::string sup = (sup_n && sup_n->tag != "none") ? convert(sup_n, ctx) : "";
        if (sub.empty() && sup.empty()) continue;
        if (is_pre) out.append("{}");
        if (!sub.empty()) out.append("_{" + sub + "}");
        if (!sup.empty()) out.append("^{" + sup + "}");
      }
      return out;
    };

    const std::string pre_str = format_pairs(pre, true);
    const std::string post_str = format_pairs(post, false);
    return pre_str + base + post_str;
  }

  // Pair matching <mo> fences across a sibling list (following asnunes FenceNormalizer rules:
  // matched (), [], {}, ⟨⟩, ⌊⌋, ⌈⌉, mixed (], toggled || / | pairs, and { + <mtable> cases).
  std::string convert_row(const std::vector<std::unique_ptr<XmlNode>>& children, StyleCtx ctx) {
    if (children.empty()) return "";

    // Special case: <mo>{</mo><mtable>...</mtable> -> \begin{cases}
    if (children.size() == 2 && children[0]->tag == "mo" && children[1]->tag == "mtable") {
      const std::string oc = canonical_fence_token(children[0]->text);
      if (oc == "{") {
        return convert_mtable(children[1].get(), ctx, "{", "");
      }
    }

    // Identify paired fences using an iterative stack (handles asymmetric & symmetric | / ||).
    const size_t n = children.size();
    std::vector<int> match(n, -1);
    struct StackEntry {
      size_t idx;
      std::string canon;
      FenceRole role;
    };
    std::vector<StackEntry> fstack;

    for (size_t i = 0; i < n; ++i) {
      if (children[i]->tag != "mo") continue;
      // Respect explicit fence="false"
      if (children[i]->attr_or("fence") == "false") continue;
      const std::string canon = canonical_fence_token(children[i]->text);
      const FenceRole role = fence_role(canon);
      if (role == FenceRole::kNone) continue;

      if (role == FenceRole::kOpen) {
        fstack.push_back({i, canon, role});
      } else if (role == FenceRole::kClose) {
        // Pair with the top asymmetric opener (allowing mixed intervals like (a, b]).
        if (!fstack.empty() && fstack.back().role == FenceRole::kOpen) {
          const size_t open_idx = fstack.back().idx;
          fstack.pop_back();
          match[open_idx] = static_cast<int>(i);
          match[i] = static_cast<int>(open_idx);
        }
      } else if (role == FenceRole::kSymmetric) {
        // Symmetric bar only closes a matching same-glyph bar on top of stack.
        if (!fstack.empty() && fstack.back().role == FenceRole::kSymmetric &&
            fstack.back().canon == canon) {
          const size_t open_idx = fstack.back().idx;
          fstack.pop_back();
          match[open_idx] = static_cast<int>(i);
          match[i] = static_cast<int>(open_idx);
        } else {
          fstack.push_back({i, canon, role});
        }
      }
    }

    return emit_range(children, match, 0, n, ctx);
  }

  std::string emit_range(const std::vector<std::unique_ptr<XmlNode>>& children,
                         const std::vector<int>& match,
                         size_t start,
                         size_t end,
                         StyleCtx ctx) {
    std::vector<std::string> parts;
    size_t i = start;
    while (i < end) {
      if (match[i] > static_cast<int>(i) && static_cast<size_t>(match[i]) < end) {
        const size_t close_idx = static_cast<size_t>(match[i]);
        const std::string open_c = canonical_fence_token(children[i]->text);
        const std::string close_c = canonical_fence_token(children[close_idx]->text);

        // Single <mtable> inside matching fences -> pmatrix/bmatrix/vmatrix/etc.
        if (close_idx == i + 2 && children[i + 1]->tag == "mtable") {
          parts.push_back(convert_mtable(children[i + 1].get(), ctx, open_c, close_c));
        } else {
          const std::string inner = emit_range(children, match, i + 1, close_idx, ctx);
          parts.push_back("\\left" + fence_to_latex_delim(open_c) + inner +
                          "\\right" + fence_to_latex_delim(close_c));
        }
        i = close_idx + 1;
        continue;
      }

      // Check for inline cases: unmatched '{' immediately followed by <mtable>
      if (children[i]->tag == "mo" && canonical_fence_token(children[i]->text) == "{" &&
          i + 1 < end && children[i + 1]->tag == "mtable") {
        parts.push_back(convert_mtable(children[i + 1].get(), ctx, "{", ""));
        i += 2;
        continue;
      }

      parts.push_back(convert(children[i].get(), ctx));
      i += 1;
    }
    return join_spaced(parts);
  }
};

// Heuristic check for <math alttext="...">: accept when it looks like TeX math
// rather than prose screen-reader descriptions ("x squared plus y squared").
bool looks_like_tex_alttext(const std::string& alt) {
  if (alt.empty()) return false;
  if (alt.find('\\') != std::string::npos || alt.find('^') != std::string::npos ||
      alt.find('_') != std::string::npos || alt.find('{') != std::string::npos ||
      alt.find('$') != std::string::npos) {
    return true;
  }
  return false;
}

}  // namespace

std::string unicode_to_latex_symbol(char32_t cp) {
  const auto& prio = priority_unicode_map();
  if (auto it = prio.find(cp); it != prio.end()) {
    return it->second;
  }
  const auto& fb = fallback_microtex_unicode_map();
  if (auto it = fb.find(cp); it != fb.end()) {
    return it->second;
  }
  return "";
}

MathMlResult mathml_to_latex(std::string_view mathml_xml) {
  MathMlResult res;
  if (mathml_xml.empty()) {
    res.error = "empty mathml input";
    return res;
  }

  auto doc = parse_xml_iterative(mathml_xml);
  XmlNode* math_node = find_math_root(doc.get());
  if (!math_node) {
    res.ok = true;
    res.latex = "";
    return res;
  }

  const std::string disp = to_lower_ascii(trim_ws(math_node->attr_or("display")));
  res.display_mode = (disp == "block");

  // 1. Priority fast path: <semantics><annotation encoding="application/x-tex|TeX|LaTeX">
  Converter conv;
  std::string annot;
  if (conv.extract_tex_annotation(math_node, annot)) {
    res.ok = true;
    res.latex = std::move(annot);
    res.from_annotation = true;
    return res;
  }

  // 2. Secondary fast path: <math alttext="..."> if it contains explicit TeX syntax
  //    and the math tree has no richer structure (or matches standard LaTeXML/Pandoc alttext).
  const std::string alt = trim_ws(math_node->attr_or("alttext"));
  if (looks_like_tex_alttext(alt) && math_node->children.empty()) {
    res.ok = true;
    res.latex = alt;
    res.from_annotation = true;
    return res;
  }

  // 3. Flatten trivial nested <mrow> chains iteratively, then convert full Presentation MathML tree.
  flatten_trivial_mrows(math_node);
  StyleCtx ctx;
  res.latex = trim_ws(conv.convert(math_node, ctx));
  res.ok = true;
  return res;
}

}  // namespace litex
