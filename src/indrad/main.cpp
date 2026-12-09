// SPDX-License-Identifier: GPL-2.0-only
// Copyright (C) 2026 Yama Narendra Reddy

#include "http_util.hpp"
#include "sys_api.hpp"
#include "ui_asset.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <set>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace {

std::atomic<bool> g_running{true};
std::string g_pin_file = "/etc/indra.web.pin";
std::mutex g_auth_mu;
std::set<std::string> g_tokens;

void on_signal(int) {
    g_running = false;
}

std::string load_pin() {
    std::string p;
    if (!indra::read_file_str(g_pin_file, p, 256)) return "indra";
    p = indra::trim(p);
    return p;
}

bool auth_enabled(std::string& pin_out) {
    pin_out = load_pin();
    if (pin_out.empty() || pin_out == "none" || pin_out == "off") return false;
    return true;
}

bool const_time_eq(const std::string& a, const std::string& b) {
    size_t maxl = std::max(a.size(), b.size());
    unsigned diff = static_cast<unsigned>(a.size() ^ b.size());
    for (size_t i = 0; i < maxl; ++i) {
        unsigned ca = i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
        unsigned cb = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        diff |= (ca ^ cb);
    }
    return diff == 0;
}

std::string gen_token() {
    unsigned char buf[16]{};
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        ssize_t n = read(fd, buf, sizeof(buf));
        (void)n;
        close(fd);
    }
    static const char hex[] = "0123456789abcdef";
    std::string out;
    out.reserve(32);
    for (unsigned char b : buf) {
        out.push_back(hex[b >> 4]);
        out.push_back(hex[b & 0xf]);
    }
    return out;
}

std::string extract_cookie(const std::map<std::string, std::string>& hdrs, const std::string& name) {
    auto it = hdrs.find("cookie");
    if (it == hdrs.end()) return {};
    std::istringstream iss(it->second);
    std::string part;
    while (std::getline(iss, part, ';')) {
        part = indra::trim(part);
        size_t eq = part.find('=');
        if (eq != std::string::npos && indra::trim(part.substr(0, eq)) == name) {
            return indra::trim(part.substr(eq + 1));
        }
    }
    return {};
}

bool is_authenticated(const std::map<std::string, std::string>& hdrs) {
    std::string pin;
    if (!auth_enabled(pin)) return true;
    std::string tok = extract_cookie(hdrs, "indra_sid");
    if (tok.empty()) return false;
    std::lock_guard<std::mutex> lk(g_auth_mu);
    return g_tokens.count(tok) > 0;
}

