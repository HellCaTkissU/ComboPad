#include "convert.h"

#include <algorithm>

// ---------------------------------------------------------------- пул потоков

RowPool::RowPool(unsigned threads) {
    if (threads == 0) {
        const unsigned hc = std::thread::hardware_concurrency();
        threads = hc > 1 ? std::min(hc - 1, 7u) : 0;  // вызывающий поток тоже работает
    }
    for (unsigned i = 0; i < threads; ++i) threads_.emplace_back([this] { worker(); });
}

RowPool::~RowPool() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        quit_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
}

void RowPool::run(int count, const std::function<void(int, int)>& fn) {
    if (count <= 0) return;
    if (threads_.empty() || count < 32) {
        fn(0, count);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        job_ = &fn;
        count_ = count;
        next_ = 0;
        active_ = 0;
        chunk_ = std::max(4, count / (static_cast<int>(threads_.size() + 1) * 4));
        ++generation_;
    }
    wake_.notify_all();
    work();
    std::unique_lock<std::mutex> lk(mu_);
    done_.wait(lk, [&] { return next_ >= count_ && active_ == 0; });
    job_ = nullptr;
}

void RowPool::work() {
    for (;;) {
        const std::function<void(int, int)>* job = nullptr;
        int begin = 0, end = 0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!job_ || next_ >= count_) return;
            job = job_;
            begin = next_;
            end = std::min(count_, begin + chunk_);
            next_ = end;
            ++active_;
        }
        (*job)(begin, end);
        bool finished;
        {
            std::lock_guard<std::mutex> lk(mu_);
            --active_;
            finished = next_ >= count_ && active_ == 0;
        }
        if (finished) done_.notify_all();
    }
}

void RowPool::worker() {
    uint64_t seen = 0;
    for (;;) {
        {
            std::unique_lock<std::mutex> lk(mu_);
            wake_.wait(lk, [&] { return quit_ || generation_ != seen; });
            if (quit_) return;
            seen = generation_;
        }
        work();
    }
}

// ---------------------------------------------------------------- цвет

namespace {

inline uint8_t clamp8(int v) { return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v)); }

// BT.709, ограниченный диапазон (16..235) — стандарт для HD-видео.
inline uint8_t toY(int r, int g, int b) { return clamp8(16 + ((47 * r + 157 * g + 16 * b + 128) >> 8)); }
inline uint8_t toU(int r, int g, int b) { return clamp8(128 + ((-26 * r - 87 * g + 112 * b + 128) >> 8)); }
inline uint8_t toV(int r, int g, int b) { return clamp8(128 + ((112 * r - 102 * g - 10 * b + 128) >> 8)); }

// Пиксель «рабочего стола» (dx, dy) -> пиксель исходного изображения с учётом поворота.
template <int ROT>
inline const uint8_t* pixelAt(const BgraImage& s, int dx, int dy) {
    int u, v;
    if constexpr (ROT == 0) {
        u = dx;
        v = dy;
    } else if constexpr (ROT == 1) {
        u = dy;
        v = s.height - 1 - dx;
    } else if constexpr (ROT == 2) {
        u = s.width - 1 - dx;
        v = s.height - 1 - dy;
    } else {
        u = s.width - 1 - dy;
        v = dx;
    }
    return s.data + static_cast<size_t>(v) * static_cast<size_t>(s.stride) + static_cast<size_t>(u) * 4;
}

// Заранее посчитанные соседи и веса для билинейного масштабирования по одной оси.
struct Axis {
    std::vector<int> i0, i1, w;  // w — вес i1, 0..256
};

Axis makeAxis(int outN, int srcN) {
    Axis a;
    a.i0.resize(static_cast<size_t>(outN));
    a.i1.resize(static_cast<size_t>(outN));
    a.w.resize(static_cast<size_t>(outN));
    const double scale = static_cast<double>(srcN) / outN;
    for (int i = 0; i < outN; ++i) {
        double s = (i + 0.5) * scale - 0.5;
        if (s < 0) s = 0;
        int i0 = static_cast<int>(s);
        if (i0 > srcN - 1) i0 = srcN - 1;
        const int i1 = std::min(i0 + 1, srcN - 1);
        a.i0[static_cast<size_t>(i)] = i0;
        a.i1[static_cast<size_t>(i)] = i1;
        a.w[static_cast<size_t>(i)] = static_cast<int>((s - i0) * 256 + 0.5);
    }
    return a;
}

