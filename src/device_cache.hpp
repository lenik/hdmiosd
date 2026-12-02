#ifndef HDMIOOSD_DEVICE_CACHE_HPP
#define HDMIOOSD_DEVICE_CACHE_HPP

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

struct CachedVcp {
    uint16_t current = 0;
    uint16_t max = 100;
    bool valid = false;
};

struct DeviceCacheEntry {
    std::string id;
    std::string caps_raw;
    uint16_t color_temp_step = 100;
    std::map<uint8_t, CachedVcp> vcps;
};

/* Per-monitor VCP/caps cache under ~/.config/hdmiosd/devices.ini.
   Keyed by HdmiDisplay::device_id() (serial → EDID serial → vendor/product). */
class DeviceCache {
  public:
    static std::string config_path();
    void load();
    void save() const;

    /* Snapshot copy (thread-safe). */
    bool get(const std::string& id, DeviceCacheEntry& out) const;

    void set_caps(const std::string& id, const std::string& caps_raw);
    void set_vcp(const std::string& id, uint8_t code, uint16_t current, uint16_t max);
    void set_color_temp_step(const std::string& id, uint16_t step);

  private:
    DeviceCacheEntry& ensure_unlocked(const std::string& id);

    mutable std::mutex mu_;
    std::map<std::string, DeviceCacheEntry> entries_;
};

#endif