bool send_all(int fd, const char* data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, data + off, len - off, MSG_NOSIGNAL);
        if (n <= 0) {
            if (errno == EINTR) continue;
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

void send_response(int fd, int code, const std::string& status, const std::string& ctype,
                   const std::string& body, const std::string& extra_hdr = "") {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << code << " " << status << "\r\n"
        << "Content-Type: " << ctype << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "Connection: close\r\n"
        << extra_hdr
        << "\r\n";
    std::string hdr = oss.str();
    if (send_all(fd, hdr.data(), hdr.size()) && !body.empty()) {
        send_all(fd, body.data(), body.size());
    }
}

void send_json(int fd, int code, const std::string& body, const std::string& extra_hdr = "") {
    send_response(fd, code, code == 200 ? "OK" : (code == 401 ? "Unauthorized" : "Error"),
                  "application/json", body, extra_hdr);
}

void proxy_ttyd(int client_fd, const std::string& method, const std::string& target,
                const std::vector<std::pair<std::string, std::string>>& raw_hdrs,
                const std::string& body) {
    int up = socket(AF_INET, SOCK_STREAM, 0);
    if (up < 0) {
        send_json(client_fd, 502, "{\"error\":\"socket failed\"}");
        return;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(7681);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(up, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(up);
        send_response(client_fd, 503, "Service Unavailable", "text/plain",
                      "ttyd service is not running on 127.0.0.1:7681");
        return;
    }

    bool is_ws = false;
    for (const auto& kv : raw_hdrs) {
        if (indra::to_lower(kv.first) == "upgrade" && indra::to_lower(kv.second).find("websocket") != std::string::npos) {
            is_ws = true;
            break;
        }
    }

    std::ostringstream req;
    req << method << " " << target << " HTTP/1.1\r\n";
    for (const auto& kv : raw_hdrs) {
        std::string lk = indra::to_lower(kv.first);
        if (lk == "host") {
            req << "Host: 127.0.0.1:7681\r\n";
        } else if (lk == "connection" && !is_ws) {
            continue;
        } else {
            req << kv.first << ": " << kv.second << "\r\n";
        }
    }
    if (!is_ws) req << "Connection: close\r\n";
    req << "\r\n";
    std::string req_str = req.str();
    if (!send_all(up, req_str.data(), req_str.size()) ||
        (!body.empty() && !send_all(up, body.data(), body.size()))) {
        close(up);
        return;
    }

    pollfd pfds[2]{};
    pfds[0].fd = client_fd;
    pfds[0].events = POLLIN;
    pfds[1].fd = up;
    pfds[1].events = POLLIN;

    char buf[16384];
    while (g_running) {
        int r = poll(pfds, 2, 30000);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) continue;
        if (pfds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = recv(client_fd, buf, sizeof(buf), 0);
            if (n <= 0 || !send_all(up, buf, static_cast<size_t>(n))) break;
        }
        if (pfds[1].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = recv(up, buf, sizeof(buf), 0);
            if (n <= 0 || !send_all(client_fd, buf, static_cast<size_t>(n))) break;
        }
    }
    close(up);
}

void handle_client(int fd) {
    struct timeval tv{15, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::string raw;
    char buf[8192];
    size_t hdr_end = std::string::npos;
    while (raw.size() < 64 * 1024) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<size_t>(n));
        hdr_end = raw.find("\r\n\r\n");
        if (hdr_end != std::string::npos) break;
    }
    if (hdr_end == std::string::npos) {
        close(fd);
        return;
    }

    std::string hdr_block = raw.substr(0, hdr_end);
    std::string body = raw.substr(hdr_end + 4);

    std::istringstream hss(hdr_block);
    std::string req_line;
    std::getline(hss, req_line);
    req_line = indra::trim(req_line);
    std::istringstream rss(req_line);
    std::string method, full_target, proto;
    rss >> method >> full_target >> proto;
    if (method.empty() || full_target.empty()) {
        close(fd);
        return;
    }

    std::map<std::string, std::string> hdrs;
    std::vector<std::pair<std::string, std::string>> raw_hdrs;
    std::string ln;
    while (std::getline(hss, ln)) {
        ln = indra::trim(ln);
        size_t col = ln.find(':');
        if (col != std::string::npos) {
            std::string k = indra::trim(ln.substr(0, col));
            std::string v = indra::trim(ln.substr(col + 1));
            hdrs[indra::to_lower(k)] = v;
            raw_hdrs.emplace_back(k, v);
        }
    }

    size_t content_len = 0;
    if (hdrs.count("content-length")) {
        content_len = static_cast<size_t>(std::strtoull(hdrs["content-length"].c_str(), nullptr, 10));
    }
    if (content_len > 32 * 1024 * 1024) {
        send_json(fd, 413, "{\"error\":\"Payload too large\"}");
        close(fd);
        return;
    }
    while (body.size() < content_len) {
        ssize_t n = recv(fd, buf, std::min(sizeof(buf), content_len - body.size()), 0);
        if (n <= 0) break;
        body.append(buf, static_cast<size_t>(n));
    }

    std::string path = full_target;
    std::string query;
    size_t qm = full_target.find('?');
    if (qm != std::string::npos) {
        path = full_target.substr(0, qm);
        query = full_target.substr(qm + 1);
    }
    auto qmap = indra::parse_query(query);

    // Clear recv timeout before long-lived SSE or WebSocket proxy.
    struct timeval tv0{0, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv0, sizeof(tv0));

    if (path == "/" || path == "/index.html") {
        send_response(fd, 200, "OK", "text/html; charset=utf-8", UI_HTML);
        close(fd);
        return;
    }

    if (path == "/api/auth/status") {
        std::string pin;
        bool en = auth_enabled(pin);
        bool authed = is_authenticated(hdrs);
        send_json(fd, 200, std::string("{\"enabled\":") + (en ? "true" : "false") +
                                ",\"authenticated\":" + (authed ? "true" : "false") + "}");
        close(fd);
        return;
    }

    if (path == "/api/auth/login" && method == "POST") {
        std::string expected;
        if (!auth_enabled(expected)) {
            send_json(fd, 200, "{\"ok\":true}");
            close(fd);
            return;
        }
        std::string got = indra::json_get_string(body, "pin");
        if (!const_time_eq(got, expected)) {
            send_json(fd, 401, "{\"error\":\"Invalid PIN\"}");
            close(fd);
            return;
        }
        std::string tok = gen_token();
        {
            std::lock_guard<std::mutex> lk(g_auth_mu);
            if (g_tokens.size() >= 64) g_tokens.clear();
            g_tokens.insert(tok);
        }
        send_json(fd, 200, "{\"ok\":true}",
                  "Set-Cookie: indra_sid=" + tok + "; Path=/; HttpOnly; SameSite=Lax\r\n");
        close(fd);
        return;
    }

    if (path == "/api/auth/logout" && method == "POST") {
        std::string tok = extract_cookie(hdrs, "indra_sid");
        if (!tok.empty()) {
            std::lock_guard<std::mutex> lk(g_auth_mu);
            g_tokens.erase(tok);
        }
        send_json(fd, 200, "{\"ok\":true}",
                  "Set-Cookie: indra_sid=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax\r\n");
        close(fd);
        return;
    }

    if (!is_authenticated(hdrs)) {
        send_json(fd, 401, "{\"error\":\"Unauthorized\"}");
        close(fd);
        return;
    }

    if (path == "/terminal" || path.rfind("/terminal/", 0) == 0) {
        std::string target = (path == "/terminal") ? "/terminal/" : full_target;
        proxy_ttyd(fd, method, target, raw_hdrs, body);
        close(fd);
        return;
    }

    if (path == "/api/telemetry") {
        send_json(fd, 200, indra::telemetry_json());
    } else if (path == "/api/telemetry/stream") {
        const char* sse_hdr =
            "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
            "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
        if (send_all(fd, sse_hdr, std::strlen(sse_hdr))) {
            while (g_running) {
                std::string ev = "event: telemetry\ndata: " + indra::telemetry_json() + "\n\n";
                if (!send_all(fd, ev.data(), ev.size())) break;
                sleep(2);
            }
        }
    } else if (path == "/api/connectivity") {
        send_json(fd, 200, indra::connectivity_json());
    } else if (path == "/api/led" && method == "POST") {
        std::string mode = indra::json_get_string(body, "mode");
        if (indra::set_act_led(mode)) send_json(fd, 200, "{\"ok\":true}");
        else send_json(fd, 400, "{\"error\":\"LED unavailable or invalid mode\"}");
    } else if (path == "/api/fs/list") {
        send_json(fd, 200, indra::fs_list_json(qmap["path"]));
    } else if (path == "/api/fs/read") {
        std::string p = indra::normalize_fs_path(qmap["path"]);
        std::string data;
        if (indra::read_file_str(p, data, 1024 * 1024)) {
            send_response(fd, 200, "OK", "text/plain; charset=utf-8", data);
        } else {
            send_json(fd, 404, "{\"error\":\"Cannot read file\"}");
        }
    } else if (path == "/api/fs/download") {
        std::string p = indra::normalize_fs_path(qmap["path"]);
        std::string data;
        if (indra::read_file_str(p, data, 16 * 1024 * 1024)) {
            std::string fname = std::filesystem::path(p).filename().string();
            send_response(fd, 200, "OK", "application/octet-stream", data,
                          "Content-Disposition: attachment; filename=\"" + fname + "\"\r\n");
        } else {
            send_json(fd, 404, "{\"error\":\"Cannot read file\"}");
        }
    } else if (path == "/api/fs/upload" && method == "POST") {
        std::string p = indra::normalize_fs_path(qmap["path"]);
        if (indra::write_file_str(p, body)) send_json(fd, 200, "{\"ok\":true}");
        else send_json(fd, 500, "{\"error\":\"Write failed\"}");
    } else if (path == "/api/fs/mkdir" && method == "POST") {
        std::string p = indra::normalize_fs_path(indra::json_get_string(body, "path"));
        std::error_code ec;
        if (std::filesystem::create_directories(p, ec)) send_json(fd, 200, "{\"ok\":true}");
        else send_json(fd, 500, "{\"error\":\"mkdir failed\"}");
    } else if (path == "/api/fs/rename" && method == "POST") {
        std::string oldp = indra::normalize_fs_path(indra::json_get_string(body, "old"));
        std::string newp = indra::normalize_fs_path(indra::json_get_string(body, "path"));
        std::error_code ec;
        std::filesystem::rename(oldp, newp, ec);
        if (!ec) send_json(fd, 200, "{\"ok\":true}");
        else send_json(fd, 500, "{\"error\":\"rename failed\"}");
    } else if (path == "/api/fs/delete" && method == "POST") {
        std::string p = indra::normalize_fs_path(indra::json_get_string(body, "path"));
        if (p == "/") {
            send_json(fd, 400, "{\"error\":\"Refusing to delete /\"}");
        } else {
            std::error_code ec;
            std::filesystem::remove_all(p, ec);
            if (!ec) send_json(fd, 200, "{\"ok\":true}");
            else send_json(fd, 500, "{\"error\":\"delete failed\"}");
        }
    } else if (path == "/api/gpio") {
        send_json(fd, 200, indra::gpio_json());
    } else if (path == "/api/gpio/release_all" && method == "POST") {
        indra::gpio_cleanup();
        send_json(fd, 200, "{\"ok\":true}");
    } else if (path == "/api/gpio/set" && method == "POST") {
        std::string chip = indra::json_get_string(body, "chip");
        std::string mode = indra::json_get_string(body, "mode");
        int line = indra::json_get_int(body, "line", -1);
        int val = indra::json_get_int(body, "value", 0);
        std::string err;
        if (indra::gpio_set_line(chip, line, mode, val, err)) {
            send_json(fd, 200, "{\"ok\":true}");
        } else {
            send_json(fd, 400, "{\"error\":\"" + indra::json_escape(err) + "\"}");
        }
    } else if (path == "/api/audio") {
        send_json(fd, 200, indra::audio_json());
    } else if (path == "/api/audio/volume" && method == "POST") {
        std::string cur = indra::audio_json();
        std::string ctrl = indra::json_get_string(cur, "active_control");
        if (ctrl.empty()) ctrl = "Master";
        int rc = 0;
        if (body.find("\"mute\"") != std::string::npos) {
            int m = indra::json_get_int(body, "mute", 0);
            indra::run_argv({"amixer", "sset", ctrl, m ? "mute" : "unmute"}, &rc);
        } else {
            int vol = std::max(0, std::min(100, indra::json_get_int(body, "volume", 50)));
            indra::run_argv({"amixer", "sset", ctrl, std::to_string(vol) + "%"}, &rc);
        }
        send_json(fd, rc == 0 ? 200 : 500, rc == 0 ? "{\"ok\":true}" : "{\"error\":\"amixer failed\"}");
    } else if (path == "/api/audio/output" && method == "POST") {
        int rt = std::max(0, std::min(2, indra::json_get_int(body, "route", 0)));
        int rc = 0;
        indra::run_argv({"amixer", "cset", "numid=3", std::to_string(rt)}, &rc);
        send_json(fd, rc == 0 ? 200 : 500, rc == 0 ? "{\"ok\":true}" : "{\"error\":\"route unavailable\"}");
    } else if (path == "/api/power" && method == "POST") {
        std::string act = indra::json_get_string(body, "action");
        if (act != "reboot" && act != "poweroff") {
            send_json(fd, 400, "{\"error\":\"Invalid action\"}");
        } else {
            send_json(fd, 200, "{\"ok\":true}");
            pid_t p = fork();
            if (p == 0) {
                sleep(1);
                sync();
                if (act == "reboot") execl("/sbin/reboot", "reboot", nullptr);
                else execl("/sbin/poweroff", "poweroff", nullptr);
                _exit(0);
            }
        }
    } else {
        send_json(fd, 404, "{\"error\":\"Not found\"}");
    }
    close(fd);
}

}  // namespace

int main(int argc, char** argv) {
    int port = 80;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string k = argv[i];
        if (k == "--port") port = std::atoi(argv[i + 1]);
        else if (k == "--pin-file") g_pin_file = argv[i + 1];
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) return 1;
    int yes = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        perror("bind");
        close(srv);
        return 1;
    }
    if (listen(srv, 64) != 0) {
        perror("listen");
        close(srv);
        return 1;
    }

    while (g_running) {
        pollfd pfd{srv, POLLIN, 0};
        int r = poll(&pfd, 1, 1000);
        if (r <= 0) continue;
        int cfd = accept(srv, nullptr, nullptr);
        if (cfd >= 0) {
            std::thread(handle_client, cfd).detach();
        }
    }

    close(srv);
    indra::gpio_cleanup();
    return 0;
}
