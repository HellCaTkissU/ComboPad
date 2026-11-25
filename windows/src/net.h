#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdint>
#include <string>

namespace net {

bool startup();

// Подключение с таймаутом. INVALID_SOCKET при ошибке (причина — в err).
SOCKET connectTcp(const std::string& host, uint16_t port, int timeoutMs, std::string& err);

bool sendAll(SOCKET s, const void* data, size_t len);

// Ровно len байт за timeoutMs. false — таймаут, ошибка или соединение закрыто.
bool recvExact(SOCKET s, void* data, size_t len, int timeoutMs);

// Сколько пришло (>0), 0 — соединение закрыто, -1 — ошибка, -2 — таймаут.
int recvSome(SOCKET s, void* buf, size_t len, int timeoutMs);

// Есть ли что читать: 1 — да, 0 — таймаут, -1 — ошибка.
int waitReadable(SOCKET s, int timeoutMs);

void setNoDelay(SOCKET s);
void closeSocket(SOCKET& s);

}  // namespace net
