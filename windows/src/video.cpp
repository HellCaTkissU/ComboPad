#include "video.h"

#include <objbase.h>
#include <timeapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "capture.h"
#include "convert.h"
#include "cursor.h"
#include "encoder.h"
#include "lang.h"
#include "log.h"

namespace {

uint64_t nowUs() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart / freq.QuadPart * 1000000 + (c.QuadPart % freq.QuadPart) * 1000000 / freq.QuadPart);
}

// Размер кодируемого кадра: вписываем экран в область iPad, только уменьшая.
void fitSize(int srcW, int srcH, int maxW, int maxH, int& outW, int& outH) {
    double scale = 1.0;
    if (maxW > 0) scale = std::min(scale, static_cast<double>(maxW) / srcW);
    if (maxH > 0) scale = std::min(scale, static_cast<double>(maxH) / srcH);
    // Ограничение H.264 (уровень 5.2): не больше 4096 по стороне и ~9.4 млн пикселей.
    scale = std::min(scale, 4096.0 / std::max(srcW, srcH));
    const double maxPixels = 4096.0 * 2304.0;
    if (srcW * scale * srcH * scale > maxPixels) scale = std::sqrt(maxPixels / (static_cast<double>(srcW) * srcH));
    outW = std::max(16, static_cast<int>(srcW * scale) & ~1);
    outH = std::max(16, static_cast<int>(srcH * scale) & ~1);
}

}  // namespace

void VideoStreamer::start(SendFn send) {
    stop();
    send_ = std::move(send);
    running_ = true;
    thread_ = std::thread([this] { threadMain(); });
}

void VideoStreamer::stop() {
    running_ = false;
    if (thread_.joinable()) thread_.join();
    outW_ = 0;
    outH_ = 0;
}

VideoStreamer::Stats VideoStreamer::stats() const {
    Stats s;
    s.frames = totalFrames_.load();
    s.bytes = totalBytes_.load();
    s.width = outW_.load();
    s.height = outH_.load();
    std::lock_guard<std::mutex> lk(mu_);
    s.encoder = encoderName_;
    return s;
}

void VideoStreamer::setControl(const proto::VideoControl& c) {
    std::lock_guard<std::mutex> lk(mu_);
    if (c == control_) return;
    control_ = c;
    ++version_;
}

void VideoStreamer::setTarget(const VideoTarget& t) {
    std::lock_guard<std::mutex> lk(mu_);
    if (t == target_) return;
    target_ = t;
    ++version_;
}

