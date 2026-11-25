#include "encoder.h"

#include <codecapi.h>
#include <mferror.h>
#include <mfidl.h>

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

HRESULT setU32(ICodecAPI* api, const GUID& key, UINT32 value) {
    if (!api) return E_NOINTERFACE;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_UI4;
    v.ulVal = value;
    return api->SetValue(&key, &v);
}

HRESULT setBool(ICodecAPI* api, const GUID& key, bool value) {
    if (!api) return E_NOINTERFACE;
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    return api->SetValue(&key, &v);
}

void setColorAttributes(IMFMediaType* t) {
    t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
    t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
    t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
    t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
}

}  // namespace

bool annexBHasNal(const uint8_t* d, size_t n, int nalType) {
    for (size_t i = 0; i + 3 < n; ++i) {
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) {
            if ((d[i + 3] & 0x1F) == nalType) return true;
            i += 2;
        }
    }
    return false;
}

bool H264Encoder::open(const Config& cfg, std::string& err) {
    close();
    cfg_ = cfg;
    MFT_REGISTER_TYPE_INFO inType{MFMediaType_Video, MFVideoFormat_NV12};
    MFT_REGISTER_TYPE_INFO outType{MFMediaType_Video, MFVideoFormat_H264};

    for (int pass = 0; pass < 2 && !mft_; ++pass) {
        const bool hardware = pass == 0;
        if (hardware && !cfg.allowHardware) continue;
        const UINT32 flags = hardware ? (MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER)
                                      : (MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER);
        IMFActivate** list = nullptr;
        UINT32 count = 0;
        if (FAILED(MFTEnumEx(MFT_CATEGORY_VIDEO_ENCODER, flags, &inType, &outType, &list, &count))) continue;
        for (UINT32 i = 0; i < count; ++i) {
            std::string e;
            if (!mft_ && !tryOpen(list[i], hardware, e)) {
                LOG("Видео: кодировщик не подошёл: %s", e.c_str());
                err = e;
            }
            list[i]->Release();
        }
        CoTaskMemFree(list);
    }
    if (!mft_) {
        if (err.empty()) err = "в системе нет кодировщика H.264 (для Windows N установите Media Feature Pack)";
        return false;
    }
    LOG("Видео: кодировщик «%s» (%s, %s), %dx%d, %d к/с, %d кбит/с", name_.c_str(),
        hardware_ ? "видеокарта" : "процессор", async_ ? "асинхронный" : "синхронный", cfg_.width, cfg_.height,
        cfg_.fps, cfg_.bitrateKbps);
    return true;
}

bool H264Encoder::tryOpen(IMFActivate* activate, bool hardware, std::string& err) {
    WCHAR* friendly = nullptr;
    UINT32 len = 0;
    std::string name = "кодировщик";
    if (SUCCEEDED(activate->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &friendly, &len))) {
        name = logx::toUtf8(friendly);
        CoTaskMemFree(friendly);
    }

    ComPtr<IMFTransform> mft;
    HRESULT hr = activate->ActivateObject(IID_PPV_ARGS(&mft));
    if (FAILED(hr)) {
        err = name + ": ActivateObject " + hrText(hr);
        return false;
    }
    mft_ = mft;
    activate_ = activate;
    name_ = name;
    hardware_ = hardware;

    ComPtr<IMFAttributes> attrs;
    if (SUCCEEDED(mft_->GetAttributes(&attrs)) && attrs) {
        UINT32 isAsync = 0;
        attrs->GetUINT32(MF_TRANSFORM_ASYNC, &isAsync);
        if (isAsync) {
            attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            async_ = SUCCEEDED(mft_.As(&events_));
        }
        attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
    }
    mft_.As(&codec_);

    applyCodecSettings();
    if (!setTypes(err)) {
        err = name + ": " + err;
        close();
        return false;
    }
    applyCodecSettings();  // часть кодировщиков принимает настройки только после задания типов

    mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    MFT_OUTPUT_STREAM_INFO si{};
    if (SUCCEEDED(mft_->GetOutputStreamInfo(0, &si))) {
        providesSamples_ = (si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES |
                                          MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
        outBufferSize_ = si.cbSize;
    }
    return true;
}

