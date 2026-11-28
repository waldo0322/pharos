// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/registry/embedded.hpp (sim_core). The data sim_regtool writes into generated/registry_blob.cpp and
// generated/schema_blob.cpp (CH02 2.8.2 Algorithm 2.7, 2.10.2). The definitions are generated; do not define them
// by hand.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace sim::core::registry::embedded {

// An embedded file of schemas/ (path relative to the repository, '/' separators).
struct EmbeddedFile {
  std::string_view path;
  std::span<const std::uint8_t> bytes;
};

// generated/registry_blob.cpp
std::span<const std::uint8_t> registry_jcs() noexcept;  // UTF8(JCS({path(f): J(T(f))}))
std::string_view registry_hash_hex() noexcept;          // H_reg, 64 lower-case hex digits
std::size_t registry_entry_count() noexcept;

// generated/schema_blob.cpp
std::span<const EmbeddedFile> schema_files() noexcept;  // path byte order

}  // namespace sim::core::registry::embedded