void VideoStreamer::threadMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    timeBeginPeriod(1);  // точные паузы между кадрами

    ScreenCapture capture;
    H264Encoder encoder;
    RowPool pool;
    CursorTracker cursor;
    std::vector<uint8_t> nv12, encoded;

    uint32_t seenVersion = UINT32_MAX;
    proto::VideoControl ctl;
    VideoTarget target;
    bool pipelineOk = false;
    int outW = 0, outH = 0;
    uint32_t frameNo = 0;
    bool haveImage = false;
    bool forceKey = true;
    int refreshesLeft = 0;
    uint64_t nextFrameDue = 0, lastChange = 0, retryAt = 0;
    uint64_t framesSent = 0, bytesSent = 0, statsStart = nowUs();
    std::string lastError;

    auto send = [&](const std::vector<uint8_t>& msg) {
        if (!send_(msg)) {
            running_ = false;
            return false;
        }
        return true;
    };
    auto reportError = [&](const std::string& e) {
        if (e != lastError) {
            LOG("Видео: %s", e.c_str());
            send(proto::makeVideoStatus(1, e));
            lastError = e;
        }
    };

    while (running_) {
        // Изменились настройки или монитор — пересобрать конвейер.
        bool rebuild = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (version_ != seenVersion) {
                seenVersion = version_;
                ctl = control_;
                target = target_;
                rebuild = true;
            }
        }
        if (rebuild || (!pipelineOk && ctl.enabled && nowUs() >= retryAt)) {
            capture.close();
            encoder.close();
            pipelineOk = false;
            outW_ = 0;
            outH_ = 0;
            haveImage = false;
            cursor.reset();
            if (ctl.enabled) {
                std::string err;
                const int srcW = target.rc.right - target.rc.left;
                const int srcH = target.rc.bottom - target.rc.top;
                if (target.device.empty()) {
                    err = "Для зеркала выберите в окне ComboPad на ПК («Перо и экран») один монитор, а не «Все мониторы».";
                } else if (srcW < 16 || srcH < 16) {
                    err = "Монитор не найден";
                } else if (!capture.open(target.device, target.rc, true, err)) {
                    err = "Не удалось захватить экран: " + err;
                } else {
                    fitSize(srcW, srcH, ctl.maxWidth, ctl.maxHeight, outW, outH);
                    H264Encoder::Config ec;
                    ec.width = outW;
                    ec.height = outH;
                    ec.fps = std::clamp<int>(ctl.fps, 10, 120);
                    ec.bitrateKbps = std::clamp<int>(static_cast<int>(ctl.bitrateKbps), 1000, 200000);
                    if (!encoder.open(ec, err)) {
                        err = "Видеокодировщик: " + err;
                    } else {
                        nv12.assign(static_cast<size_t>(outW) * outH * 3 / 2, 0);
                        pipelineOk = true;
                    }
                }
                if (pipelineOk) {
                    LOG("Видео: %s %dx%d -> %dx%d", capture.method(), srcW, srcH, outW, outH);
                    outW_ = outW;
                    outH_ = outH;
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        encoderName_ = encoder.name();
                    }
                    send(proto::makeVideoFormat(static_cast<uint16_t>(outW), static_cast<uint16_t>(outH),
                                                static_cast<uint16_t>(srcW), static_cast<uint16_t>(srcH),
                                                capture.method(), encoder.name()));
                    send(proto::makeVideoStatus(0, ""));
                    lastError.clear();
                    forceKey = true;
                    nextFrameDue = 0;
                } else {
                    reportError(err);
                    retryAt = nowUs() + 2'000'000;  // повторить через 2 с
                }
            }
        }

        if (!ctl.enabled || !pipelineOk) {
            Sleep(30);
            continue;
        }

        // Курсор — отдельно от видео.
        const CursorTracker::Update cu = cursor.poll(target.rc);
        if (cu.shapeChanged) {
            send(proto::makeCursorShape(static_cast<uint16_t>(cu.shape.width), static_cast<uint16_t>(cu.shape.height),
                                        static_cast<uint16_t>(cu.shape.hotX), static_cast<uint16_t>(cu.shape.hotY),
                                        cu.shape.bgra));
        }
        if (cu.posChanged) send(proto::makeCursorPos(cu.x, cu.y, cu.visible));

        // Не чаще заданной частоты кадров.
        const uint64_t interval = 1'000'000ULL / std::clamp<int>(ctl.fps, 10, 120);
        uint64_t now = nowUs();
        if (now < nextFrameDue) {
            const DWORD waitMs = static_cast<DWORD>((nextFrameDue - now) / 1000);
            Sleep(std::min<DWORD>(waitMs, 4));  // короткие паузы — чтобы курсор оставался плавным
            continue;
        }

        // Desktop Duplication умеет ждать изменения экрана — ждём немного, но кадр отдаётся сразу,
        // как только экран изменился. GDI так не умеет: берём кадр без ожидания и опрашиваем
        // экран с частотой кадров (иначе процессор будет крутиться вхолостую).
        const uint64_t frameStart = now;
        const int waitMs = capture.waitsForChanges() ? static_cast<int>(std::min<uint64_t>(interval / 1000, 8)) : 0;
        const ScreenCapture::Result r = capture.next(waitMs);
        if (r == ScreenCapture::Result::NoChange && !capture.waitsForChanges()) nextFrameDue = frameStart + interval;
        if (r == ScreenCapture::Result::Lost || r == ScreenCapture::Result::Error) {
            // Смена разрешения, экран блокировки, UAC и т. п. — переоткрываем захват.
            LOG("Видео: захват потерян, переподключение");
            capture.close();
            pipelineOk = false;
            retryAt = nowUs() + 300'000;
            continue;
        }

        bool encodeNow = false;
        uint8_t flags = 0;
        now = nowUs();
        if (r == ScreenCapture::Result::Frame) {
            bgraToNv12(capture.image(), capture.rotation(), outW, outH, nv12.data(), pool);
            haveImage = true;
            encodeNow = true;
            refreshesLeft = 2;
            lastChange = now;
        } else if (haveImage && (keyRequest_ || forceKey)) {
            encodeNow = true;  // iPad попросил опорный кадр, а экран не менялся
        } else if (haveImage && refreshesLeft > 0 && now - lastChange > 250'000) {
            // «Доводка»: картинка замерла — ещё раз кодируем тот же кадр, кодировщик уточняет детали.
            encodeNow = true;
            flags |= proto::FrameRefresh;
            --refreshesLeft;
            lastChange = now;
        }
        if (!encodeNow) continue;

        const bool key = forceKey || keyRequest_.exchange(false);
        forceKey = false;
        bool isKey = false;
        if (!encoder.encode(nv12.data(), static_cast<int64_t>(now), key, encoded, isKey)) {
            reportError("Ошибка видеокодировщика «" + encoder.name() + "»");
            encoder.close();
            pipelineOk = false;
            retryAt = nowUs() + 1'000'000;
            continue;
        }
        nextFrameDue = frameStart + interval;
        if (encoded.empty()) continue;
        if (isKey) flags |= proto::FrameKey;
        if (!send(proto::makeVideoFrame(++frameNo, now, flags, encoded))) break;

        ++framesSent;
        bytesSent += encoded.size();
        ++totalFrames_;
        totalBytes_ += encoded.size();
        if (now - statsStart > 10'000'000) {
            const double secs = static_cast<double>(now - statsStart) / 1e6;
            LOG("Видео: %.1f к/с, %.1f Мбит/с", framesSent / secs, bytesSent * 8 / secs / 1e6);
            framesSent = bytesSent = 0;
            statsStart = now;
        }
    }

    encoder.close();
    capture.close();
    timeEndPeriod(1);
    CoUninitialize();
}