void H264Encoder::applyCodecSettings() {
    ICodecAPI* api = codec_.Get();
    if (!api) return;
    setBool(api, CODECAPI_AVLowLatencyMode, true);
    setU32(api, CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
    setU32(api, CODECAPI_AVEncCommonMeanBitRate, static_cast<UINT32>(cfg_.bitrateKbps) * 1000);
    setU32(api, CODECAPI_AVEncMPVDefaultBPictureCount, 0);
    setU32(api, CODECAPI_AVEncMPVGOPSize, static_cast<UINT32>(cfg_.fps) * 10);  // страховочный опорный кадр раз в 10 с
    setU32(api, CODECAPI_AVEncCommonQualityVsSpeed, hardware_ ? 50 : 20);         // программному — скорость важнее
}

bool H264Encoder::setTypes(std::string& err) {
    ComPtr<IMFMediaType> out;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
    out->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(cfg_.bitrateKbps) * 1000);
    MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(cfg_.width), static_cast<UINT32>(cfg_.height));
    MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(cfg_.fps), 1);
    MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
    setColorAttributes(out.Get());
    HRESULT hr = mft_->SetOutputType(0, out.Get(), 0);
    if (FAILED(hr)) {
        // Не все кодировщики умеют High — пробуем Main.
        out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        hr = mft_->SetOutputType(0, out.Get(), 0);
    }
    if (FAILED(hr)) {
        err = "SetOutputType " + hrText(hr);
        return false;
    }

    ComPtr<IMFMediaType> in;
    MFCreateMediaType(&in);
    in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
    MFSetAttributeSize(in.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(cfg_.width), static_cast<UINT32>(cfg_.height));
    MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(cfg_.fps), 1);
    MFSetAttributeRatio(in.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    setColorAttributes(in.Get());
    hr = mft_->SetInputType(0, in.Get(), 0);
    if (FAILED(hr)) {
        // Запасной путь: взять тип NV12 из списка, который предлагает сам кодировщик.
        for (DWORD i = 0; FAILED(hr); ++i) {
            ComPtr<IMFMediaType> avail;
            if (FAILED(mft_->GetInputAvailableType(0, i, &avail))) break;
            GUID sub{};
            avail->GetGUID(MF_MT_SUBTYPE, &sub);
            if (sub != MFVideoFormat_NV12) continue;
            MFSetAttributeSize(avail.Get(), MF_MT_FRAME_SIZE, static_cast<UINT32>(cfg_.width),
                               static_cast<UINT32>(cfg_.height));
            MFSetAttributeRatio(avail.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(cfg_.fps), 1);
            hr = mft_->SetInputType(0, avail.Get(), 0);
        }
    }
    if (FAILED(hr)) {
        err = "SetInputType " + hrText(hr);
        return false;
    }
    return true;
}

void H264Encoder::close() {
    if (mft_) {
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    }
    codec_.Reset();
    events_.Reset();
    mft_.Reset();
    if (activate_) {
        activate_->ShutdownObject();
        activate_.Reset();
    }
    async_ = false;
    providesSamples_ = false;
    outBufferSize_ = 0;
    needInput_ = 0;
    seqHeader_.clear();
}

bool H264Encoder::waitEvent(MediaEventType& type, int timeoutMs) {
    const ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(timeoutMs);
    for (;;) {
        ComPtr<IMFMediaEvent> ev;
        const HRESULT hr = events_->GetEvent(MF_EVENT_FLAG_NO_WAIT, &ev);
        if (SUCCEEDED(hr)) {
            ev->GetType(&type);
            return true;
        }
        if (hr != MF_E_NO_EVENTS_AVAILABLE) return false;
        if (GetTickCount64() >= end) return false;
        Sleep(1);
    }
}

bool H264Encoder::handleStreamChange() {
    ComPtr<IMFMediaType> t;
    if (FAILED(mft_->GetOutputAvailableType(0, 0, &t))) return false;
    if (FAILED(mft_->SetOutputType(0, t.Get(), 0))) return false;
    MFT_OUTPUT_STREAM_INFO si{};
    if (SUCCEEDED(mft_->GetOutputStreamInfo(0, &si))) {
        providesSamples_ = (si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES |
                                          MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)) != 0;
        outBufferSize_ = si.cbSize;
    }
    seqHeader_.clear();
    return true;
}

