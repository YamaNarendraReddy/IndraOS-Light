// SPDX-License-Identifier: GPL-2.0-only
// Copyright (C) 2026 Yama Narendra Reddy

#pragma once

#include "http_util.hpp"

#include <arpa/inet.h>
#include <csignal>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <ifaddrs.h>
#include <map>
#include <mutex>
#include <net/if.h>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <vector>

namespace indra {

namespace fs = std::filesystem;

struct CpuSample {
    uint64_t total = 0;
    uint64_t idle = 0;
    bool valid = false;
};

struct GpioHold {
    pid_t pid = -1;
    int value = 0;
};

inline std::mutex& state_mutex() {
    static std::mutex m;
    return m;
}

inline CpuSample& last_cpu_sample() {
    static CpuSample s;
    return s;
}

inline std::map<std::pair<std::string, int>, GpioHold>& gpio_holds() {
    static std::map<std::pair<std::string, int>, GpioHold> h;
    return h;
}

inline std::map<std::pair<std::string, int>, int>& gpio_reads() {
    static std::map<std::pair<std::string, int>, int> r;
    return r;
}

inline void gpio_reap_locked() {
    for (auto it = gpio_holds().begin(); it != gpio_holds().end();) {
        pid_t pid = it->second.pid;
        int st = 0;
        if (pid <= 0 || waitpid(pid, &st, WNOHANG) != 0) {
            it = gpio_holds().erase(it);
        } else {
            ++it;
        }
    }
}

inline void gpio_cleanup() {
    std::lock_guard<std::mutex> lk(state_mutex());
    for (auto& kv : gpio_holds()) {
        if (kv.second.pid > 0) {
            kill(kv.second.pid, SIGTERM);
            waitpid(kv.second.pid, nullptr, 0);
        }
    }
    gpio_holds().clear();
    gpio_reads().clear();
}

inline std::string detect_board_model() {
    std::string m;
    if (read_file_str("/proc/device-tree/model", m, 256)) {
        m.erase(std::remove(m.begin(), m.end(), '\0'), m.end());
        m = trim(m);
        if (!m.empty()) return m;
    }
    if (read_file_str("/sys/class/dmi/id/product_name", m, 256)) {
        m = trim(m);
        if (!m.empty()) return m;
    }
    return "Generic aarch64";
}

inline bool is_raspberry_pi() {
    std::string c;
    if (read_file_str("/proc/device-tree/compatible", c, 512)) {
        for (char& ch : c) {
            if (ch == '\0') ch = ' ';
        }
        return c.find("raspberrypi") != std::string::npos || c.find("brcm,bcm2") != std::string::npos;
    }
    return false;
}

inline std::string find_act_led_dir() {
    for (const char* name : {"/sys/class/leds/ACT", "/sys/class/leds/led0"}) {
        struct stat st {};
        if (stat(name, &st) == 0 && S_ISDIR(st.st_mode)) return name;
    }
    return {};
}

inline double compute_cpu_percent() {
    std::string line;
    std::ifstream ifs("/proc/stat");
    if (!std::getline(ifs, line)) return 0.0;
    std::istringstream iss(line);
    std::string label;
    uint64_t user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    iss >> label >> user >> nice >> sys >> idle >> iowait >> irq >> softirq >> steal;
    uint64_t idle_all = idle + iowait;
    uint64_t total = user + nice + sys + idle_all + irq + softirq + steal;

    std::lock_guard<std::mutex> lk(state_mutex());
    auto& prev = last_cpu_sample();
    double pct = 0.0;
    if (prev.valid && total > prev.total) {
        uint64_t dt = total - prev.total;
        uint64_t di = idle_all - prev.idle;
        pct = 100.0 * static_cast<double>(dt - di) / static_cast<double>(dt);
        if (pct < 0.0) pct = 0.0;
        if (pct > 100.0) pct = 100.0;
    }
    prev.total = total;
    prev.idle = idle_all;
    prev.valid = true;
    return pct;
}

inline std::string telemetry_json() {
    struct utsname uts {};
    uname(&uts);

    char host[256] = "indra";
    gethostname(host, sizeof(host) - 1);

    double cpu_pct = compute_cpu_percent();

    uint64_t mem_total_kb = 0, mem_avail_kb = 0, mem_free_kb = 0, buffers_kb = 0, cached_kb = 0;
    {
        std::ifstream ifs("/proc/meminfo");
        std::string key;
        uint64_t val = 0;
        std::string unit;
        while (ifs >> key >> val >> unit) {
            if (key == "MemTotal:") mem_total_kb = val;
            else if (key == "MemAvailable:") mem_avail_kb = val;
            else if (key == "MemFree:") mem_free_kb = val;
            else if (key == "Buffers:") buffers_kb = val;
            else if (key == "Cached:") cached_kb = val;
        }
        if (mem_avail_kb == 0 && mem_total_kb > 0) {
            mem_avail_kb = mem_free_kb + buffers_kb + cached_kb;
        }
    }
    uint64_t mem_used_kb = (mem_total_kb > mem_avail_kb) ? (mem_total_kb - mem_avail_kb) : 0;

    double uptime_sec = 0.0;
    {
        std::ifstream ifs("/proc/uptime");
        ifs >> uptime_sec;
    }

    double temp_c = -1.0;
    std::error_code ec;
    if (fs::exists("/sys/class/thermal", ec)) {
        for (const auto& entry : fs::directory_iterator("/sys/class/thermal", ec)) {
            auto name = entry.path().filename().string();
            if (name.rfind("thermal_zone", 0) == 0) {
                std::string raw;
                if (read_file_str((entry.path() / "temp").string(), raw, 64)) {
                    double millic = std::strtod(raw.c_str(), nullptr);
                    if (millic > 0) {
                        temp_c = millic / 1000.0;
                        break;
                    }
                }
            }
        }
    }

    uint32_t throttled_mask = 0;
    bool has_throttled = false;
    {
        std::string raw;
        if (read_file_str("/sys/devices/platform/soc/soc:firmware/get_throttled", raw, 64)) {
            raw = trim(raw);
            if (!raw.empty()) {
                throttled_mask = static_cast<uint32_t>(std::strtoul(raw.c_str(), nullptr, 16));
                has_throttled = true;
            }
        } else if (fs::exists("/sys/class/hwmon", ec)) {
            for (const auto& entry : fs::directory_iterator("/sys/class/hwmon", ec)) {
                std::string alarm;
                if (read_file_str((entry.path() / "in0_lcrit_alarm").string(), alarm, 32)) {
                    has_throttled = true;
                    if (std::atoi(alarm.c_str()) != 0) throttled_mask |= 0x1;
                    break;
                }
            }
        }
    }

    std::string led_dir = find_act_led_dir();
    std::string led_trigger = "none";
    std::string led_brightness = "0";
    if (!led_dir.empty()) {
        std::string trig;
        if (read_file_str(led_dir + "/trigger", trig, 512)) {
            size_t lb = trig.find('[');
            size_t rb = trig.find(']', lb == std::string::npos ? 0 : lb);
            if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                led_trigger = trig.substr(lb + 1, rb - lb - 1);
            }
        }
        read_file_str(led_dir + "/brightness", led_brightness, 32);
        led_brightness = trim(led_brightness);
    }

