#include "capture.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "log.h"

using Microsoft::WRL::ComPtr;

namespace {

std::string hrText(HRESULT hr) {
    char buf[32];
    snprintf(buf, sizeof buf, "0x%08lX", static_cast<unsigned long>(hr));
    return buf;
}

}  // namespace

bool ScreenCapture::open(const std::wstring& device, const RECT& rc, bool allowDuplication, std::string& err) {
    close();
    device_ = device;
    rc_ = rc;
    if (useTestPattern) {
        gdiW_ = rc.right - rc.left;
        gdiH_ = rc.bottom - rc.top;
        prev_.assign(static_cast<size_t>(gdiW_) * gdiH_ * 4, 0);
        pattern_ = true;
        open_ = true;
        return gdiW_ > 0 && gdiH_ > 0;
    }
    std::string ddaErr;
    if (allowDuplication && openDuplication(ddaErr)) {
        open_ = true;
        return true;
    }
    if (allowDuplication) LOG("Захват: Desktop Duplication недоступен (%s) — используем GDI", ddaErr.c_str());
    if (openGdi(err)) {
        open_ = true;
        return true;
    }
    return false;
}

void ScreenCapture::close() {
    unmap();
    staging_.Reset();
    dupl_.Reset();
    ctx_.Reset();
    dev_.Reset();
    haveFrame_ = false;
    if (memDc_) {
        if (oldBmp_) SelectObject(memDc_, oldBmp_);
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
    }
    if (screenDc_) {
        ReleaseDC(nullptr, screenDc_);
        screenDc_ = nullptr;
    }
    oldBmp_ = nullptr;
    dibBits_ = nullptr;
    prev_.clear();
    open_ = false;
    gdi_ = false;
    pattern_ = false;
}

// ---------------------------------------------------------------- Desktop Duplication

bool ScreenCapture::openDuplication(std::string& err) {
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        err = "нет DXGI";
        return false;
    }

    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    for (UINT a = 0; !output && factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a) {
        ComPtr<IDXGIOutput> o;
        for (UINT i = 0; adapter->EnumOutputs(i, &o) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_OUTPUT_DESC od{};
            if (SUCCEEDED(o->GetDesc(&od)) && device_ == od.DeviceName) {
                output = o;
                break;
            }
            o.Reset();
        }
        if (!output) adapter.Reset();
    }
    if (!output) {
        err = "монитор не найден среди выходов видеокарт";
        return false;
    }

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   levels, ARRAYSIZE(levels), D3D11_SDK_VERSION, &dev_, nullptr, &ctx_);
    if (FAILED(hr)) {
        err = "D3D11CreateDevice " + hrText(hr);
        return false;
    }

    // DuplicateOutput1 просит Windows сразу отдавать 8-битный BGRA (в том числе с HDR-мониторов).
    ComPtr<IDXGIOutput5> out5;
    if (SUCCEEDED(output.As(&out5))) {
        const DXGI_FORMAT formats[] = {DXGI_FORMAT_B8G8R8A8_UNORM};
        hr = out5->DuplicateOutput1(dev_.Get(), 0, 1, formats, &dupl_);
    }
    if (!dupl_) {
        ComPtr<IDXGIOutput1> out1;
        if (FAILED(output.As(&out1))) {
            err = "нет IDXGIOutput1";
            return false;
        }
        hr = out1->DuplicateOutput(dev_.Get(), &dupl_);
    }
    if (FAILED(hr) || !dupl_) {
        err = "DuplicateOutput " + hrText(hr);
        if (hr == E_ACCESSDENIED) err += " (защищённый рабочий стол или нет прав)";
        if (hr == DXGI_ERROR_UNSUPPORTED) err += " (не поддерживается этим драйвером или сеансом)";
        if (hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE) err += " (слишком много программ захватывают экран)";
        dev_.Reset();
        ctx_.Reset();
        return false;
    }

    DXGI_OUTDUPL_DESC dd{};
    dupl_->GetDesc(&dd);
    switch (dd.Rotation) {
        case DXGI_MODE_ROTATION_ROTATE90: rot_ = Rotation::R90; break;
        case DXGI_MODE_ROTATION_ROTATE180: rot_ = Rotation::R180; break;
        case DXGI_MODE_ROTATION_ROTATE270: rot_ = Rotation::R270; break;
        default: rot_ = Rotation::R0; break;
    }
    gdi_ = false;
    return true;
}

void ScreenCapture::unmap() {
    if (mapped_ && ctx_ && staging_) ctx_->Unmap(staging_.Get(), 0);
    mapped_ = false;
}

