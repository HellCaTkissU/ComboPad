#pragma once
// Страница HTML внутри окна программы на движке WebView2 (Edge, встроен в Windows 10/11).
//
// SDK WebView2 не нужен: нужные методы COM вызываются по номерам в таблице методов
// (порядок — из WebView2.h), а загрузчик WebView2Loader.dll лежит в ресурсах ComboPad.exe
// и при первом запуске распаковывается в папку данных программы.
// Всё — только из потока окна (WebView2 требует однопоточную квартиру COM).

#include <windows.h>
#include <unknwn.h>

#include <functional>
#include <string>

class WebView {
public:
    using MessageFn = std::function<void(const std::string& utf8)>;
    using ReadyFn = std::function<void(bool ok, const std::string& error)>;

    WebView() = default;
    WebView(const WebView&) = delete;
    WebView& operator=(const WebView&) = delete;
    ~WebView() { destroy(); }

    // Начать создание. onReady вызывается позже (в потоке окна), когда страница загружена,
    // или с текстом ошибки. false — создание не началось (ошибка уже передана в onReady).
    bool create(HWND parent, const std::wstring& dataDir, const std::wstring& html, bool dark, MessageFn onMessage,
                ReadyFn onReady);
    void destroy();

    bool ready() const { return ready_; }
    void resize();           // занять всё окно-родителя (WM_SIZE)
    void parentMoved();      // окно сдвинули (WM_MOVE)
    void focus();
    void setVisible(bool visible);
    void setDark(bool dark);  // цвет фона до отрисовки страницы
    void post(const std::string& utf8Json);  // в странице — событие message у window.chrome.webview
    // Снимок страницы в PNG (для проверок). done(true) — файл записан.
    void capture(const std::wstring& pngPath, std::function<void(bool)> done);

    // Версия установленного движка WebView2 ("" — не установлен или нет загрузчика).
    static std::wstring runtimeVersion(const std::wstring& dataDir);

private:
    HWND parent_ = nullptr;
    IUnknown* env_ = nullptr;
    IUnknown* controller_ = nullptr;
    IUnknown* view_ = nullptr;
    bool ready_ = false;
    MessageFn onMessage_;
    ReadyFn onReady_;
    std::wstring html_;
    bool dark_ = false;
};
