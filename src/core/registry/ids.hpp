// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/registry/ids.hpp. Format checks of the identifiers and tokens a registry file holds (CH00 0.6.1a,
// 0.11; CH02 2.8.1; CH10 10.2.4). Pure functions without allocation (except short_name), shared by sim_regtool
// and the embedded-registry reader.
// CH02 2.1.3: part of sim_serial with the condition grammar, so that sim_regtool can link them.
#pragma once

#include <string>
#include <string_view>

namespace sim::core::registry {

// ^MDL-<area>-[A-Z0-9]+(-[A-Z0-9]+)*-v(0|[1-9][0-9]*)$ and ^(ALG|INF)-[A-Z0-9]+(-[A-Z0-9]+)*-v(0|[1-9][0-9]*)$
bool is_item_id(std::string_view s) noexcept;
bool is_mdl_id(std::string_view s) noexcept;
bool is_alg_id(std::string_view s) noexcept;
bool is_inf_id(std::string_view s) noexcept;
// ALG-EXT- prefix of extension plug-ins (CH00 0.6.3).
bool is_extension_id(std::string_view s) noexcept;
// The k of "-v<k>" of a valid item ID, or -1.
long long item_version(std::string_view id) noexcept;
// The <area> field of an MDL ID ("" for other IDs).
std::string_view mdl_area(std::string_view id) noexcept;
bool is_area_code(std::string_view s) noexcept;

// Variant and enumeration values: ^[A-Z][A-Z0-9]*(-[A-Z0-9]+)*$
bool is_variant_name(std::string_view s) noexcept;
// Parameter keys: ^[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+$ where a segment may also be the placeholder <class>
// (track_class.<class>.<name>, alg.<s>.<class>.<name>, CH00 0.7, CH02 2.8.1).
bool is_param_key(std::string_view s) noexcept;
// Dotted configuration path without placeholders and with at least one segment (element fields such as "kind").
bool is_config_path(std::string_view s) noexcept;
bool is_prm_id(std::string_view s) noexcept;   // ^PRM-[0-9]{3}$
bool is_adr_id(std::string_view s) noexcept;   // ^ADR-[0-9]{4}$
bool is_eq_id(std::string_view s) noexcept;    // ^EQ-([0-9]{2}|[A-F])-[0-9]{3}$
bool is_tv_id(std::string_view s) noexcept;    // ^TV-<area>-[0-9]{3}$
bool is_tst_id(std::string_view s) noexcept;   // ^TST-<area>-[0-9]{3}$
// One citation string of a registry file (CH00 0.11, CH02 2.8.1): elements joined by "; ", each "<key>" or
// "<key>, <locator>", the key in the bib key form ^[a-z][a-z0-9]*([-.][a-z0-9]+)*$ (<name><year><word>,
// <org>-<name>, and keys with a dot such as cc-by-4.0).
// SPEC-GAP: CH00 0.11 gives no regular expression for bib keys; this one covers every key of C_references.bib.
bool is_citation(std::string_view s) noexcept;
// EXT:<label>, a decision anchor of the README.md that defines an extension entry (CH02 2.8.1): <label> matches
// ^[A-Za-z0-9_-]{1,32}$.
bool is_ext_label(std::string_view s) noexcept;
// The source field of a variant or a parameter: elements joined by "; ", each a citation element or an ADR ID
// (CH02 2.8.1 says "a citation"; CH00 0.7 and APPG G.4.4 put ADR IDs there). In an extension entry (ALG-EXT-) an
// element may also be EXT:<label>, where a built-in entry holds a citation or an ADR ID.
// SPEC-GAP: the two places disagree; both forms are accepted. CH02 2.8.1 names no source form for an entry whose
// chapter is EXT; EXT:<label> is the form its adr may hold.
bool is_source(std::string_view s, bool extension_entry) noexcept;
// "MAJOR.MINOR" without leading zeros (CH10 10.1.10).
bool is_format_version(std::string_view s) noexcept;

// CH10 10.2.4: the name between "ALG-" and "-v<k>", lower case, '-' -> '_' ("" for a string that is no ALG ID).
std::string short_name(std::string_view alg_id);

}  // namespace sim::core::registry