ScreenCapture::Result ScreenCapture::nextDuplication(int timeoutMs) {
    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const HRESULT hr = dupl_->AcquireNextFrame(static_cast<UINT>(timeoutMs < 0 ? 0 : timeoutMs), &info, &resource);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return Result::NoChange;
    if (hr == DXGI_ERROR_ACCESS_LOST) return Result::Lost;
    if (FAILED(hr)) {
        LOG("Захват: AcquireNextFrame %s", hrText(hr).c_str());
        return Result::Error;
    }

    Result result = Result::NoChange;
    // LastPresentTime == 0 — изменилась только мышь, картинка та же.
    if (info.LastPresentTime.QuadPart != 0 || !haveFrame_) {
        ComPtr<ID3D11Texture2D> tex;
        if (SUCCEEDED(resource.As(&tex))) {
            D3D11_TEXTURE2D_DESC td{};
            tex->GetDesc(&td);
            if (td.Format != DXGI_FORMAT_B8G8R8A8_UNORM && td.Format != DXGI_FORMAT_B8G8R8X8_UNORM) {
                LOG("Захват: неподдерживаемый формат кадра %d", static_cast<int>(td.Format));
                dupl_->ReleaseFrame();
                return Result::Error;
            }
            if (!staging_ || static_cast<int>(td.Width) != texW_ || static_cast<int>(td.Height) != texH_) {
                unmap();
                staging_.Reset();
                D3D11_TEXTURE2D_DESC sd = td;
                sd.Usage = D3D11_USAGE_STAGING;
                sd.BindFlags = 0;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                sd.MiscFlags = 0;
                sd.MipLevels = 1;
                sd.ArraySize = 1;
                sd.SampleDesc.Count = 1;
                sd.SampleDesc.Quality = 0;
                if (FAILED(dev_->CreateTexture2D(&sd, nullptr, &staging_))) {
                    dupl_->ReleaseFrame();
                    return Result::Error;
                }
                texW_ = static_cast<int>(td.Width);
                texH_ = static_cast<int>(td.Height);
            }
            unmap();
            ctx_->CopyResource(staging_.Get(), tex.Get());
            result = Result::Frame;
            haveFrame_ = true;
        }
    }
    dupl_->ReleaseFrame();

    if (result == Result::Frame) {
        if (FAILED(ctx_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &map_))) return Result::Error;
        mapped_ = true;
    }
    return result;
}

// ---------------------------------------------------------------- GDI

bool ScreenCapture::openGdi(std::string& err) {
    gdiW_ = rc_.right - rc_.left;
    gdiH_ = rc_.bottom - rc_.top;
    if (gdiW_ <= 0 || gdiH_ <= 0) {
        err = "пустая область экрана";
        return false;
    }
    screenDc_ = GetDC(nullptr);
    memDc_ = CreateCompatibleDC(screenDc_);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = gdiW_;
    bi.bmiHeader.biHeight = -gdiH_;  // сверху вниз
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    dib_ = CreateDIBSection(memDc_, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!screenDc_ || !memDc_ || !dib_) {
        err = "GDI: не удалось создать буфер";
        return false;
    }
    dibBits_ = static_cast<uint8_t*>(bits);
    oldBmp_ = SelectObject(memDc_, dib_);
    rot_ = Rotation::R0;
    gdi_ = true;
    return true;
}

ScreenCapture::Result ScreenCapture::nextGdi(int timeoutMs) {
    if (timeoutMs > 0) Sleep(static_cast<DWORD>(timeoutMs));
    if (!BitBlt(memDc_, 0, 0, gdiW_, gdiH_, screenDc_, rc_.left, rc_.top, SRCCOPY)) {
        static DWORD lastErr = 0;
        const DWORD e = GetLastError();
        if (e != lastErr) LOG("Захват GDI: BitBlt не удался (ошибка %lu) — экран заблокирован или сеанс неактивен?", e);
        lastErr = e;
        return Result::Error;
    }
    GdiFlush();
    const size_t size = static_cast<size_t>(gdiW_) * gdiH_ * 4;
    if (prev_.size() == size && std::memcmp(prev_.data(), dibBits_, size) == 0) return Result::NoChange;
    prev_.assign(dibBits_, dibBits_ + size);
    return Result::Frame;
}

// ---------------------------------------------------------------- общее

ScreenCapture::Result ScreenCapture::next(int timeoutMs) {
    if (!open_) return Result::Error;
    if (pattern_) {
        // Движущаяся полоса на градиенте. Градиент рисуется один раз, дальше — только полоса.
        Sleep(static_cast<DWORD>(timeoutMs > 0 ? timeoutMs : 1));
        auto paint = [&](int x0, int x1, bool bar) {
            for (int y = 0; y < gdiH_; ++y) {
                uint8_t* row = &prev_[static_cast<size_t>(y) * gdiW_ * 4];
                for (int x = std::max(x0, 0); x < std::min(x1, gdiW_); ++x) {
                    row[x * 4 + 0] = bar ? 255 : static_cast<uint8_t>(x * 255 / gdiW_);
                    row[x * 4 + 1] = bar ? 255 : static_cast<uint8_t>(y * 255 / gdiH_);
                    row[x * 4 + 2] = bar ? 255 : 128;
                    row[x * 4 + 3] = 255;
                }
            }
        };
        const int oldBar = ((patternFrame_ - 1) * 16) % gdiW_;
        if (patternFrame_ == 0) paint(0, gdiW_, false);
        else paint(oldBar, oldBar + 48, false);
        const int bar = (patternFrame_++ * 16) % gdiW_;
        paint(bar, bar + 48, true);
        return Result::Frame;
    }
    return gdi_ ? nextGdi(timeoutMs) : nextDuplication(timeoutMs);
}

BgraImage ScreenCapture::image() const {
    BgraImage img;
    if (pattern_) {
        img.data = prev_.data();
        img.width = gdiW_;
        img.height = gdiH_;
        img.stride = gdiW_ * 4;
    } else if (gdi_) {
        img.data = dibBits_;
        img.width = gdiW_;
        img.height = gdiH_;
        img.stride = gdiW_ * 4;
    } else if (mapped_) {
        img.data = static_cast<const uint8_t*>(map_.pData);
        img.width = texW_;
        img.height = texH_;
        img.stride = static_cast<int>(map_.RowPitch);
    }
    return img;
}
