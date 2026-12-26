#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace kanodhcpv6 {

std::string json_escape(const std::string& s);

// Lightweight fuzz-safe field extractors for flat single-line IPC JSON commands
std::optional<std::string> json_get_string(const std::string& json, const std::string& key);
std::optional<bool> json_get_bool(const std::string& json, const std::string& key);
std::optional<int64_t> json_get_int(const std::string& json, const std::string& key);

} // namespace kanodhcpv6
