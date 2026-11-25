import AVFoundation
import CoreMedia
import Foundation

/// Видео с ПК: H.264 (Annex B) -> аппаратный декодер iPad -> экран.
/// Кадры показываются сразу по приходу, без буфера воспроизведения — ради минимальной задержки.
final class VideoPipe {
    static let shared = VideoPipe()

    private let lock = NSLock()
    private var renderer: AVSampleBufferVideoRenderer?
    private var format: CMVideoFormatDescription?
    private var sps: [UInt8] = []
    private var pps: [UInt8] = []
    private var waitingForKeyframe = true
    private var forceRec709 = true  // кодировщик Windows не пишет цветовое пространство — задаём BT.709 сами
    private var overrideFailed = false
    private var frameCount = 0

    private init() {}

    func attach(_ renderer: AVSampleBufferVideoRenderer) {
        lock.lock()
        self.renderer = renderer
        lock.unlock()
    }

    /// Сбросить декодер (новый поток, переподключение, выключение видео).
    func reset() {
        lock.lock()
        renderer?.flush()
        format = nil
        sps = []
        pps = []
        waitingForKeyframe = true
        lock.unlock()
    }

    /// Сколько кадров показано с прошлого вызова (для счётчика к/с).
    func takeFrameCount() -> Int {
        lock.lock()
        defer { lock.unlock() }
        let n = frameCount
        frameCount = 0
        return n
    }

    /// Обработать сообщение VideoFrame. Возвращает true, если нужен опорный кадр от ПК.
    func handleFrame(_ payload: [UInt8]) -> Bool {
        // [u32 номер][u64 время][u8 флаги][Annex B...]
        guard payload.count > 13 else { return false }
        let nals = VideoPipe.splitAnnexB(payload, from: 13)

        var slices: [ArraySlice<UInt8>] = []
        var hasIDR = false
        var newSPS: [UInt8]?
        var newPPS: [UInt8]?
        for nal in nals {
            guard let first = nal.first else { continue }
            switch first & 0x1F {
            case 7: newSPS = Array(nal)
            case 8: newPPS = Array(nal)
            case 5:
                hasIDR = true
                slices.append(nal)
            case 1, 2, 3, 4:
                slices.append(nal)
            default:
                break  // SEI, AUD и прочее декодеру не нужны
            }
        }

        lock.lock()
        defer { lock.unlock() }

        if let s = newSPS, let p = newPPS, s != sps || p != pps || format == nil {
            sps = s
            pps = p
            format = makeFormat()
        }
        guard let renderer = renderer else { return false }
        guard let format = format else { return true }
        if waitingForKeyframe && !hasIDR { return true }
        guard !slices.isEmpty, let sample = VideoPipe.makeSampleBuffer(slices, format: format) else { return false }

        if renderer.requiresFlushToResumeDecoding {
            // После сворачивания приложения декодер нужно перезапустить с опорного кадра.
            renderer.flush()
            waitingForKeyframe = true
            return true
        }
        if renderer.status == .failed {
            // Декодер споткнулся. Если виноват наш цветовой «костыль» — больше его не используем.
            if forceRec709 && !overrideFailed {
                overrideFailed = true
                forceRec709 = false
                self.format = makeFormat()
            }
            renderer.flush()
            waitingForKeyframe = true
            return true
        }
        renderer.enqueue(sample)
        waitingForKeyframe = false
        frameCount += 1
        return false
    }

    // MARK: - H.264

    /// Делит поток Annex B (00 00 01 / 00 00 00 01) на NAL-блоки.
    static func splitAnnexB(_ b: [UInt8], from start: Int) -> [ArraySlice<UInt8>] {
        var result: [ArraySlice<UInt8>] = []
        var i = start
        var nalStart = -1
        let n = b.count
        while i + 2 < n {
            if b[i] == 0 && b[i + 1] == 0 && b[i + 2] == 1 {
                if nalStart >= 0 {
                    var end = i
                    while end > nalStart && b[end - 1] == 0 { end -= 1 }  // ноль от 4-байтового стартового кода
                    if end > nalStart { result.append(b[nalStart..<end]) }
                }
                i += 3
                nalStart = i
            } else {
                i += 1
            }
        }
        if nalStart >= 0 && nalStart < n {
            result.append(b[nalStart..<n])
        }
        return result
    }

