#pragma once
#include <cctype>
#include <string>
#include <vector>
#include "third_party/nlohmann/json.hpp"

struct LanBroadcastSettings {
    bool enhance = false;
    std::vector<std::string> peerIps;

    static std::string TrimAscii(const std::string& raw) {
        size_t start = 0;
        while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start]))) ++start;
        size_t end = raw.size();
        while (end > start && std::isspace(static_cast<unsigned char>(raw[end - 1]))) --end;
        return raw.substr(start, end - start);
    }

    static void AppendSplitEntries(const std::string& text, std::vector<std::string>& out) {
        size_t pos = 0;
        while (pos < text.size() && out.size() < 64) {
            size_t sep = text.find_first_of(",;\r\n", pos);
            std::string item = TrimAscii(sep == std::string::npos ? text.substr(pos) : text.substr(pos, sep - pos));
            if (!item.empty() && item.size() <= 128) {
                out.push_back(std::move(item));
            }
            if (sep == std::string::npos) break;
            pos = sep + 1;
        }
    }

    static LanBroadcastSettings Parse(const nlohmann::json& json) {
        LanBroadcastSettings out;
        if (!json.is_object()) return out;
        if (auto it = json.find("LanBroadcastEnhance"); it != json.end()) {
            if (!it->is_boolean()) {
                throw std::runtime_error("Invalid LanBroadcastEnhance: expected boolean");
            }
            out.enhance = it->get<bool>();
        }
        if (auto it = json.find("LanPeerIps"); it != json.end() && !it->is_null()) {
            if (!it->is_array() || it->size() > 64) {
                throw std::runtime_error("Invalid LanPeerIps: expected array of strings (max 64)");
            }
            for (const auto& elem : *it) {
                if (!elem.is_string()) {
                    throw std::runtime_error("Invalid LanPeerIps element: expected string");
                }
                if (out.peerIps.size() >= 64) break;
                AppendSplitEntries(elem.get<std::string>(), out.peerIps);
            }
        }
        return out;
    }
};
