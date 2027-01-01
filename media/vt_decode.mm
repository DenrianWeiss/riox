#include "hw.hpp"
#import <VideoToolbox/VideoToolbox.h>
namespace riox {
namespace {
struct VT final : HardwareDecoder {
  CMVideoFormatDescriptionRef format = nullptr;
  VTDecompressionSessionRef session = nullptr;
  ~VT() {
    if (session) {
      VTDecompressionSessionInvalidate(session);
      CFRelease(session);
    }
    if (format)
      CFRelease(format);
  }
  const char *name() const override { return "VideoToolbox"; }
  bool open(const Bytes &sps, const Bytes &pps, unsigned w, unsigned h) {
    if (sps.empty() || pps.empty())
      return false;
    const uint8_t *sets[] = {sps.data(), pps.data()};
    size_t lengths[] = {sps.size(), pps.size()};
    if (CMVideoFormatDescriptionCreateFromH264ParameterSets(
            nullptr, 2, sets, lengths, 4, &format))
      return false;
    auto size = CMVideoFormatDescriptionGetDimensions(format);
    if (size.width != int(w) || size.height != int(h))
      return false;
    NSDictionary *spec = @{
      (__bridge NSString *)
      kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder : @YES
    };
    NSDictionary *attrs = @{
      (__bridge NSString *)
      kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)
    };
    VTDecompressionOutputCallbackRecord record{receive, nullptr};
    return !VTDecompressionSessionCreate(
        nullptr, format, (__bridge CFDictionaryRef)spec,
        (__bridge CFDictionaryRef)attrs, &record, &session);
  }
  static void receive(void *, void *opaque, OSStatus status, VTDecodeInfoFlags,
                      CVImageBufferRef pix, CMTime, CMTime) {
    auto &out = *static_cast<Image *>(opaque);
    if (status || !pix || CVPixelBufferGetWidth(pix) != out.w ||
        CVPixelBufferGetHeight(pix) != out.h ||
        CVPixelBufferGetPixelFormatType(pix) != kCVPixelFormatType_32BGRA ||
        CVPixelBufferLockBaseAddress(pix, kCVPixelBufferLock_ReadOnly))
      return;
    auto src = (uint8_t *)CVPixelBufferGetBaseAddress(pix);
    auto stride = CVPixelBufferGetBytesPerRow(pix);
    if (src && stride >= out.w * 4) {
      out.bgra.resize(size_t(out.w) * out.h * 4);
      for (unsigned y = 0; y < out.h; y++)
        memcpy(out.bgra.data() + y * out.w * 4, src + y * stride, out.w * 4);
    }
    CVPixelBufferUnlockBaseAddress(pix, kCVPixelBufferLock_ReadOnly);
  }
  Image decode(const Bytes &bytes, uint32_t w, uint32_t h) override {
    @autoreleasepool {
      // Annex B to length-prefixed NAL units, with parameter sets out of band.
      Writer sample;
      Bytes sps, pps;
      auto start = [&](size_t i) {
        while (i + 2 < bytes.size()) {
          if (!bytes[i] && !bytes[i + 1] && bytes[i + 2] == 1)
            return i;
          ++i;
        }
        return bytes.size();
      };
      size_t pos = start(0);
      while (pos < bytes.size()) {
        size_t first = pos + 3;
        pos = start(first);
        auto end = pos;
        while (end > first && !bytes[end - 1])
          end--;
        if (end <= first)
          return {};
        int kind = bytes[first] & 31;
        if (kind == 7 || kind == 8)
          (kind == 7 ? sps : pps)
              .assign(bytes.begin() + first, bytes.begin() + end);
        else {
          sample.put(end - first);
          sample.data.insert(sample.data.end(), bytes.begin() + first,
                             bytes.begin() + end);
        }
      }
      if (sample.data.empty() || (!session && !open(sps, pps, w, h)))
        return {};
      CMBlockBufferRef block = nullptr;
      CMSampleBufferRef buf = nullptr;
      size_t n = sample.data.size();
      if (CMBlockBufferCreateWithMemoryBlock(nullptr, sample.data.data(), n,
                                             kCFAllocatorNull, nullptr, 0, n, 0,
                                             &block))
        return {};
      auto rc = CMSampleBufferCreateReady(nullptr, block, format, 1, 0, nullptr,
                                          1, &n, &buf);
      CFRelease(block);
      if (rc)
        return {};
      Image out{w, h, {}};
      rc = VTDecompressionSessionDecodeFrame(session, buf, 0, &out, nullptr);
      VTDecompressionSessionWaitForAsynchronousFrames(session);
      CFRelease(buf);
      return rc ? Image{} : std::move(out);
    }
  }
};
} // namespace
std::unique_ptr<HardwareDecoder> platformDecoder() {
  return std::make_unique<VT>();
}
} // namespace riox