    std::ostringstream js;
    js << "{"
       << "\"hostname\":\"" << json_escape(host) << "\","
       << "\"board\":\"" << json_escape(detect_board_model()) << "\","
       << "\"is_rpi\":" << (is_raspberry_pi() ? "true" : "false") << ","
       << "\"kernel\":\"" << json_escape(uts.release) << "\","
       << "\"arch\":\"" << json_escape(uts.machine) << "\","
       << "\"cpu_pct\":" << static_cast<int>(cpu_pct + 0.5) << ","
       << "\"mem_total_mb\":" << (mem_total_kb / 1024) << ","
       << "\"mem_used_mb\":" << (mem_used_kb / 1024) << ","
       << "\"uptime_sec\":" << static_cast<uint64_t>(uptime_sec) << ","
       << "\"temp_c\":" << (temp_c >= 0 ? std::to_string(static_cast<int>(temp_c * 10 + 0.5) / 10.0) : "null") << ","
       << "\"throttled\":{"
       << "\"supported\":" << (has_throttled ? "true" : "false") << ","
       << "\"raw\":" << throttled_mask << ","
       << "\"under_voltage\":" << ((throttled_mask & 0x1) ? "true" : "false") << ","
       << "\"freq_capped\":" << ((throttled_mask & 0x2) ? "true" : "false") << ","
       << "\"throttled_now\":" << ((throttled_mask & 0x4) ? "true" : "false") << ","
       << "\"soft_temp\":" << ((throttled_mask & 0x8) ? "true" : "false") << ","
       << "\"under_voltage_past\":" << ((throttled_mask & 0x10000) ? "true" : "false") << ","
       << "\"throttled_past\":" << ((throttled_mask & 0x40000) ? "true" : "false")
       << "},"
       << "\"led\":{"
       << "\"available\":" << (!led_dir.empty() ? "true" : "false") << ","
       << "\"trigger\":\"" << json_escape(led_trigger) << "\","
       << "\"brightness\":\"" << json_escape(led_brightness) << "\""
       << "}"
       << "}";
    return js.str();
}

