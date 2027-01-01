#include "codecs.hpp"
#import <VideoToolbox/VideoToolbox.h>

namespace riox {
namespace {
// Use a hardware-only session. Unsupported dimensions and resource exhaustion
// fall back to the portable encoder without changing the negotiated bitstream.
class Hardware final : public Video {
  VTCompressionSessionRef session = nullptr;
  int64_t pts = 0;
  Bytes encoded;
  static void receive(void *opaque, void *, OSStatus status,
                      VTEncodeInfoFlags flags, CMSampleBufferRef sample) {
    if (status || !sample || (flags & kVTEncodeInfo_FrameDropped))
      return;
    auto format = CMSampleBufferGetFormatDescription(sample);
    Bytes packet;
    auto append = [&](const uint8_t *p, size_t size) {
      packet.insert(packet.end(), {0, 0, 0, 1});
      packet.insert(packet.end(), p, p + size);
    };
    CFArrayRef attrs = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    bool key = !attrs || !CFArrayGetCount(attrs) ||
               !CFDictionaryContainsKey(
                   (CFDictionaryRef)CFArrayGetValueAtIndex(attrs, 0),
                   kCMSampleAttachmentKey_NotSync);
    int header = 0;
    size_t count = 1;
    for (size_t i = 0; i < count; i++) {
      const uint8_t *p = nullptr;
      size_t size = 0;
      if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(
              format, i, &p, &size, &count, &header) ||
          header != 4)
        return;
      if (!key)
        break;
      append(p, size);
    }
    auto block = CMSampleBufferGetDataBuffer(sample);
    if (!block)
      return;
    Bytes avcc(CMBlockBufferGetDataLength(block));
    if (CMBlockBufferCopyDataBytes(block, 0, avcc.size(), avcc.data()))
      return;
    Reader reader{avcc};
    while (reader.left()) {
      if (reader.left() < 4)
        return;
      size_t len = reader.get();
      if (!len || len > reader.left())
        return;
      append(avcc.data() + reader.pos, len);
      reader.pos += len;
    }
    static_cast<Hardware *>(opaque)->encoded.swap(packet);
  }

public:
  ~Hardware() {
    if (session) {
      VTCompressionSessionInvalidate(session);
      CFRelease(session);
    }
  }
  Bytes encode(const Image &im) override {
    @autoreleasepool {
      if (!session) {
        NSDictionary *spec = @{
          (__bridge NSString *)
          kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder :
              @YES
        };
        NSDictionary *attributes = @{
          (__bridge NSString *)
          kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
          (__bridge NSString *)kCVPixelBufferIOSurfacePropertiesKey : @{}
        };
        if (VTCompressionSessionCreate(nullptr, im.w, im.h,
                                       kCMVideoCodecType_H264,
                                       (__bridge CFDictionaryRef)spec,
                                       (__bridge CFDictionaryRef)attributes,
                                       nullptr, receive, this, &session))
          return {};
        if (VTSessionSetProperty(session, kVTCompressionPropertyKey_RealTime,
                                 kCFBooleanTrue) ||
            VTSessionSetProperty(session,
                                 kVTCompressionPropertyKey_AllowFrameReordering,
                                 kCFBooleanFalse) ||
            VTSessionSetProperty(session,
                                 kVTCompressionPropertyKey_ProfileLevel,
                                 kVTProfileLevel_H264_Baseline_AutoLevel))
          return {};
        VTSessionSetProperty(session,
                             kVTCompressionPropertyKey_MaxKeyFrameInterval,
                             (__bridge CFNumberRef) @60);
        VTSessionSetProperty(session, kVTCompressionPropertyKey_AverageBitRate,
                             (__bridge CFNumberRef) @(std::clamp(
                                 int(im.w * im.h * 6), 600000, 32000000)));
        if (VTCompressionSessionPrepareToEncodeFrames(session))
          return {};
      }
      CVPixelBufferRef pix = nullptr;
      auto pool = VTCompressionSessionGetPixelBufferPool(session);
      if (!pool || CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &pix))
        return {};
      if (CVPixelBufferLockBaseAddress(pix, 0)) {
        CFRelease(pix);
        return {};
      }
      for (unsigned y = 0; y < im.h; y++)
        memcpy((uint8_t *)CVPixelBufferGetBaseAddress(pix) +
                   y * CVPixelBufferGetBytesPerRow(pix),
               im.bgra.data() + y * im.w * 4, im.w * 4);
      CVPixelBufferUnlockBaseAddress(pix, 0);
      encoded.clear();
      auto rc = VTCompressionSessionEncodeFrame(
          session, pix, CMTimeMake(pts++, 30), CMTimeMake(1, 30), nullptr,
          nullptr, nullptr);
      CFRelease(pix);
      if (rc || VTCompressionSessionCompleteFrames(session, kCMTimeInvalid))
        return {};
      return std::move(encoded);
    }
  }
  Image decode(const Bytes &, uint32_t, uint32_t) override { return {}; }
};
} // namespace
std::unique_ptr<Video> makeHardware() { return std::make_unique<Hardware>(); }
} // namespace riox
