#pragma once
// Язык программы на ПК: русский или английский.
//
// Надписи пишутся парой прямо в коде: tr("Русский текст", "English text").
// Настройка «system» — как в Windows: русский, если в языках интерфейса Windows русский стоит
// раньше английского, иначе английский.
//
// Что уходит на iPad (ошибки видео, названия мониторов, причины отказа), остаётся по-русски:
// iPad сам переводит это на свой язык (ipad/ComboPad/Language.swift, L10n.fromPC).
// Журнал тоже пишется по-русски.

#include <string>

namespace lang {

enum class Setting { System, Ru, En };

void set(Setting s);
Setting setting();
const char* settingCode();             // "system" | "ru" | "en"
bool parseSetting(const std::string& code, Setting& out);
bool english();                        // язык надписей сейчас английский
const char* code();                    // "ru" | "en"
bool systemPrefersRussian();           // язык интерфейса Windows

// Сообщение, написанное для iPad по-русски (второй монитор, захват экрана, кодировщик), —
// на языке программы. По-русски возвращается как есть; по-английски заменяются известные фразы.
std::string fromRu(const std::string& ru);

}  // namespace lang

inline const char* tr(const char* ru, const char* en) { return lang::english() ? en : ru; }
inline const wchar_t* tr(const wchar_t* ru, const wchar_t* en) { return lang::english() ? en : ru; }
inline std::string tr(const std::string& ru, const std::string& en) { return lang::english() ? en : ru; }
inline std::wstring tr(const std::wstring& ru, const std::wstring& en) { return lang::english() ? en : ru; }
