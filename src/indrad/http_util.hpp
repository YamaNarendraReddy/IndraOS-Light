// SPDX-License-Identifier: GPL-2.0-only
// Copyright (C) 2026 Yama Narendra Reddy

#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace indra {

inline std::string trim(std::string_view sv) {
    size_t b = 0;
    while (b < sv.size() && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    size_t e = sv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

inline std::string to_lower(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

inline std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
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
        }
    }
    return out;
}

inline std::string url_decode(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() &&
            std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return c - 'A' + 10;
            };
            out.push_back(static_cast<char>((hex(s[i + 1]) << 4) | hex(s[i + 2])));
            i += 2;
        } else if (s[i] == '+') {
            out.push_back(' ');
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

inline std::map<std::string, std::string> parse_query(std::string_view q) {
    std::map<std::string, std::string> res;
    size_t pos = 0;
    while (pos < q.size()) {
        size_t amp = q.find('&', pos);
        if (amp == std::string_view::npos) amp = q.size();
        auto part = q.substr(pos, amp - pos);
        size_t eq = part.find('=');
        if (eq != std::string_view::npos) {
            res[url_decode(part.substr(0, eq))] = url_decode(part.substr(eq + 1));
        } else if (!part.empty()) {
            res[url_decode(part)] = "";
        }
        pos = amp + 1;
    }
    return res;
}

inline bool read_file_str(const std::string& path, std::string& out, size_t max_bytes = 2 * 1024 * 1024) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream ss;
    char buf[8192];
    size_t total = 0;
    while (ifs.read(buf, sizeof(buf)) || ifs.gcount() > 0) {
        size_t n = static_cast<size_t>(ifs.gcount());
        if (total + n > max_bytes) n = max_bytes - total;
        ss.write(buf, static_cast<std::streamsize>(n));
        total += n;
        if (total >= max_bytes || ifs.eof()) break;
    }
    out = ss.str();
    return true;
}

inline bool write_file_str(const std::string& path, std::string_view data) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    return ofs.good();
}

// Execute a command directly via execvp (no shell) and capture stdout.
inline std::string run_argv(const std::vector<std::string>& argv, int* exit_code = nullptr) {
    if (argv.empty()) {
        if (exit_code) *exit_code = -1;
        return {};
    }
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        if (exit_code) *exit_code = -1;
        return {};
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        if (exit_code) *exit_code = -1;
        return {};
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pipefd[1]);
        std::vector<char*> cargv;
        cargv.reserve(argv.size() + 1);
        for (const auto& s : argv) cargv.push_back(const_cast<char*>(s.c_str()));
        cargv.push_back(nullptr);
        execvp(cargv[0], cargv.data());
        _exit(127);
    }
    close(pipefd[1]);
    std::string output;
    char buf[4096];
    ssize_t n;
    while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
        output.append(buf, static_cast<size_t>(n));
        if (output.size() > 512 * 1024) break;
    }
    close(pipefd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    if (exit_code) {
        *exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
    return output;
}

// Simple JSON string field extractor for flat JSON objects.
inline std::string json_get_string(std::string_view json, std::string_view key) {
    std::string pat = "\"" + std::string(key) + "\"";
    size_t k = json.find(pat);
    if (k == std::string_view::npos) return {};
    size_t c = json.find(':', k + pat.size());
    if (c == std::string_view::npos) return {};
    size_t i = c + 1;
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
    if (i >= json.size() || json[i] != '"') return {};
    ++i;
    std::string out;
    while (i < json.size()) {
        char ch = json[i++];
        if (ch == '"') break;
        if (ch == '\\' && i < json.size()) {
            char esc = json[i++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                default:   out.push_back(esc); break;
            }
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

inline int json_get_int(std::string_view json, std::string_view key, int fallback = 0) {
    std::string pat = "\"" + std::string(key) + "\"";
    size_t k = json.find(pat);
    if (k == std::string_view::npos) return fallback;
    size_t c = json.find(':', k + pat.size());
    if (c == std::string_view::npos) return fallback;
    size_t i = c + 1;
    while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) ++i;
    if (i >= json.size()) return fallback;
    if (json[i] == '"') ++i;
    std::string tmp(json.substr(i));
    char* end = nullptr;
    long v = std::strtol(tmp.c_str(), &end, 10);
    if (end && end != tmp.c_str()) return static_cast<int>(v);
    return fallback;
}

}  // namespace indra
