#pragma once
// Поиск iPad в сети Wi-Fi через Bonjour (mDNS). iPad объявляет службу «_combopad._tcp».
// Используется «одноразовый» запрос (legacy unicast): ответ приходит прямо нам,
// поэтому не нужно занимать порт 5353, который в Windows уже занят системной службой.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mdns {

struct Service {
    std::string instance;  // «iPad»
    std::string host;      // «iPad-of-....local»
    std::string ipv4;
    uint16_t port = 0;
    std::map<std::string, std::string> txt;  // запись TXT: «id» — id iPad, «pair» — ждёт ли привязки
};

// serviceType — «_combopad._tcp.local». testPort != 0 — запрос на 127.0.0.1:testPort (для проверок).
std::vector<Service> browse(const std::string& serviceType, int timeoutMs, uint16_t testPort = 0);

// Разбор ответа (вынесен отдельно для проверок).
void parseResponse(const uint8_t* msg, size_t len, std::vector<Service>& found);

}  // namespace mdns
