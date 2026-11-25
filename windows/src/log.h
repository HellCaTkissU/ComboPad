#pragma once
#include <string>

namespace logx {

// Журнал пишется в %LOCALAPPDATA%\ComboPad\combopad.log (и в консоль при --console).
void init(bool console);
void write(const char* fmt, ...);
const std::wstring& path();

std::string toUtf8(const std::wstring& w);
std::wstring fromUtf8(const std::string& s);

}  // namespace logx

#define LOG(...) ::logx::write(__VA_ARGS__)
