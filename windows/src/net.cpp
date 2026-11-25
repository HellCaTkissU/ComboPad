#include "net.h"

#include <windows.h>

namespace net {

bool startup() {
    WSADATA w;
    return WSAStartup(MAKEWORD(2, 2), &w) == 0;
}

static timeval toTimeval(int ms) {
    if (ms < 0) ms = 0;
    timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return tv;
}

SOCKET connectTcp(const std::string& host, uint16_t port, int timeoutMs, std::string& err) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = nullptr;
    std::string portStr = std::to_string(port);
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0) {
        err = "адрес не найден: " + host;
        return INVALID_SOCKET;
    }

    SOCKET result = INVALID_SOCKET;
    for (addrinfo* ai = res; ai && result == INVALID_SOCKET; ai = ai->ai_next) {
        SOCKET s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        u_long nonBlocking = 1;
        ioctlsocket(s, FIONBIO, &nonBlocking);

        bool ok = false;
        if (connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen)) == 0) {
            ok = true;
        } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set wf, ef;
            FD_ZERO(&wf);
            FD_ZERO(&ef);
            FD_SET(s, &wf);
            FD_SET(s, &ef);
            timeval tv = toTimeval(timeoutMs);
            if (select(0, nullptr, &wf, &ef, &tv) > 0 && FD_ISSET(s, &wf)) {
                int soErr = 0;
                int len = sizeof soErr;
                getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soErr), &len);
                ok = soErr == 0;
                if (!ok) err = "соединение отклонено (код " + std::to_string(soErr) + ")";
            } else {
                err = "нет ответа или соединение отклонено";
            }
        } else {
            err = "ошибка connect " + std::to_string(WSAGetLastError());
        }

        if (ok) {
            nonBlocking = 0;
            ioctlsocket(s, FIONBIO, &nonBlocking);
            result = s;
        } else {
            closesocket(s);
        }
    }
    freeaddrinfo(res);
    return result;
}

bool sendAll(SOCKET s, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    while (len > 0) {
        int chunk = len > (1u << 30) ? (1 << 30) : static_cast<int>(len);
        int n = send(s, p, chunk, 0);
        if (n == SOCKET_ERROR || n == 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

int recvSome(SOCKET s, void* buf, size_t len, int timeoutMs) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(s, &rf);
    timeval tv = toTimeval(timeoutMs);
    int r = select(0, &rf, nullptr, nullptr, &tv);
    if (r == 0) return -2;
    if (r < 0) return -1;
    int n = recv(s, static_cast<char*>(buf), static_cast<int>(len), 0);
    if (n == 0) return 0;
    if (n < 0) return -1;
    return n;
}

bool recvExact(SOCKET s, void* data, size_t len, int timeoutMs) {
    char* p = static_cast<char*>(data);
    ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    while (len > 0) {
        ULONGLONG now = GetTickCount64();
        if (now >= deadline) return false;
        int n = recvSome(s, p, len, static_cast<int>(deadline - now));
        if (n <= 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

int waitReadable(SOCKET s, int timeoutMs) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(s, &rf);
    timeval tv = toTimeval(timeoutMs);
    const int r = select(0, &rf, nullptr, nullptr, &tv);
    return r < 0 ? -1 : (r > 0 ? 1 : 0);
}

void setNoDelay(SOCKET s) {
    BOOL on = TRUE;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
}

void closeSocket(SOCKET& s) {
    if (s != INVALID_SOCKET) {
        shutdown(s, SD_BOTH);
        closesocket(s);
        s = INVALID_SOCKET;
    }
}

}  // namespace net
