cmake_minimum_required(VERSION 3.20)
project(litex VERSION 0.1.0 LANGUAGES CXX)

option(LITEX_BUILD_TESTS "Build litex unit and regression tests" ON)

set(LITEX_CORE_SRCS
  lib/atom/atom.cpp
  lib/atom/atom_accent.cpp
  lib/atom/atom_basic.cpp
  lib/atom/atom_box.cpp
  lib/atom/atom_char.cpp
  lib/atom/atom_delim.cpp
  lib/atom/atom_fence.cpp
  lib/atom/atom_font.cpp
  lib/atom/atom_frac.cpp
  lib/atom/atom_matrix.cpp
  lib/atom/atom_misc.cpp
  lib/atom/atom_operator.cpp
  lib/atom/atom_root.cpp
  lib/atom/atom_row.cpp
  lib/atom/atom_scripts.cpp
  lib/atom/atom_sideset.cpp
  lib/atom/atom_space.cpp
  lib/atom/atom_stack.cpp
  lib/atom/atom_text.cpp
  lib/atom/atom_vrow.cpp
  lib/atom/atom_zstack.cpp
  lib/atom/colors_def.cpp
  lib/box/box.cpp
  lib/box/box_factory.cpp
  lib/box/box_group.cpp
  lib/box/box_single.cpp
  lib/core/debug_config.cpp
  lib/core/formula.cpp
  lib/core/formula_def.cpp
  lib/core/glue.cpp
  lib/core/localized_num.cpp
  lib/core/parser.cpp
  lib/core/split.cpp
  lib/env/env.cpp
  lib/env/units.cpp
  lib/graphic/font_style.cpp
  lib/graphic/graphic.cpp
  lib/graphic/graphic_basic.cpp
  lib/macro/macro.cpp
  lib/macro/macro_accent.cpp
  lib/macro/macro_colors.cpp
  lib/macro/macro_def.cpp
  lib/macro/macro_delims.cpp
  lib/macro/macro_fonts.cpp
  lib/macro/macro_frac.cpp
  lib/macro/macro_misc.cpp
  lib/macro/macro_scripts.cpp
  lib/macro/macro_space.cpp
  lib/macro/macro_styles.cpp
  lib/otf/clm.cpp
  lib/otf/glyph.cpp
  lib/otf/otf.cpp
  lib/otf/path.cpp
  lib/render/builder.cpp
  lib/render/render.cpp
  lib/unimath/font_src.cpp
  lib/unimath/math_type.cpp
  lib/unimath/uni_char.cpp
  lib/unimath/uni_font.cpp
  lib/unimath/uni_symbol.cpp
  lib/utils/string_utils.cpp
  lib/utils/utf.cpp
  lib/utils/utils.cpp
  lib/microtex.cpp
)

set(LITEX_PUBLIC_SRCS
  src/litex_engine.cpp
  src/mathml_to_latex.cpp
)

add_library(litex STATIC
  ${LITEX_CORE_SRCS}
  ${LITEX_PUBLIC_SRCS}
)

target_compile_features(litex PUBLIC cxx_std_17)
set_target_properties(litex PROPERTIES
  CXX_STANDARD 17
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
)

target_include_directories(litex
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/lib
)

target_compile_definitions(litex
  PRIVATE
    MICROTEX_STATIC
    GLYPH_RENDER_TYPE=1
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
  target_compile_options(litex PRIVATE /utf-8)
  # Suppress third-party warnings inside legacy upstream MicroTeX files, keep /W3 on litex's own sources.
  set_source_files_properties(${LITEX_CORE_SRCS} PROPERTIES COMPILE_OPTIONS "/w")
  set_source_files_properties(${LITEX_PUBLIC_SRCS} PROPERTIES COMPILE_OPTIONS "/W3")
else()
  target_compile_options(litex PRIVATE -fexceptions)
  set_source_files_properties(${LITEX_CORE_SRCS} PROPERTIES COMPILE_OPTIONS "-w")
  set_source_files_properties(${LITEX_PUBLIC_SRCS} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
endif()

if(LITEX_BUILD_TESTS AND CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
  enable_testing()
  add_executable(litex_tests tests/litex_tests.cpp)
  target_link_libraries(litex_tests PRIVATE litex)
  target_compile_definitions(litex_tests PRIVATE
    LITEX_FONTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fonts"
  )
  if(MSVC)
    target_compile_options(litex_tests PRIVATE /utf-8 /W3)
  endif()
  add_test(NAME litex_tests COMMAND litex_tests)
endif()