inline bool set_act_led(const std::string& mode) {
    std::string dir = find_act_led_dir();
    if (dir.empty()) return false;
    if (mode == "heartbeat" || mode == "timer" || mode == "mmc0") {
        return write_file_str(dir + "/trigger", mode);
    }
    if (mode == "solid" || mode == "on") {
        write_file_str(dir + "/trigger", "none");
        std::string maxb = "1";
        read_file_str(dir + "/max_brightness", maxb, 32);
        maxb = trim(maxb);
        if (maxb.empty() || maxb == "0") maxb = "1";
        return write_file_str(dir + "/brightness", maxb);
    }
    if (mode == "off") {
        write_file_str(dir + "/trigger", "none");
        return write_file_str(dir + "/brightness", "0");
    }
    return false;
}

inline std::string connectivity_json() {
    std::map<std::string, std::vector<std::string>> ips;
    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) == 0) {
        for (auto* p = ifa; p != nullptr; p = p->ifa_next) {
            if (!p->ifa_addr || !p->ifa_name) continue;
            if (p->ifa_addr->sa_family == AF_INET) {
                char buf[INET_ADDRSTRLEN] = {};
                auto* sin = reinterpret_cast<struct sockaddr_in*>(p->ifa_addr);
                if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                    ips[p->ifa_name].push_back(buf);
                }
            }
        }
        freeifaddrs(ifa);
    }

    std::ostringstream if_js;
    if_js << "[";
    bool first_if = true;
    std::error_code ec;
    if (fs::exists("/sys/class/net", ec)) {
        for (const auto& entry : fs::directory_iterator("/sys/class/net", ec)) {
            std::string name = entry.path().filename().string();
            if (name == "lo") continue;

            std::string state, mac, uevent;
            read_file_str((entry.path() / "operstate").string(), state, 64);
            read_file_str((entry.path() / "address").string(), mac, 64);
            read_file_str((entry.path() / "uevent").string(), uevent, 512);
            state = trim(state);
            mac = trim(mac);

            std::string kind = "wired";
            if (fs::exists(entry.path() / "wireless", ec) || fs::exists(entry.path() / "phy80211", ec) ||
                name.rfind("wl", 0) == 0) {
                kind = "wifi";
            } else if (name.rfind("usb", 0) == 0 || uevent.find("DEVTYPE=usb") != std::string::npos) {
                kind = "usb";
            }

            std::string ssid;
            std::string signal;
            if (kind == "wifi") {
                int rc = 0;
                std::string iw = run_argv({"iw", "dev", name, "link"}, &rc);
                if (rc == 0) {
                    std::istringstream iss(iw);
                    std::string ln;
                    while (std::getline(iss, ln)) {
                        ln = trim(ln);
                        if (ln.rfind("SSID:", 0) == 0) ssid = trim(ln.substr(5));
                        else if (ln.rfind("signal:", 0) == 0) signal = trim(ln.substr(7));
                    }
                }
            }

            if (!first_if) if_js << ",";
            first_if = false;
            if_js << "{"
                  << "\"name\":\"" << json_escape(name) << "\","
                  << "\"kind\":\"" << json_escape(kind) << "\","
                  << "\"state\":\"" << json_escape(state) << "\","
                  << "\"mac\":\"" << json_escape(mac) << "\","
                  << "\"ssid\":\"" << json_escape(ssid) << "\","
                  << "\"signal\":\"" << json_escape(signal) << "\","
                  << "\"ips\":[";
            const auto& v = ips[name];
            for (size_t i = 0; i < v.size(); ++i) {
                if (i > 0) if_js << ",";
                if_js << "\"" << json_escape(v[i]) << "\"";
            }
            if_js << "]}";
        }
    }
    if_js << "]";

    std::vector<std::string> hci_adapters;
    if (fs::exists("/sys/class/bluetooth", ec)) {
        for (const auto& entry : fs::directory_iterator("/sys/class/bluetooth", ec)) {
            hci_adapters.push_back(entry.path().filename().string());
        }
    }
    std::vector<std::string> bt_devices;
    bool has_bluetoothctl = (access("/usr/bin/bluetoothctl", X_OK) == 0);
    if (has_bluetoothctl) {
        int rc = 0;
        std::string out = run_argv({"bluetoothctl", "devices", "Connected"}, &rc);
        if (rc == 0) {
            std::istringstream iss(out);
            std::string ln;
            while (std::getline(iss, ln)) {
                ln = trim(ln);
                if (!ln.empty()) bt_devices.push_back(ln);
            }
        }
    }

    std::ostringstream js;
    js << "{"
       << "\"interfaces\":" << if_js.str() << ","
       << "\"bluetooth\":{"
       << "\"bluez_installed\":" << (has_bluetoothctl ? "true" : "false") << ","
       << "\"adapters\":[";
    for (size_t i = 0; i < hci_adapters.size(); ++i) {
        if (i > 0) js << ",";
        js << "\"" << json_escape(hci_adapters[i]) << "\"";
    }
    js << "],\"connected\":[";
    for (size_t i = 0; i < bt_devices.size(); ++i) {
        if (i > 0) js << ",";
        js << "\"" << json_escape(bt_devices[i]) << "\"";
    }
    js << "]}}";
    return js.str();
}

