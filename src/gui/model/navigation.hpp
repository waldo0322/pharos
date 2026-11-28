// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "gui/model/screen_id.hpp"

namespace sim::gui {

enum class DestinationKind { SCREEN, FIELD, SECTION, PRESET, MESSAGE };

struct Destination {
  ScreenId screen;
  DestinationKind kind = DestinationKind::SCREEN;
  std::string path;       // Concrete editor path, section name or preset name.
  std::string detail;     // Original diagnostic, including the source when there is no editor.
  std::string subfield;   // Address inside a structured field.
  std::int64_t time_us = -1;
  std::int64_t target_id = -1;
  unsigned widget = 0;    // Exact input to recover after a rejected text commit.
};

struct Navigation {
  Destination to;
  bool pending = true;
  bool seen = false;      // Submitted this frame, including outside the clip rectangle.
};

struct TypedEdit {
  Destination owner;
  std::function<void()> apply;    // Empty when the text cannot be parsed.
};

}  // namespace sim::gui
