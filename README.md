# litex

Lightweight, zero-dependency **C++17** LaTeX & Presentation MathML mathematical layout engine that outputs exact floating-point metrics and a flat vector `DisplayList` (aligned with `litehtml`'s embedded library design).

Forked from [`NanoMichael/MicroTeX`](https://github.com/NanoMichael/MicroTeX) (`openmath` branch, MIT License).

## Key Features

- **Zero external runtime dependencies**: Pure C++17 static library (`CMake` `FetchContent` / `add_subdirectory` ready), no Qt/GTK/Cairo/GDI+/tinyxml2/Boost.
- **Data-driven `DisplayList` output**: Internalizes all 2D affine transforms (`translate`/`scale`/`rotate`) and exposes flat world-space primitives (`kGlyphPath`, `kLine`, `kFillRect`, `kStrokeRect`, `kTextRun`) plus deduplicated cached glyph vector paths (`Engine::get_glyph_path(path_id)`).
- **In-memory OpenType `MATH` `.clm2` path fonts**: Zero disk I/O and zero system font dependencies (`fonts/xits/XITSMath-Regular.clm2`, `fonts/lm-math/latinmodern-math.clm2`, `fonts/firamath/FiraMath-Regular.clm2`).
- **Built-in Presentation MathML → LaTeX transpiler**: Zero-dependency iterative XML parser + Presentation MathML converter (`<semantics>` TeX annotation fast path, fence pairing, matrices/`cases`, `<mmultiscripts>`, `mathvariant`, backed by the built-in 2,900+ Unicode math symbol table).
- **Exact floating-point baseline metrics**: Exposes float `width`, `height`, `ascent`, and `depth` for pixel-accurate inline baseline alignment (e.g., `litehtml::render_item::get_last_baseline()`).
- **Hardened for untrusted / LLM inputs**: Thread-safe internal mutex, scoped `\newcommand` isolation, and exception/bounds hardening against malformed LaTeX.

## Quick Build & Test

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## License

MIT License (preserving original `NanoMichael/MicroTeX` MIT copyright). Curated `.clm2` fonts under `fonts/` carry their respective open font licenses (`OFL.txt` / GUST / `README.md`).
