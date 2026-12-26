#include "ipc_json.hpp"

#include <cctype>
#include <cstdio>

namespace kanodhcpv6 {

namespace {

std::optional<size_t> find_key_value_start(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = 0;
    while (pos < json.size()) {
        size_t found = json.find(needle, pos);
        if (found == std::string::npos) return std::nullopt;
        size_t after = found + needle.size();
        while (after < json.size() && std::isspace(static_cast<unsigned char>(json[after]))) {
            ++after;
        }
        if (after < json.size() && json[after] == ':') {
            ++after;
            while (after < json.size() && std::isspace(static_cast<unsigned char>(json[after]))) {
                ++after;
            }
            return after;
        }
        pos = found + 1;
    }
    return std::nullopt;
}

} // namespace

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

std::optional<std::string> json_get_string(const std::string& json, const std::string& key) {
    auto start_opt = find_key_value_start(json, key);
    if (!start_opt.has_value()) return std::nullopt;
    size_t i = start_opt.value();
    if (i >= json.size() || json[i] != '"') return std::nullopt;
    ++i;
    std::string out;
    while (i < json.size()) {
        char c = json[i++];
        if (c == '"') return out;
        if (c == '\\' && i < json.size()) {
            char esc = json[i++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return std::nullopt;
}

std::optional<bool> json_get_bool(const std::string& json, const std::string& key) {
    auto start_opt = find_key_value_start(json, key);
    if (!start_opt.has_value()) return std::nullopt;
    size_t i = start_opt.value();
    if (json.compare(i, 4, "true") == 0) return true;
    if (json.compare(i, 5, "false") == 0) return false;
    return std::nullopt;
}

std::optional<int64_t> json_get_int(const std::string& json, const std::string& key) {
    auto start_opt = find_key_value_start(json, key);
    if (!start_opt.has_value()) return std::nullopt;
    size_t i = start_opt.value();
    bool neg = false;
    if (i < json.size() && json[i] == '-') {
        neg = true;
        ++i;
    }
    if (i >= json.size() || !std::isdigit(static_cast<unsigned char>(json[i]))) {
        return std::nullopt;
    }
    int64_t val = 0;
    while (i < json.size() && std::isdigit(static_cast<unsigned char>(json[i]))) {
        val = val * 10 + (json[i] - '0');
        ++i;
    }
    return neg ? -val : val;
}

} // namespace kanodhcpv6