inline std::string normalize_fs_path(const std::string& raw) {
    if (raw.empty()) return "/root";
    std::error_code ec;
    fs::path p(raw);
    if (!p.is_absolute()) p = fs::path("/root") / p;
    fs::path norm = p.lexically_normal();
    std::string s = norm.string();
    if (s.size() > 1 && s.back() == '/') s.pop_back();
    return s.empty() ? "/" : s;
}

inline std::string fs_list_json(const std::string& raw_path) {
    std::string clean = normalize_fs_path(raw_path);
    std::error_code ec;
    if (!fs::exists(clean, ec) || !fs::is_directory(clean, ec)) {
        return "{\"error\":\"Directory not found\"}";
    }
    struct Item {
        std::string name;
        bool is_dir;
        uint64_t size;
        std::string perm;
    };
    std::vector<Item> items;
    for (const auto& e : fs::directory_iterator(clean, fs::directory_options::skip_permission_denied, ec)) {
        Item it;
        it.name = e.path().filename().string();
        std::error_code ec2;
        it.is_dir = e.is_directory(ec2);
        it.size = it.is_dir ? 0 : static_cast<uint64_t>(e.file_size(ec2));
        auto p = e.symlink_status(ec2).permissions();
        auto bit = [&](fs::perms perm, char ch) { return (p & perm) != fs::perms::none ? ch : '-'; };
        it.perm = std::string() +
                  (it.is_dir ? 'd' : (fs::is_symlink(e.symlink_status(ec2)) ? 'l' : '-')) +
                  bit(fs::perms::owner_read, 'r') + bit(fs::perms::owner_write, 'w') + bit(fs::perms::owner_exec, 'x') +
                  bit(fs::perms::group_read, 'r') + bit(fs::perms::group_write, 'w') + bit(fs::perms::group_exec, 'x') +
                  bit(fs::perms::others_read, 'r') + bit(fs::perms::others_write, 'w') + bit(fs::perms::others_exec, 'x');
        items.push_back(std::move(it));
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.is_dir != b.is_dir) return a.is_dir > b.is_dir;
        return a.name < b.name;
    });

    std::ostringstream js;
    js << "{\"path\":\"" << json_escape(clean) << "\",\"entries\":[";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) js << ",";
        js << "{"
           << "\"name\":\"" << json_escape(items[i].name) << "\","
           << "\"dir\":" << (items[i].is_dir ? "true" : "false") << ","
           << "\"size\":" << items[i].size << ","
           << "\"perm\":\"" << json_escape(items[i].perm) << "\""
           << "}";
    }
    js << "]}";
    return js.str();
}