int H264Encoder::pullOutput(std::vector<uint8_t>& out, bool& keyframe) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        MFT_OUTPUT_DATA_BUFFER db{};
        db.dwStreamID = 0;
        ComPtr<IMFSample> own;
        if (!providesSamples_) {
            const DWORD size = outBufferSize_ ? outBufferSize_
                                              : static_cast<DWORD>(cfg_.width * cfg_.height * 3 / 2 + 65536);
            ComPtr<IMFMediaBuffer> buf;
            if (FAILED(MFCreateMemoryBuffer(size, &buf)) || FAILED(MFCreateSample(&own))) return -1;
            own->AddBuffer(buf.Get());
            db.pSample = own.Get();
        }
        DWORD status = 0;
        const HRESULT hr = mft_->ProcessOutput(0, 1, &db, &status);
        if (db.pEvents) db.pEvents->Release();
        ComPtr<IMFSample> sample;
        if (providesSamples_ && db.pSample) sample.Attach(db.pSample);  // забираем владение
        else sample = own;

        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return 0;
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
            if (!handleStreamChange()) return -1;
            continue;
        }
        if (FAILED(hr) || !sample) {
            LOG("Видео: ProcessOutput %s", hrText(hr).c_str());
            return -1;
        }

        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf))) return -1;
        BYTE* p = nullptr;
        DWORD n = 0;
        if (FAILED(buf->Lock(&p, nullptr, &n))) return -1;

        const bool isKey = annexBHasNal(p, n, 5);
        if (isKey && !annexBHasNal(p, n, 7)) {
            // Опорный кадр без SPS/PPS — добавляем их из описания потока, иначе iPad не начнёт декодировать.
            if (seqHeader_.empty()) {
                ComPtr<IMFMediaType> cur;
                UINT8* blob = nullptr;
                UINT32 blobSize = 0;
                if (SUCCEEDED(mft_->GetOutputCurrentType(0, &cur)) &&
                    SUCCEEDED(cur->GetAllocatedBlob(MF_MT_MPEG_SEQUENCE_HEADER, &blob, &blobSize))) {
                    seqHeader_.assign(blob, blob + blobSize);
                    CoTaskMemFree(blob);
                }
            }
            out.insert(out.end(), seqHeader_.begin(), seqHeader_.end());
        }
        out.insert(out.end(), p, p + n);
        buf->Unlock();
        keyframe = keyframe || isKey;
        return 1;
    }
    return -1;
}

bool H264Encoder::encode(const uint8_t* nv12, int64_t timeUs, bool forceKeyframe, std::vector<uint8_t>& out,
                         bool& keyframe) {
    out.clear();
    keyframe = false;
    if (!mft_) return false;

    const DWORD size = static_cast<DWORD>(cfg_.width * cfg_.height * 3 / 2);
    ComPtr<IMFMediaBuffer> buf;
    ComPtr<IMFSample> sample;
    if (FAILED(MFCreateMemoryBuffer(size, &buf)) || FAILED(MFCreateSample(&sample))) return false;
    BYTE* dst = nullptr;
    if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
    std::memcpy(dst, nv12, size);
    buf->Unlock();
    buf->SetCurrentLength(size);
    sample->AddBuffer(buf.Get());
    sample->SetSampleTime(timeUs * 10);  // в сотнях наносекунд
    sample->SetSampleDuration(10'000'000LL / (cfg_.fps > 0 ? cfg_.fps : 60));

    if (forceKeyframe) setU32(codec_.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);

    if (!async_) {
        HRESULT hr = mft_->ProcessInput(0, sample.Get(), 0);
        if (hr == MF_E_NOTACCEPTING) {
            while (pullOutput(out, keyframe) == 1) {
            }
            hr = mft_->ProcessInput(0, sample.Get(), 0);
        }
        if (FAILED(hr)) {
            LOG("Видео: ProcessInput %s", hrText(hr).c_str());
            return false;
        }
        for (;;) {
            const int r = pullOutput(out, keyframe);
            if (r == 1) continue;
            return r == 0;
        }
    }

    // Асинхронный (аппаратный) кодировщик: ждём разрешения подать кадр, затем ждём результат.
    MediaEventType type = MEUnknown;
    while (needInput_ == 0) {
        if (!waitEvent(type, 500)) {
            LOG("Видео: кодировщик не готов принять кадр");
            return false;
        }
        if (type == METransformNeedInput) ++needInput_;
        else if (type == METransformHaveOutput && pullOutput(out, keyframe) < 0) return false;
    }
    const HRESULT hr = mft_->ProcessInput(0, sample.Get(), 0);
    if (FAILED(hr)) {
        LOG("Видео: ProcessInput %s", hrText(hr).c_str());
        return false;
    }
    --needInput_;

    const ULONGLONG deadline = GetTickCount64() + 100;
    while (out.empty() && GetTickCount64() < deadline) {
        if (!waitEvent(type, static_cast<int>(deadline - GetTickCount64()))) break;
        if (type == METransformNeedInput) ++needInput_;
        else if (type == METransformHaveOutput && pullOutput(out, keyframe) < 0) return false;
    }
    return true;
}
