#pragma once
// Кодировщик H.264 через Media Foundation.
// Сначала пробуются аппаратные кодировщики видеокарты (NVIDIA NVENC, AMD AMF, Intel Quick Sync),
// затем программный кодировщик Windows. Настройки — для минимальной задержки:
// без B-кадров, режим низкой задержки, опорный кадр по запросу.

#include <mfapi.h>
#include <mftransform.h>
#include <strmif.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>
#include <vector>

class H264Encoder {
public:
    struct Config {
        int width = 0;   // чётные
        int height = 0;
        int fps = 60;
        int bitrateKbps = 20000;
        bool allowHardware = true;
    };

    ~H264Encoder() { close(); }

    bool open(const Config& cfg, std::string& err);
    void close();
    bool isOpen() const { return mft_ != nullptr; }

    // nv12 — width*height*3/2 байт. Возвращает закодированные данные (Annex B, со стартовыми кодами).
    // out может оказаться пустым, если кодировщик копит кадры (у аппаратных бывает на первом кадре).
    bool encode(const uint8_t* nv12, int64_t timeUs, bool forceKeyframe, std::vector<uint8_t>& out, bool& keyframe);

    const std::string& name() const { return name_; }
    bool hardware() const { return hardware_; }

private:
    bool tryOpen(IMFActivate* activate, bool hardware, std::string& err);
    bool setTypes(std::string& err);
    void applyCodecSettings();
    int pullOutput(std::vector<uint8_t>& out, bool& keyframe);  // 1 — есть, 0 — нужен ещё вход, -1 — ошибка
    bool waitEvent(MediaEventType& type, int timeoutMs);
    bool handleStreamChange();

    Microsoft::WRL::ComPtr<IMFActivate> activate_;
    Microsoft::WRL::ComPtr<IMFTransform> mft_;
    Microsoft::WRL::ComPtr<IMFMediaEventGenerator> events_;
    Microsoft::WRL::ComPtr<ICodecAPI> codec_;
    Config cfg_{};
    bool async_ = false;
    bool hardware_ = false;
    bool providesSamples_ = false;
    DWORD outBufferSize_ = 0;
    int needInput_ = 0;
    std::vector<uint8_t> seqHeader_;  // SPS/PPS из типа выхода
    std::string name_;
};

// Есть ли в данных Annex B NAL-блок указанного типа (5 — опорный кадр, 7 — SPS).
bool annexBHasNal(const uint8_t* data, size_t size, int nalType);
