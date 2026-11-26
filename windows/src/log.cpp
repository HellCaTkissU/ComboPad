#include "log.h"

#include <share.h>

#include <windows.h>
#include <shlobj.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace logx {
namespace {
std::mutex g_mu;
FILE* g_file = nullptr;
bool g_console = false;
std::wstring g_path;
}  // namespace

std::string toUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring fromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

void init(bool console) {
    g_console = console;
    PWSTR base = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) {
        std::wstring dir = std::wstring(base) + L"\\ComboPad";
        CoTaskMemFree(base);
        CreateDirectoryW(dir.c_str(), nullptr);
        g_path = dir + L"\\combopad.log";
        // Читать журнал (Блокнот, «Открыть журнал») можно, пока программа работает.
        g_file = _wfsopen(g_path.c_str(), L"wb", _SH_DENYWR);
    }
}

const std::wstring& path() { return g_path; }

void write(const char* fmt, ...) {
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[2200];
    snprintf(line, sizeof line, "%02d:%02d:%02d.%03d  %s\r\n", st.wHour, st.wMinute, st.wSecond,
             st.wMilliseconds, msg);

    std::lock_guard<std::mutex> lk(g_mu);
    if (g_file) {
        fputs(line, g_file);
        fflush(g_file);
    }
    if (g_console) {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        if (h && h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            if (GetFileType(h) == FILE_TYPE_CHAR) {
                std::wstring w = fromUtf8(line);
                WriteConsoleW(h, w.c_str(), static_cast<DWORD>(w.size()), &written, nullptr);
            } else {
                WriteFile(h, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
            }
        }
    }
    OutputDebugStringA(line);
}

}  // namespace logx
