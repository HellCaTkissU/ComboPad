#pragma once
// Захват экрана одного монитора.
// Основной способ — Desktop Duplication (быстро, отдаёт только изменения, без курсора).
// Запасной — GDI (работает везде, но медленнее).

#include <d3d11.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include <string>
#include <vector>

#include "convert.h"

class ScreenCapture {
public:
    enum class Result { Frame, NoChange, Lost, Error };

    // Для проверок без доступа к экрану: вместо экрана — движущаяся тестовая картинка.
    static inline bool useTestPattern = false;

    ~ScreenCapture() { close(); }

    // device — имя монитора (\\.\DISPLAY1), rc — его прямоугольник на рабочем столе.
    bool open(const std::wstring& device, const RECT& rc, bool allowDuplication, std::string& err);
    void close();

    // Ждёт новый кадр не дольше timeoutMs. При Frame — image() содержит свежую картинку.
    Result next(int timeoutMs);

    BgraImage image() const;
    Rotation rotation() const { return rot_; }
    const char* method() const {
        return pattern_ ? "Тестовая картинка" : (gdi_ ? "GDI" : "Desktop Duplication");
    }
    bool isOpen() const { return open_; }
    // true — next() может ждать изменения экрана (Desktop Duplication); иначе кадр берётся сразу.
    bool waitsForChanges() const { return open_ && !gdi_ && !pattern_; }

private:
    bool openDuplication(std::string& err);
    bool openGdi(std::string& err);
    Result nextDuplication(int timeoutMs);
    Result nextGdi(int timeoutMs);
    void unmap();

    std::wstring device_;
    RECT rc_{};
    bool open_ = false;
    bool gdi_ = false;
    Rotation rot_ = Rotation::R0;

    // Desktop Duplication
    Microsoft::WRL::ComPtr<ID3D11Device> dev_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx_;
    Microsoft::WRL::ComPtr<IDXGIOutputDuplication> dupl_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging_;
    D3D11_MAPPED_SUBRESOURCE map_{};
    bool mapped_ = false;
    bool haveFrame_ = false;
    int texW_ = 0;
    int texH_ = 0;

    // GDI
    HDC screenDc_ = nullptr;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint8_t* dibBits_ = nullptr;
    std::vector<uint8_t> prev_;
    int gdiW_ = 0;
    int gdiH_ = 0;

    // Тестовая картинка
    bool pattern_ = false;
    int patternFrame_ = 0;
};
