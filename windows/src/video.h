#pragma once
// Видеопоток для режима «Зеркало + перо»: захват монитора -> NV12 -> H.264 -> iPad.
// Работает в своём потоке, чтобы приём событий пера никогда не ждал видео.

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "protocol.h"

struct VideoTarget {
    std::wstring device;  // \\.\DISPLAY1; пусто — «все мониторы» (для видео не подходит)
    RECT rc{};
    bool operator==(const VideoTarget& o) const {
        return device == o.device && EqualRect(&rc, &o.rc) != FALSE;
    }
};

class VideoStreamer {
public:
    using SendFn = std::function<bool(const std::vector<uint8_t>&)>;

    ~VideoStreamer() { stop(); }

    void start(SendFn send);
    void stop();

    void setControl(const proto::VideoControl& c);
    void setTarget(const VideoTarget& t);
    void requestKeyframe() { keyRequest_ = true; }

    // Для окна программы: сколько отправлено и в каком размере (0×0 — видео не идёт).
    struct Stats {
        uint64_t frames = 0;
        uint64_t bytes = 0;
        int width = 0;
        int height = 0;
        std::string encoder;
    };
    Stats stats() const;

private:
    void threadMain();

    SendFn send_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> keyRequest_{false};

    mutable std::mutex mu_;
    proto::VideoControl control_;
    VideoTarget target_;
    uint32_t version_ = 0;

    std::atomic<uint64_t> totalFrames_{0};
    std::atomic<uint64_t> totalBytes_{0};
    std::atomic<int> outW_{0};
    std::atomic<int> outH_{0};
    std::string encoderName_;  // под mu_
};

// Проверка видео на этом ПК: захват + кодирование frames кадров, запись в файл .h264.
// Возвращает понятный отчёт (что работает, сколько миллисекунд на кадр).
std::string runVideoSelfTest(const VideoTarget& target, int maxWidth, int maxHeight, int frames,
                             const std::wstring& outFile);
