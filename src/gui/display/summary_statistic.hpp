// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <string_view>

#include "gui/model/strings.hpp"

namespace sim::gui::display {

inline std::string summary_statistic(std::string_view metric, std::string_view form,
                                     std::string_view label, std::string_view percentile = {}) {
  if (metric == "U_NOM_END_FRAC") return "At end";
  if (form == "MEAN" && metric.starts_with("OCC_") && metric.ends_with("_FRAC")) return "Share";
  if (form == "MEAN") return "Mean";
  if (form == "COUNT") return "Count";
  if (form == "RATIO") {
    if (metric.ends_with("_FRAC")) return "Share";
    if (metric.find("_MEAN") != metric.npos || label.starts_with("Mean ")) return "Mean";
    return "Ratio of totals";
  }
  if (form == "QUANT") {
    if (metric.starts_with("LATENESS_Q"))
      return percentile.empty() ? "Configured percentile unavailable" : std::string(percentile);
    const auto index = metric.rfind("_Q");
    if (index != metric.npos) {
      const auto suffix = metric.substr(index + 2);
      const auto level = suffix.substr(0, suffix.find('_'));
      if (!level.empty() && level.find_first_not_of("0123456789") == level.npos)
        return "P" + std::string(level);
    }
    return metric.find("_MAX") == metric.npos ? "Quantile" : "Maximum";
  }
  const auto value = variant_text(form);
  return value.recognized ? value.name : "Other statistic";
}

}  // namespace sim::gui::display