inline bool is_rpi_header_label(const std::string& label) {
    return label.find("pinctrl-bcm") != std::string::npos ||
           label.find("pinctrl-rp1") != std::string::npos;
}

inline std::string gpiochip_label(const std::string& chip) {
    int rc = 0;
    std::string detect = run_argv({"gpiodetect"}, &rc);
    if (rc != 0) return {};
    std::istringstream diss(detect);
    std::string dline;
    while (std::getline(diss, dline)) {
        dline = trim(dline);
        size_t sp = dline.find(' ');
        std::string name = (sp == std::string::npos) ? dline : dline.substr(0, sp);
        if (name == chip) {
            size_t lb = dline.find('[');
            size_t rb = dline.find(']');
            if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
                return dline.substr(lb + 1, rb - lb - 1);
            }
            return {};
        }
    }
    return {};
}

inline bool is_rpi_internal_gpio(bool is_rpi, const std::string& label, int offset) {
    if (!is_rpi) return false;
    if (label.find("raspberrypi-exp") != std::string::npos) return true;
    if (is_rpi_header_label(label) && offset >= 28) return true;
    return false;
}

inline std::string gpio_json() {
    std::ostringstream js;
    int rc = 0;
    std::string detect = run_argv({"gpiodetect"}, &rc);
    if (rc != 0) {
        return "{\"available\":false,\"error\":\"gpiod tools not available\",\"chips\":[]}";
    }

    std::map<std::pair<std::string, int>, int> held_snapshot;
    std::map<std::pair<std::string, int>, int> read_snapshot;
    {
        std::lock_guard<std::mutex> lk(state_mutex());
        gpio_reap_locked();
        for (const auto& kv : gpio_holds()) held_snapshot[kv.first] = kv.second.value;
        read_snapshot = gpio_reads();
    }

    const bool rpi = is_raspberry_pi();
    js << "{\"available\":true,\"is_rpi\":" << (rpi ? "true" : "false") << ",\"chips\":[";
    std::istringstream diss(detect);
    std::string dline;
    bool first_chip = true;
    while (std::getline(diss, dline)) {
        dline = trim(dline);
        if (dline.empty()) continue;
        size_t sp = dline.find(' ');
        std::string chip = (sp == std::string::npos) ? dline : dline.substr(0, sp);
        std::string label;
        size_t lb = dline.find('[');
        size_t rb = dline.find(']');
        if (lb != std::string::npos && rb != std::string::npos && rb > lb) {
            label = dline.substr(lb + 1, rb - lb - 1);
        }
        bool is_header = rpi && is_rpi_header_label(label);

        if (!first_chip) js << ",";
        first_chip = false;
        js << "{\"name\":\"" << json_escape(chip) << "\","
           << "\"label\":\"" << json_escape(label) << "\","
           << "\"is_header\":" << (is_header ? "true" : "false") << ",\"lines\":[";

        int irc = 0;
        std::string info = run_argv({"gpioinfo", chip}, &irc);
        std::istringstream iiss(info);
        std::string iln;
        bool first_line = true;
        while (std::getline(iiss, iln)) {
            iln = trim(iln);
            if (iln.rfind("line", 0) != 0) continue;
            size_t colon = iln.find(':');
            if (colon == std::string::npos) continue;
            int offset = std::atoi(iln.substr(4, colon - 4).c_str());

            // Tokenize fields after "line N:" while preserving quoted names/consumers.
            std::vector<std::string> toks;
            std::string rest = iln.substr(colon + 1);
            for (size_t i = 0; i < rest.size();) {
                while (i < rest.size() && std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
                if (i >= rest.size()) break;
                if (rest[i] == '"') {
                    ++i;
                    std::string s;
                    while (i < rest.size() && rest[i] != '"') s.push_back(rest[i++]);
                    if (i < rest.size() && rest[i] == '"') ++i;
                    toks.push_back(s);
                } else {
                    size_t b = i;
                    while (i < rest.size() && !std::isspace(static_cast<unsigned char>(rest[i]))) ++i;
                    toks.push_back(rest.substr(b, i - b));
                }
            }

            std::string lname = (!toks.empty() && toks[0] != "unnamed") ? toks[0] : "";
            std::string consumer = (toks.size() >= 2 && toks[1] != "unused") ? toks[1] : "";
            bool used = !consumer.empty();
            bool is_out = false;
            bool active_low = false;
            for (size_t ti = 2; ti < toks.size(); ++ti) {
                if (toks[ti] == "output") is_out = true;
                else if (toks[ti] == "active-low") active_low = true;
                else if (toks[ti] == "[used]") used = true;
            }

            // Never automatically call gpioget inside gpio_json(): on pinctrl-bcm2835,
            // gpioget switches ALT-muxed pins (SDIO Wi-Fi, SD card, UART) to GPIO_IN.
            int val = -1;
            bool held = false;
            auto it = held_snapshot.find({chip, offset});
            if (it != held_snapshot.end()) {
                val = it->second;
                is_out = true;
                held = true;
            } else if (!used && !is_out) {
                auto rit = read_snapshot.find({chip, offset});
                if (rit != read_snapshot.end()) val = rit->second;
            }

            bool sys_reserved = is_rpi_internal_gpio(rpi, label, offset);
            bool controllable = (!used || held) && !sys_reserved;

            if (!first_line) js << ",";
            first_line = false;
            js << "{"
               << "\"offset\":" << offset << ","
               << "\"name\":\"" << json_escape(lname) << "\","
               << "\"consumer\":\"" << json_escape(consumer) << "\","
               << "\"used\":" << (used ? "true" : "false") << ","
               << "\"system\":" << (sys_reserved ? "true" : "false") << ","
               << "\"controllable\":" << (controllable ? "true" : "false") << ","
               << "\"active_low\":" << (active_low ? "true" : "false") << ","
               << "\"dir\":\"" << (is_out ? "output" : "input") << "\","
               << "\"held\":" << (held ? "true" : "false") << ","
               << "\"value\":" << val
               << "}";
        }
        js << "]}";
    }
    js << "]}";
    return js.str();
}

inline bool gpio_set_line(const std::string& chip, int offset, const std::string& mode, int value, std::string& err) {
    if (chip.rfind("gpiochip", 0) != 0 || chip.size() <= 8 ||
        chip.find_first_not_of("0123456789", 8) != std::string::npos ||
        offset < 0 || offset > 255) {
        err = "Invalid GPIO chip or offset";
        return false;
    }
    if (is_rpi_internal_gpio(is_raspberry_pi(), gpiochip_label(chip), offset)) {
        err = "Refusing to modify internal Raspberry Pi system GPIO (only header GPIO 0-27 are controllable)";
        return false;
    }

    std::lock_guard<std::mutex> lk(state_mutex());
    gpio_reap_locked();
    auto key = std::make_pair(chip, offset);
    auto it = gpio_holds().find(key);
    if (it != gpio_holds().end()) {
        if (it->second.pid > 0) {
            kill(it->second.pid, SIGTERM);
            waitpid(it->second.pid, nullptr, 0);
        }
        gpio_holds().erase(it);
    }
    gpio_reads().erase(key);

    if (mode == "release") {
        return true;
    }
    if (mode == "input" || mode == "read") {
        int grc = 0;
        std::string gval = run_argv({"gpioget", chip, std::to_string(offset)}, &grc);
        if (grc != 0) {
            err = "gpioget failed (line may be in use by kernel/driver)";
            return false;
        }
        gpio_reads()[key] = (std::atoi(trim(gval).c_str()) != 0) ? 1 : 0;
        return true;
    }
    if (mode != "output") {
        err = "Invalid GPIO mode";
        return false;
    }

    int v = (value != 0) ? 1 : 0;
    pid_t pid = fork();
    if (pid < 0) {
        err = "fork failed";
        return false;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        std::string off_val = std::to_string(offset) + "=" + std::to_string(v);
        execlp("gpioset", "gpioset", "-m", "signal", chip.c_str(), off_val.c_str(), nullptr);
        _exit(127);
    }
    usleep(80000);
    int st = 0;
    pid_t r = waitpid(pid, &st, WNOHANG);
    if (r == pid) {
        err = "gpioset failed (line may be in use by kernel/driver)";
        return false;
    }
    gpio_holds()[key] = GpioHold{pid, v};
    return true;
}

inline std::string audio_json() {
    std::string cards_raw;
    read_file_str("/proc/asound/cards", cards_raw, 4096);
    if (cards_raw.empty() || cards_raw.find("no soundcards") != std::string::npos) {
        return "{\"available\":false,\"cards\":[],\"controls\":[],\"volume\":50,\"muted\":false,\"route\":0}";
    }

    int volume = 50;
    bool muted = false;
    std::string active_ctrl;
    std::vector<std::string> controls;

    int rc = 0;
    std::string sc = run_argv({"amixer", "scontrols"}, &rc);
    if (rc == 0) {
        std::istringstream iss(sc);
        std::string ln;
        while (std::getline(iss, ln)) {
            size_t q1 = ln.find('\'');
            size_t q2 = (q1 != std::string::npos) ? ln.find('\'', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos) {
                std::string cname = ln.substr(q1 + 1, q2 - q1 - 1);
                controls.push_back(cname);
                if (active_ctrl.empty()) active_ctrl = cname;
            }
        }
    }
    if (!active_ctrl.empty()) {
        std::string sget = run_argv({"amixer", "sget", active_ctrl}, &rc);
        size_t pct_pos = sget.find('%');
        if (pct_pos != std::string::npos) {
            size_t lb = sget.rfind('[', pct_pos);
            if (lb != std::string::npos) {
                volume = std::atoi(sget.substr(lb + 1, pct_pos - lb - 1).c_str());
            }
        }
        muted = (sget.find("[off]") != std::string::npos);
    }

    int route = 0;
    {
        int rrc = 0;
        std::string cget = run_argv({"amixer", "cget", "numid=3"}, &rrc);
        if (rrc == 0) {
            size_t vp = cget.find(": values=");
            if (vp != std::string::npos) route = std::atoi(cget.substr(vp + 9).c_str());
        }
    }

    std::ostringstream js;
    js << "{"
       << "\"available\":true,"
       << "\"cards_raw\":\"" << json_escape(trim(cards_raw)) << "\","
       << "\"active_control\":\"" << json_escape(active_ctrl) << "\","
       << "\"volume\":" << volume << ","
       << "\"muted\":" << (muted ? "true" : "false") << ","
       << "\"route\":" << route << ","
       << "\"controls\":[";
    for (size_t i = 0; i < controls.size(); ++i) {
        if (i > 0) js << ",";
        js << "\"" << json_escape(controls[i]) << "\"";
    }
    js << "]}";
    return js.str();
}

}  // namespace indra
