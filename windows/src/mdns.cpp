#include "mdns.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace mdns {
namespace {

constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypePtr = 12;
constexpr uint16_t kTypeSrv = 33;
constexpr uint16_t kTypeTxt = 16;

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

// Имя DNS со сжатием (ссылки 0xC0). false — повреждённые данные.
bool readName(const uint8_t* msg, size_t len, size_t& pos, std::string& out) {
    out.clear();
    size_t p = pos;
    bool jumped = false;
    int hops = 0;
    while (true) {
        if (p >= len) return false;
        const uint8_t l = msg[p];
        if (l == 0) {
            if (!jumped) pos = p + 1;
            return true;
        }
        if ((l & 0xC0) == 0xC0) {
            if (p + 1 >= len || ++hops > 16) return false;
            const size_t target = static_cast<size_t>(((l & 0x3F) << 8) | msg[p + 1]);
            if (!jumped) pos = p + 2;
            jumped = true;
            p = target;
            continue;
        }
        if (p + 1 + l > len) return false;
        if (!out.empty()) out.push_back('.');
        out.append(reinterpret_cast<const char*>(msg + p + 1), l);
        p += 1 + l;
    }
}

std::vector<uint8_t> buildQuery(const std::string& name, uint16_t type) {
    std::vector<uint8_t> q = {0x12, 0x34, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};  // id, flags, 1 вопрос
    size_t start = 0;
    while (start < name.size()) {
        size_t dot = name.find('.', start);
        if (dot == std::string::npos) dot = name.size();
        const size_t l = dot - start;
        q.push_back(static_cast<uint8_t>(l));
        q.insert(q.end(), name.begin() + static_cast<std::ptrdiff_t>(start),
                 name.begin() + static_cast<std::ptrdiff_t>(dot));
        start = dot + 1;
    }
    q.push_back(0);
    q.push_back(static_cast<uint8_t>(type >> 8));
    q.push_back(static_cast<uint8_t>(type));
    q.push_back(0);
    q.push_back(1);  // класс IN
    return q;
}

struct Records {
    std::vector<std::string> ptr;                              // экземпляры службы
    std::map<std::string, std::pair<std::string, uint16_t>> srv;  // экземпляр -> (хост, порт)
    std::map<std::string, std::string> a;                       // хост -> IPv4
    std::map<std::string, std::map<std::string, std::string>> txt;  // экземпляр -> ключ=значение
};

void collect(const uint8_t* msg, size_t len, Records& r) {
    if (len < 12) return;
    const uint16_t qd = rd16(msg + 4);
    const int rrCount = rd16(msg + 6) + rd16(msg + 8) + rd16(msg + 10);
    size_t pos = 12;
    std::string name;
    for (int i = 0; i < qd; ++i) {
        if (!readName(msg, len, pos, name) || pos + 4 > len) return;
        pos += 4;
    }
    for (int i = 0; i < rrCount; ++i) {
        if (!readName(msg, len, pos, name) || pos + 10 > len) return;
        const uint16_t type = rd16(msg + pos);
        const uint16_t rdlen = rd16(msg + pos + 8);
        pos += 10;
        if (pos + rdlen > len) return;
        const size_t rdata = pos;
        if (type == kTypePtr) {
            size_t p = rdata;
            std::string target;
            if (readName(msg, len, p, target)) r.ptr.push_back(lower(target));
        } else if (type == kTypeSrv && rdlen >= 7) {
            const uint16_t port = rd16(msg + rdata + 4);
            size_t p = rdata + 6;
            std::string target;
            if (readName(msg, len, p, target)) r.srv[lower(name)] = {lower(target), port};
        } else if (type == kTypeTxt) {
            // Строки «ключ=значение», каждая с байтом длины впереди.
            auto& kv = r.txt[lower(name)];
            size_t p = rdata;
            while (p < rdata + rdlen) {
                const size_t l = msg[p];
                if (p + 1 + l > rdata + rdlen) break;
                const std::string item(reinterpret_cast<const char*>(msg + p + 1), l);
                const size_t eq = item.find('=');
                if (eq != std::string::npos && eq > 0) {
                    std::string key = item.substr(0, eq);
                    for (auto& c : key) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
                    kv[key] = item.substr(eq + 1);
                }
                p += 1 + l;
            }
        } else if (type == kTypeA && rdlen == 4) {
            char ip[32];
            snprintf(ip, sizeof ip, "%u.%u.%u.%u", msg[rdata], msg[rdata + 1], msg[rdata + 2], msg[rdata + 3]);
            r.a[lower(name)] = ip;
        }
        pos += rdlen;
    }
}

void resolve(const Records& r, std::vector<Service>& found) {
    for (const std::string& inst : r.ptr) {
        auto s = r.srv.find(inst);
        if (s == r.srv.end()) continue;
        auto a = r.a.find(s->second.first);
        Service svc;
        svc.instance = inst.substr(0, inst.find('.'));
        svc.host = s->second.first;
        svc.port = s->second.second;
        if (a != r.a.end()) svc.ipv4 = a->second;
        auto t = r.txt.find(inst);
        if (t != r.txt.end()) svc.txt = t->second;
        const bool dup = std::any_of(found.begin(), found.end(), [&](const Service& f) {
            return f.host == svc.host && f.port == svc.port;
        });
        if (!dup) found.push_back(svc);
    }
}

}  // namespace

