#pragma once
// Обновления: последний выпуск ComboPad на GitHub, загрузка установщика с проверкой SHA-256.

#include <functional>
#include <string>

namespace updater {

constexpr char kRepo[] = "HellCaTkissU/ComboPad";

struct Release {
    std::string version;   // "1.3.0"
    std::string setupUrl;  // ComboPad-Setup-1.3.0.exe
    std::string shaUrl;    // ComboPad-Setup-1.3.0.exe.sha256
    std::string pageUrl;   // страница выпуска
};

// Последний выпуск. false — не удалось узнать (err — почему).
bool latest(Release& out, std::string& err);

// Скачать установщик выпуска в файл и сверить его SHA-256 с файлом .sha256 из выпуска.
bool downloadSetup(const Release& r, const std::wstring& path, const std::function<void(int percent)>& progress,
                   std::string& err);

// -1, 0, 1 — сравнение версий вида 1.2.10.
int compareVersions(const std::string& a, const std::string& b);

}  // namespace updater