template <int ROT>
void convertScaled(const BgraImage& s, const Axis& ax, const Axis& ay, int outW, uint8_t* yPlane, uint8_t* uvPlane,
                   int pairBegin, int pairEnd) {
    for (int pr = pairBegin; pr < pairEnd; ++pr) {
        uint8_t* yRows[2] = {yPlane + static_cast<size_t>(2 * pr) * outW,
                             yPlane + static_cast<size_t>(2 * pr + 1) * outW};
        uint8_t* uvRow = uvPlane + static_cast<size_t>(pr) * outW;
        for (int x = 0; x < outW; x += 2) {
            int bs = 0, gs = 0, rs = 0;
            for (int dy = 0; dy < 2; ++dy) {
                const size_t oy = static_cast<size_t>(2 * pr + dy);
                const int y0 = ay.i0[oy], y1 = ay.i1[oy], wy = ay.w[oy];
                for (int dx = 0; dx < 2; ++dx) {
                    const size_t ox = static_cast<size_t>(x + dx);
                    const int x0 = ax.i0[ox], x1 = ax.i1[ox], wx = ax.w[ox];
                    const uint8_t* p00 = pixelAt<ROT>(s, x0, y0);
                    const uint8_t* p01 = pixelAt<ROT>(s, x1, y0);
                    const uint8_t* p10 = pixelAt<ROT>(s, x0, y1);
                    const uint8_t* p11 = pixelAt<ROT>(s, x1, y1);
                    int c[3];
                    for (int k = 0; k < 3; ++k) {
                        const int top = p00[k] * (256 - wx) + p01[k] * wx;
                        const int bot = p10[k] * (256 - wx) + p11[k] * wx;
                        c[k] = (top * (256 - wy) + bot * wy + 32768) >> 16;
                    }
                    yRows[dy][ox] = toY(c[2], c[1], c[0]);
                    bs += c[0];
                    gs += c[1];
                    rs += c[2];
                }
            }
            uvRow[x] = toU((rs + 2) >> 2, (gs + 2) >> 2, (bs + 2) >> 2);
            uvRow[x + 1] = toV((rs + 2) >> 2, (gs + 2) >> 2, (bs + 2) >> 2);
        }
    }
}

// Быстрый путь: без поворота и без масштаба.
void convertDirect(const BgraImage& s, int outW, uint8_t* yPlane, uint8_t* uvPlane, int pairBegin, int pairEnd) {
    for (int pr = pairBegin; pr < pairEnd; ++pr) {
        const uint8_t* src0 = s.data + static_cast<size_t>(2 * pr) * static_cast<size_t>(s.stride);
        const uint8_t* src1 = src0 + s.stride;
        uint8_t* y0 = yPlane + static_cast<size_t>(2 * pr) * outW;
        uint8_t* y1 = y0 + outW;
        uint8_t* uv = uvPlane + static_cast<size_t>(pr) * outW;
        for (int x = 0; x < outW; x += 2) {
            const uint8_t* a = src0 + x * 4;
            const uint8_t* b = src1 + x * 4;
            y0[x] = toY(a[2], a[1], a[0]);
            y0[x + 1] = toY(a[6], a[5], a[4]);
            y1[x] = toY(b[2], b[1], b[0]);
            y1[x + 1] = toY(b[6], b[5], b[4]);
            const int r = (a[2] + a[6] + b[2] + b[6] + 2) >> 2;
            const int g = (a[1] + a[5] + b[1] + b[5] + 2) >> 2;
            const int bl = (a[0] + a[4] + b[0] + b[4] + 2) >> 2;
            uv[x] = toU(r, g, bl);
            uv[x + 1] = toV(r, g, bl);
        }
    }
}

}  // namespace

void bgraToNv12(const BgraImage& src, Rotation rot, int outW, int outH, uint8_t* nv12, RowPool& pool) {
    int dw = 0, dh = 0;
    rotatedSize(src.width, src.height, rot, dw, dh);
    if (!src.data || dw < 2 || dh < 2 || outW < 2 || outH < 2) return;

    uint8_t* yPlane = nv12;
    uint8_t* uvPlane = nv12 + static_cast<size_t>(outW) * outH;
    const int pairs = outH / 2;

    if (rot == Rotation::R0 && dw == outW && dh == outH) {
        pool.run(pairs, [&](int b, int e) { convertDirect(src, outW, yPlane, uvPlane, b, e); });
        return;
    }

    const Axis ax = makeAxis(outW, dw);
    const Axis ay = makeAxis(outH, dh);
    switch (rot) {
        case Rotation::R0:
            pool.run(pairs, [&](int b, int e) { convertScaled<0>(src, ax, ay, outW, yPlane, uvPlane, b, e); });
            break;
        case Rotation::R90:
            pool.run(pairs, [&](int b, int e) { convertScaled<1>(src, ax, ay, outW, yPlane, uvPlane, b, e); });
            break;
        case Rotation::R180:
            pool.run(pairs, [&](int b, int e) { convertScaled<2>(src, ax, ay, outW, yPlane, uvPlane, b, e); });
            break;
        case Rotation::R270:
            pool.run(pairs, [&](int b, int e) { convertScaled<3>(src, ax, ay, outW, yPlane, uvPlane, b, e); });
            break;
    }
}