void parseResponse(const uint8_t* msg, size_t len, std::vector<Service>& found) {
    Records r;
    collect(msg, len, r);
    resolve(r, found);
}

std::vector<Service> browse(const std::string& serviceType, int timeoutMs, uint16_t testPort) {
    std::vector<Service> found;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return found;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    bind(s, reinterpret_cast<sockaddr*>(&local), sizeof local);  // любой свободный порт (не 5353)
    DWORD ttl = 255;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, reinterpret_cast<const char*>(&ttl), sizeof ttl);

    sockaddr_in to{};
    to.sin_family = AF_INET;
    if (testPort) {
        to.sin_port = htons(testPort);
        inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    } else {
        to.sin_port = htons(5353);
        inet_pton(AF_INET, "224.0.0.251", &to.sin_addr);
    }

    Records all;
    const std::vector<uint8_t> q = buildQuery(serviceType, kTypePtr);
    sendto(s, reinterpret_cast<const char*>(q.data()), static_cast<int>(q.size()), 0,
           reinterpret_cast<sockaddr*>(&to), sizeof to);

    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    uint8_t buf[9000];
    std::set<std::string> asked;  // дополнительные запросы — каждый не больше одного раза
    auto ask = [&](const std::string& name, uint16_t type) {
        if (!asked.insert(name + "#" + std::to_string(type)).second) return;
        const std::vector<uint8_t> qx = buildQuery(name, type);
        sendto(s, reinterpret_cast<const char*>(qx.data()), static_cast<int>(qx.size()), 0,
               reinterpret_cast<sockaddr*>(&to), sizeof to);
    };
    while (GetTickCount64() < deadline) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(s, &rf);
        const ULONGLONG left = deadline - GetTickCount64();
        timeval tv{static_cast<long>(left / 1000), static_cast<long>((left % 1000) * 1000)};
        if (select(0, &rf, nullptr, nullptr, &tv) <= 0) break;
        const int n = recv(s, reinterpret_cast<char*>(buf), sizeof buf, 0);
        if (n <= 0) continue;
        collect(buf, static_cast<size_t>(n), all);
        // Чего-то не пришло вместе с ответом (адреса, порта, TXT) — спросим отдельно.
        for (const std::string& inst : all.ptr) {
            if (all.srv.find(inst) == all.srv.end()) ask(inst, kTypeSrv);
            if (all.txt.find(inst) == all.txt.end()) ask(inst, kTypeTxt);
        }
        for (const auto& srv : all.srv)
            if (all.a.find(srv.second.first) == all.a.end()) ask(srv.second.first, kTypeA);
    }
    closesocket(s);
    resolve(all, found);
    found.erase(std::remove_if(found.begin(), found.end(), [](const Service& f) { return f.ipv4.empty(); }),
                found.end());
    return found;
}

}  // namespace mdns