    private func makeFormat() -> CMVideoFormatDescription? {
        guard !sps.isEmpty, !pps.isEmpty else { return nil }
        var desc: CMFormatDescription?
        let spsCount = sps.count
        let ppsCount = pps.count
        let status: OSStatus = sps.withUnsafeBufferPointer { s in
            pps.withUnsafeBufferPointer { p in
                let pointers: [UnsafePointer<UInt8>] = [s.baseAddress!, p.baseAddress!]
                let sizes: [Int] = [spsCount, ppsCount]
                return CMVideoFormatDescriptionCreateFromH264ParameterSets(
                    allocator: kCFAllocatorDefault,
                    parameterSetCount: 2,
                    parameterSetPointers: pointers,
                    parameterSetSizes: sizes,
                    nalUnitHeaderLength: 4,
                    formatDescriptionOut: &desc)
            }
        }
        guard status == noErr, let base = desc else { return nil }
        if forceRec709, let tagged = VideoPipe.withRec709(base) {
            return tagged
        }
        return base
    }

    /// Добавляет описанию потока цветовое пространство BT.709, если его нет в самом потоке.
    private static func withRec709(_ d: CMVideoFormatDescription) -> CMVideoFormatDescription? {
        var ext = (CMFormatDescriptionGetExtensions(d) as? [String: Any]) ?? [:]
        if ext[kCMFormatDescriptionExtension_YCbCrMatrix as String] != nil { return nil }
        ext[kCMFormatDescriptionExtension_YCbCrMatrix as String] = kCMFormatDescriptionYCbCrMatrix_ITU_R_709_2
        ext[kCMFormatDescriptionExtension_ColorPrimaries as String] = kCMFormatDescriptionColorPrimaries_ITU_R_709_2
        ext[kCMFormatDescriptionExtension_TransferFunction as String] = kCMFormatDescriptionTransferFunction_ITU_R_709_2
        ext[kCMFormatDescriptionExtension_FullRangeVideo as String] = false
        let dims = CMVideoFormatDescriptionGetDimensions(d)
        var out: CMVideoFormatDescription?
        let status = CMVideoFormatDescriptionCreate(
            allocator: kCFAllocatorDefault,
            codecType: kCMVideoCodecType_H264,
            width: dims.width,
            height: dims.height,
            extensions: ext as CFDictionary,
            formatDescriptionOut: &out)
        return status == noErr ? out : nil
    }

    private static func makeSampleBuffer(_ nals: [ArraySlice<UInt8>], format: CMVideoFormatDescription) -> CMSampleBuffer? {
        // Annex B -> AVCC: перед каждым NAL — его длина (4 байта, big-endian).
        var avcc = [UInt8]()
        avcc.reserveCapacity(nals.reduce(0) { $0 + $1.count + 4 })
        for nal in nals {
            let len = UInt32(nal.count)
            avcc.append(UInt8(truncatingIfNeeded: len >> 24))
            avcc.append(UInt8(truncatingIfNeeded: len >> 16))
            avcc.append(UInt8(truncatingIfNeeded: len >> 8))
            avcc.append(UInt8(truncatingIfNeeded: len))
            avcc.append(contentsOf: nal)
        }

        var block: CMBlockBuffer?
        var status = CMBlockBufferCreateWithMemoryBlock(
            allocator: kCFAllocatorDefault,
            memoryBlock: nil,
            blockLength: avcc.count,
            blockAllocator: kCFAllocatorDefault,
            customBlockSource: nil,
            offsetToData: 0,
            dataLength: avcc.count,
            flags: kCMBlockBufferAssureMemoryNowFlag,
            blockBufferOut: &block)
        guard status == kCMBlockBufferNoErr, let blockBuffer = block else { return nil }
        status = avcc.withUnsafeBytes { raw in
            CMBlockBufferReplaceDataBytes(
                with: raw.baseAddress!,
                blockBuffer: blockBuffer,
                offsetIntoDestination: 0,
                dataLength: avcc.count)
        }
        guard status == kCMBlockBufferNoErr else { return nil }

        var sample: CMSampleBuffer?
        var sampleSize = avcc.count
        status = CMSampleBufferCreateReady(
            allocator: kCFAllocatorDefault,
            dataBuffer: blockBuffer,
            formatDescription: format,
            sampleCount: 1,
            sampleTimingEntryCount: 0,
            sampleTimingArray: nil,
            sampleSizeEntryCount: 1,
            sampleSizeArray: &sampleSize,
            sampleBufferOut: &sample)
        guard status == noErr, let sampleBuffer = sample else { return nil }

        // Показать сразу, без расписания воспроизведения.
        if let attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: true),
           CFArrayGetCount(attachments) > 0 {
            let dict = unsafeBitCast(CFArrayGetValueAtIndex(attachments, 0), to: CFMutableDictionary.self)
            CFDictionarySetValue(dict,
                                 Unmanaged.passUnretained(kCMSampleAttachmentKey_DisplayImmediately).toOpaque(),
                                 Unmanaged.passUnretained(kCFBooleanTrue).toOpaque())
        }
        return sampleBuffer
    }
}
