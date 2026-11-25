#pragma once
// Перевод кадра экрана (BGRA) в NV12 для видеокодировщика: масштаб, поворот, цвет BT.709.
// Работает в несколько потоков — строки кадра делятся между ядрами процессора.

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

enum class Rotation { R0 = 0, R90 = 1, R180 = 2, R270 = 3 };

// Простой пул потоков: run() делит диапазон [0, count) на куски и ждёт, пока все обработаются.
class RowPool {
public:
    explicit RowPool(unsigned threads = 0);  // 0 — по числу ядер
    ~RowPool();
    RowPool(const RowPool&) = delete;
    RowPool& operator=(const RowPool&) = delete;

    void run(int count, const std::function<void(int begin, int end)>& fn);

private:
    void worker();
    void work();

    std::vector<std::thread> threads_;
    std::mutex mu_;
    std::condition_variable wake_;
    std::condition_variable done_;
    const std::function<void(int, int)>* job_ = nullptr;
    int count_ = 0;
    int next_ = 0;
    int chunk_ = 1;
    int active_ = 0;
    uint64_t generation_ = 0;
    bool quit_ = false;
};

struct BgraImage {
    const uint8_t* data = nullptr;
    int width = 0;   // размер исходного изображения (до поворота)
    int height = 0;
    int stride = 0;  // байт в строке
};

// Размер изображения после поворота (каким его видит пользователь).
inline void rotatedSize(int w, int h, Rotation r, int& outW, int& outH) {
    const bool swap = r == Rotation::R90 || r == Rotation::R270;
    outW = swap ? h : w;
    outH = swap ? w : h;
}

// outW и outH должны быть чётными; nv12 — буфер outW*outH*3/2 байт.
void bgraToNv12(const BgraImage& src, Rotation rot, int outW, int outH, uint8_t* nv12, RowPool& pool);
