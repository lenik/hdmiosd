/*
 * Copyright (C) 2026 Lenik <hdmiosd@bodz.net>
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "device_cache.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/stat.h>

static void ensure_dir(const std::string& path) { mkdir(path.c_str(), 0755); }

static std::string b64_encode(const std::string& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        unsigned n = ((unsigned char)in[i] << 16) | ((unsigned char)in[i + 1] << 8) |
                     (unsigned char)in[i + 2];
        out.push_back(tbl[(n >> 18) & 63]);
        out.push_back(tbl[(n >> 12) & 63]);
        out.push_back(tbl[(n >> 6) & 63]);
        out.push_back(tbl[n & 63]);
        i += 3;
    }
    if (i < in.size()) {
        unsigned n = (unsigned char)in[i] << 16;
        out.push_back(tbl[(n >> 18) & 63]);
        if (i + 1 < in.size()) {
            n |= (unsigned char)in[i + 1] << 8;
            out.push_back(tbl[(n >> 12) & 63]);
            out.push_back(tbl[(n >> 6) & 63]);
            out.push_back('=');
        } else {
            out.push_back(tbl[(n >> 12) & 63]);
            out.push_back('=');
            out.push_back('=');
        }
    }
    return out;
}

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

static std::string b64_decode(const std::string& in) {
    std::string out;
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') {
            continue;
        }
        int d = b64_val((char)c);
        if (d < 0) {
            continue;
        }
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back((char)((val >> valb) & 0xff));
            valb -= 8;
        }
    }
    return out;
}

std::string DeviceCache::config_path() {
    const char* home = getenv("HOME");
    std::string base = home ? home : ".";
    std::string dir = base + "/.config/hdmiosd";
    ensure_dir(base + "/.config");
    ensure_dir(dir);
    return dir + "/devices.ini";
}

bool DeviceCache::get(const std::string& id, DeviceCacheEntry& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    auto it = entries_.find(id);
    if (it == entries_.end()) {
        return false;
    }
    out = it->second;
    return true;
}

DeviceCacheEntry& DeviceCache::ensure_unlocked(const std::string& id) {
    auto& e = entries_[id];
    e.id = id;
    return e;
}

void DeviceCache::set_caps(const std::string& id, const std::string& caps_raw) {
    if (id.empty() || caps_raw.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mu_);
    ensure_unlocked(id).caps_raw = caps_raw;
}

void DeviceCache::set_vcp(const std::string& id, uint8_t code, uint16_t current, uint16_t max) {
    if (id.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lock(mu_);
    CachedVcp& v = ensure_unlocked(id).vcps[code];
    v.current = current;
    v.max = max ? max : 100;
    v.valid = true;
}

void DeviceCache::set_color_temp_step(const std::string& id, uint16_t step) {
    if (id.empty() || !step) {
        return;
    }
    std::lock_guard<std::mutex> lock(mu_);
    ensure_unlocked(id).color_temp_step = step;
}

void DeviceCache::load() {
    std::lock_guard<std::mutex> lock(mu_);
    entries_.clear();
    std::ifstream in(config_path());
    if (!in) {
        return;
    }
    DeviceCacheEntry* cur = nullptr;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            std::string id = line.substr(1, line.size() - 2);
            if (id.rfind("device:", 0) == 0) {
                id = id.substr(7);
            }
            cur = &ensure_unlocked(id);
            continue;
        }
        if (!cur) {
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        if (key == "caps") {
            cur->caps_raw = b64_decode(val);
        } else if (key == "color_temp_step") {
            cur->color_temp_step = (uint16_t)std::atoi(val.c_str());
        } else if (key.size() >= 5 && key.compare(0, 4, "vcp.") == 0) {
            unsigned code = 0;
            if (sscanf(key.c_str() + 4, "%x", &code) == 1 && code <= 255) {
                unsigned cur_v = 0, max_v = 100;
                if (sscanf(val.c_str(), "%u/%u", &cur_v, &max_v) >= 1) {
                    CachedVcp& v = cur->vcps[(uint8_t)code];
                    v.current = (uint16_t)cur_v;
                    v.max = max_v ? (uint16_t)max_v : 100;
                    v.valid = true;
                }
            }
        }
    }
}

void DeviceCache::save() const {
    std::lock_guard<std::mutex> lock(mu_);
    std::ofstream out(config_path());
    if (!out) {
        return;
    }
    out << "# hdmiosd per-device VCP cache (keyed by serial / EDID / vendor+product)\n";
    for (const auto& kv : entries_) {
        const DeviceCacheEntry& e = kv.second;
        if (e.id.empty()) {
            continue;
        }
        out << "\n[device:" << e.id << "]\n";
        if (!e.caps_raw.empty()) {
            out << "caps=" << b64_encode(e.caps_raw) << "\n";
        }
        out << "color_temp_step=" << e.color_temp_step << "\n";
        for (const auto& vv : e.vcps) {
            if (!vv.second.valid) {
                continue;
            }
            char key[32];
            snprintf(key, sizeof(key), "vcp.%02x", vv.first);
            out << key << "=" << vv.second.current << "/" << vv.second.max << "\n";
        }
    }
}
