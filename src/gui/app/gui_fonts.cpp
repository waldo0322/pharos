// SPDX-License-Identifier: MIT
#include "gui/app/gui_fonts.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <utility>

#include "imgui.h"
#include "imgui_internal.h"  // ImFontLoader: per-source cmap lookup

namespace sim::gui {

FontBlob load_font_resource(int resource_id) {
  FontBlob blob;
  HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(resource_id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
  if (res == nullptr) return blob;
  HGLOBAL mem = LoadResource(nullptr, res);
  if (mem == nullptr) return blob;
  blob.data = LockResource(mem);
  blob.size = static_cast<int>(SizeofResource(nullptr, res));
  if (blob.data == nullptr) blob.size = 0;
  return blob;
}

ImFont* build_screen_font(const FontBlob& base, const FontBlob& hangul) {
  if (base.data == nullptr || hangul.data == nullptr) return nullptr;
  ImFontAtlas* atlas = ImGui::GetIO().Fonts;
  const float size_px = static_cast<float>(kBaseFontPx);  // reference size; the drawn size is
                                                          // style.FontSizeBase x FontScaleMain x FontScaleDpi
  // U-1 (CH13): the pinned Dear ImGui 1.93.1 WIP (docking) has the dynamic atlas
  // (IMGUI_HAS_TEXTURES); with a renderer that sets ImGuiBackendFlags_RendererHasTextures, as
  // backends/imgui_impl_dx11.cpp does, glyphs are rasterised on demand and ImFontConfig::GlyphRanges
  // is only read on the legacy path. No glyph ranges are given, so the merge order alone decides
  // which font draws a code point: base font first, Hangul font second.
  ImFontConfig base_cfg;
  base_cfg.FontDataOwnedByAtlas = false;  // resource memory, must not be freed by the atlas
  ImFormatString(base_cfg.Name, IM_ARRAYSIZE(base_cfg.Name), "%s", "NotoSans-Regular");
  ImFont* font = atlas->AddFontFromMemoryTTF(base.data, base.size, size_px, &base_cfg);
  if (font == nullptr) return nullptr;

  ImFontConfig kr_cfg;
  kr_cfg.FontDataOwnedByAtlas = false;
  kr_cfg.MergeMode = true;
  ImFormatString(kr_cfg.Name, IM_ARRAYSIZE(kr_cfg.Name), "%s", "NotoSansKR-Regular");
  // PILOT-GAP: 13.1.5 gives the Hangul font only the Hangul ranges, but the pinned base font
  // (Noto Sans 2.015) has no U+2190-U+2193, U+2248, U+221E, U+2264, U+2265. The Hangul font is
  // merged without an exclusion list so that it supplies those eight code points.
  if (atlas->AddFontFromMemoryTTF(hangul.data, hangul.size, size_px, &kr_cfg) == nullptr) return nullptr;
  return font;
}

std::vector<RangeCoverage> screen_font_coverage(ImFont* font) {
  std::vector<RangeCoverage> out;
  if (font == nullptr || font->OwnerAtlas == nullptr) return out;
  ImFontAtlas* atlas = font->OwnerAtlas;
  auto has = [atlas](ImFontConfig* src, char32_t c) {
    const ImFontLoader* loader = src->FontLoader != nullptr ? src->FontLoader : atlas->FontLoader;
    return loader != nullptr && loader->FontSrcGetGlyphIndexFromCodepoint(atlas, src, static_cast<ImWchar>(c)) != 0;
  };
  for (const GlyphRange& r : kGlyphRanges) {
    RangeCoverage cov;
    cov.range = &r;
    for (char32_t c = r.first; c <= r.last; ++c) {
      if (is_unassigned_in_ranges(c)) continue;
      ++cov.assigned;
      if (font->Sources.Size > 0 && has(font->Sources[0], c)) {
        ++cov.from_base;
      } else if (font->Sources.Size > 1 && has(font->Sources[1], c)) {
        ++cov.from_hangul;
      } else {
        cov.missing.push_back(c);
      }
    }
    out.push_back(std::move(cov));
  }
  return out;
}

}  // namespace sim::gui
