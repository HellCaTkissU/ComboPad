#include "updater.h"

#include <windows.h>
#include <winhttp.h>

#include <cctype>
#include <vector>

#include "crypto.h"
#include "json.h"
#include "lang.h"
#include "log.h"

namespace updater {

namespace {

struct Handle {
    HINTERNET h = nullptr;
    explicit Handle(HINTERNET x = nullptr) : h(x) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

std::string lastError(const char* what) {
    return std::string(what) + tr(" (код ", " (code ") + std::to_string(GetLastError()) + ")";
}

// GET по HTTPS (с переходами по редиректам). Тело — в sink частями; total — размер, если известен.
bool get(const std::string& url, const char* accept,
         const std::function<bool(const char* data, size_t n, uint64_t done, uint64_t total)>& sink, std::string& err) {
    const std::wstring wurl = logx::fromUtf8(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    wchar_t extra[2048] = {};
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        err = tr("неверный адрес", "invalid address");
        return false;
    }
    Handle session(WinHttpOpen(L"ComboPad-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.h) {
        err = lastError(tr("нет доступа к сети", "no network access"));
        return false;
    }
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    Handle conn(WinHttpConnect(session.h, host, uc.nPort, 0));
    if (!conn.h) {
        err = lastError(tr("нет соединения", "no connection"));
        return false;
    }
    const std::wstring object = std::wstring(path) + extra;
    Handle req(WinHttpOpenRequest(conn.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                  WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!req.h) {
        err = lastError(tr("ошибка запроса", "request failed"));
        return false;
    }
    std::wstring headers = L"Accept: " + logx::fromUtf8(accept) + L"\r\n";
    if (!WinHttpSendRequest(req.h, headers.c_str(), static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        err = lastError(tr("сервер не отвечает", "the server does not respond"));
        return false;
    }
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        err = status == 404   ? std::string(tr("выпусков пока нет", "no releases yet"))
              : status == 403 ? std::string(tr("GitHub временно ограничил запросы", "GitHub is temporarily limiting requests"))
                              : tr("ответ сервера ", "server response ") + std::to_string(status);
        return false;
    }
    uint64_t total = 0;
    wchar_t lenBuf[32] = {};
    DWORD lenSize = sizeof lenBuf;
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSize,
                            WINHTTP_NO_HEADER_INDEX))
        total = _wcstoui64(lenBuf, nullptr, 10);
    std::vector<char> buf(64 * 1024);
    uint64_t done = 0;
    while (true) {
        DWORD got = 0;
        if (!WinHttpReadData(req.h, buf.data(), static_cast<DWORD>(buf.size()), &got)) {
            err = lastError(tr("загрузка прервалась", "the download was interrupted"));
            return false;
        }
        if (got == 0) break;
        done += got;
        if (!sink(buf.data(), got, done, total)) {
            err = tr("загрузка прервана", "the download was cancelled");
            return false;
        }
    }
    if (total && done != total) {
        err = tr("файл скачался не полностью", "the file did not download completely");
        return false;
    }
    return true;
}

bool getText(const std::string& url, const char* accept, std::string& body, std::string& err) {
    body.clear();
    return get(url, accept, [&](const char* d, size_t n, uint64_t, uint64_t) {
        body.append(d, n);
        return body.size() < (8u << 20);
    }, err);
}

std::string hex(const crypto::Bytes& b) {
    static const char* k = "0123456789abcdef";
    std::string s;
    for (uint8_t x : b) {
        s += k[x >> 4];
        s += k[x & 15];
    }
    return s;
}

}  // namespace

int compareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        long x = 0, y = 0;
        while (i < a.size() && isdigit(static_cast<unsigned char>(a[i]))) x = x * 10 + (a[i++] - '0');
        while (j < b.size() && isdigit(static_cast<unsigned char>(b[j]))) y = y * 10 + (b[j++] - '0');
        if (x != y) return x < y ? -1 : 1;
        while (i < a.size() && !isdigit(static_cast<unsigned char>(a[i]))) ++i;
        while (j < b.size() && !isdigit(static_cast<unsigned char>(b[j]))) ++j;
    }
    return 0;
}

bool latest(Release& out, std::string& err) {
    std::string body;
    if (!getText(std::string("https://api.github.com/repos/") + kRepo + "/releases/latest",
                 "application/vnd.github+json", body, err))
        return false;
    json::Value v;
    if (!json::parse(body, v)) {
        err = tr("непонятный ответ GitHub", "unexpected response from GitHub");
        return false;
    }
    std::string tag = v["tag_name"].str();
    if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) tag.erase(0, 1);
    if (tag.empty()) {
        err = tr("у выпуска нет номера версии", "the release has no version number");
        return false;
    }
    out = Release{};
    out.version = tag;
    out.pageUrl = v["html_url"].str();
    const std::string setupName = "ComboPad-Setup-" + tag + ".exe";
    const json::Value& assets = v["assets"];
    for (size_t i = 0; i < assets.size(); ++i) {
        const std::string name = assets.at(i)["name"].str();
        const std::string url = assets.at(i)["browser_download_url"].str();
        if (name == setupName) out.setupUrl = url;
        if (name == setupName + ".sha256") out.shaUrl = url;
    }
    return true;
}

bool downloadSetup(const Release& r, const std::wstring& path, const std::function<void(int)>& progress,
                   std::string& err) {
    if (r.setupUrl.empty() || r.shaUrl.empty()) {
        err = tr("в выпуске нет установщика", "the release has no installer");
        return false;
    }
    std::string shaText;
    if (!getText(r.shaUrl, "application/octet-stream", shaText, err)) return false;
    std::string expected;
    for (char c : shaText) {
        if (isxdigit(static_cast<unsigned char>(c))) expected += static_cast<char>(tolower(static_cast<unsigned char>(c)));
        else if (!expected.empty()) break;
    }
    if (expected.size() != 64) {
        err = tr("в выпуске нет контрольной суммы", "the release has no checksum");
        return false;
    }

    const std::wstring tmp = path + L".part";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        err = lastError(tr("не удалось создать файл", "could not create the file"));
        return false;
    }
    crypto::Bytes all;
    int lastPct = -1;
    const bool ok = get(r.setupUrl, "application/octet-stream", [&](const char* d, size_t n, uint64_t done, uint64_t total) {
        DWORD put = 0;
        if (!WriteFile(f, d, static_cast<DWORD>(n), &put, nullptr) || put != n) return false;
        all.insert(all.end(), d, d + n);
        const int pct = total ? static_cast<int>(done * 100 / total) : -1;
        if (pct != lastPct && progress) progress(pct);
        lastPct = pct;
        return all.size() < (256u << 20);
    }, err);
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (hex(crypto::sha256(all)) != expected) {
        DeleteFileW(tmp.c_str());
        err = tr("контрольная сумма не совпала — файл повреждён", "checksum mismatch — the file is damaged");
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        err = lastError(tr("не удалось сохранить установщик", "could not save the installer"));
        return false;
    }
    return true;
}

}  // namespace updater
