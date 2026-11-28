// SPDX-License-Identifier: MIT
// One validation message as the EVENTS screen shows it in EDIT and READY (CH13 13.2.10, 13.3.4): the six cells of a
// CH10 10.5.3 message (class, rule, source, path, value, text). Header-only, so that the view model carries a span of
// these (ViewModel::validation) without depending on the editor or the screen code.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <string>

namespace sim::gui {

struct ValidationMessage {
  std::string cls;     // "E-CFG" or "W-<category>" (CH10 10.5.2)
  std::string rule;    // rule token, e.g. CFG_RANGE
  std::string source;  // <source> of 10.5.3: "<file>:<line>:<col>", "<unsaved>:<line>:<col>", "registry",
                       // "--set#<q>", "campaign:c<cell>", "target[<name>]#<TargetId>@<t_us>"
  std::string path;    // configuration path (10.1.3) or "-"
  std::string value;   // canonical TOML text of the value (10.1.8) or "-"
  std::string text;    // the sentence of the rule (CH10 10.5.3)
  bool operator==(const ValidationMessage&) const = default;
};

}  // namespace sim::gui