std::string runVideoSelfTest(const VideoTarget& target, int maxWidth, int maxHeight, int frames,
                             const std::wstring& outFile) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string report;
    char line[512];

    const int srcW = target.rc.right - target.rc.left;
    const int srcH = target.rc.bottom - target.rc.top;
    if (srcW < 16 || srcH < 16) {
        CoUninitialize();
        return tr("Монитор не найден", "Monitor not found");
    }
    ScreenCapture capture;
    std::string err, captureProblem;
    bool captureOk = !target.device.empty() && capture.open(target.device, target.rc, true, err);
    if (!captureOk)
        captureProblem = target.device.empty() ? tr("выбраны «Все мониторы» — выберите один",
                                                    "“All monitors” is selected — choose one")
                                               : lang::fromRu(err);
    int outW = 0, outH = 0;
    fitSize(srcW, srcH, maxWidth, maxHeight, outW, outH);

    // Если захват не работает, кодировщик всё равно проверяется — на тестовой картинке.
    std::vector<uint8_t> pattern;
    auto makePattern = [&](int frame) {
        pattern.resize(static_cast<size_t>(srcW) * srcH * 4);
        const int bar = (frame * 24) % srcW;
        for (int y = 0; y < srcH; ++y) {
            uint8_t* row = &pattern[static_cast<size_t>(y) * srcW * 4];
            for (int x = 0; x < srcW; ++x) {
                const bool onBar = x >= bar && x < bar + 64;
                row[x * 4 + 0] = onBar ? 255 : static_cast<uint8_t>(x * 255 / srcW);
                row[x * 4 + 1] = onBar ? 255 : static_cast<uint8_t>(y * 255 / srcH);
                row[x * 4 + 2] = onBar ? 255 : static_cast<uint8_t>(128);
                row[x * 4 + 3] = 255;
            }
        }
        BgraImage img;
        img.data = pattern.data();
        img.width = srcW;
        img.height = srcH;
        img.stride = srcW * 4;
        return img;
    };
    H264Encoder encoder;
    H264Encoder::Config ec;
    ec.width = outW;
    ec.height = outH;
    ec.fps = 60;
    ec.bitrateKbps = 20000;
    if (!encoder.open(ec, err)) {
        CoUninitialize();
        return tr("Видеокодировщик не работает: ", "The video encoder does not work: ") + lang::fromRu(err);
    }

    FILE* f = nullptr;
    _wfopen_s(&f, outFile.c_str(), L"wb");
    RowPool pool;
    std::vector<uint8_t> nv12(static_cast<size_t>(outW) * outH * 3 / 2), out;
    double tCapture = 0, tConvert = 0, tEncode = 0;
    size_t totalBytes = 0;
    int encodedFrames = 0, keyframes = 0, captured = 0;
    bool haveImage = false;
    for (int i = 0; i < frames; ++i) {
        uint64_t t0 = nowUs();
        ScreenCapture::Result r = ScreenCapture::Result::Error;
        if (captureOk) r = capture.next(i == 0 ? 500 : 16);
        if (captureOk && r != ScreenCapture::Result::Frame && r != ScreenCapture::Result::NoChange) {
            captureOk = false;
            captureProblem = tr("кадр с экрана не получен (подробности — в журнале)",
                                "no frame from the screen (details in the log)");
        }
        if (captureOk && r == ScreenCapture::Result::NoChange && !haveImage && i > 5) {
            captureOk = false;
            captureProblem = tr("экран не отдаёт картинку", "the screen returns no image");
        }
        uint64_t t1 = nowUs();
        if (captureOk && r == ScreenCapture::Result::Frame) {
            bgraToNv12(capture.image(), capture.rotation(), outW, outH, nv12.data(), pool);
            haveImage = true;
            ++captured;
        } else if (!captureOk) {
            const BgraImage img = makePattern(i);
            t1 = nowUs();
            bgraToNv12(img, Rotation::R0, outW, outH, nv12.data(), pool);
            haveImage = true;
        }
        uint64_t t2 = nowUs();
        if (!haveImage) continue;
        bool key = false;
        if (!encoder.encode(nv12.data(), static_cast<int64_t>(t2), i == 0, out, key)) break;
        uint64_t t3 = nowUs();
        if (captureOk) tCapture += static_cast<double>(t1 - t0);
        tConvert += static_cast<double>(t2 - t1);
        tEncode += static_cast<double>(t3 - t2);
        if (!out.empty()) {
            ++encodedFrames;
            keyframes += key ? 1 : 0;
            totalBytes += out.size();
            if (f) fwrite(out.data(), 1, out.size(), f);
        }
    }
    if (f) fclose(f);

    const int n = std::max(encodedFrames, 1);
    const double encodeMs = tEncode / n / 1000;
    const double totalMs = (tCapture + tConvert + tEncode) / n / 1000;
    if (captureProblem.empty()) {
        snprintf(line, sizeof line,
                 tr("Захват экрана: %s — работает, новых картинок: %d\n", "Screen capture: %s — working, new images: %d\n"),
                 lang::fromRu(capture.method()).c_str(), captured);
    } else {
        snprintf(line, sizeof line,
                 tr("Захват экрана: НЕ работает — %s.\nКодировщик проверен на тестовой картинке.\n",
                    "Screen capture: NOT working — %s.\nThe encoder was tested on a test pattern.\n"),
                 captureProblem.c_str());
    }
    report = line;
    snprintf(line, sizeof line,
             tr("Размер: %dx%d -> %dx%d\nКодировщик: %s (%s)\n"
                "Закодировано кадров: %d (опорных: %d)\n"
                "На кадр: захват %.1f мс, перевод цвета %.1f мс, кодирование %.1f мс\n"
                "Средний размер кадра: %.1f КБ\n"
                "Итог: до ~%d к/с при таком размере",
                "Size: %dx%d -> %dx%d\nEncoder: %s (%s)\n"
                "Frames encoded: %d (keyframes: %d)\n"
                "Per frame: capture %.1f ms, color conversion %.1f ms, encoding %.1f ms\n"
                "Average frame size: %.1f KB\n"
                "Result: up to ~%d fps at this size"),
             srcW, srcH, outW, outH, lang::fromRu(encoder.name()).c_str(),
             encoder.hardware() ? tr("видеокарта", "graphics card") : tr("процессор", "CPU"),
             encodedFrames, keyframes, tCapture / n / 1000, tConvert / n / 1000, encodeMs, totalBytes / 1024.0 / n,
             totalMs > 0 ? static_cast<int>(1000.0 / std::max(totalMs - tCapture / n / 1000, 0.5)) : 0);
    report += line;
    encoder.close();
    capture.close();
    CoUninitialize();
    return report;
}
