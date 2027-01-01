#include "color.hpp"
#ifdef __APPLE__
#import <Metal/Metal.h>
#include <pyrowave_metal.h>
#else
#include <vulkan/vulkan.h>
#include <pyrowave.h>
#endif
namespace riox {
class Wavelet final : public Video {
  pyrowave_encoder enc = nullptr;
  pyrowave_decoder dec = nullptr;
#ifdef __APPLE__
  id<MTLDevice> gpu;
  id<MTLCommandQueue> queue;
  id<MTLTexture> texture[3];
#endif
  pyrowave_cpu_buffer buffers(Planes &p) {
    pyrowave_cpu_buffer b{};
    b.width = p.width;
    b.height = p.height;
    b.format = PYROWAVE_CPU_BUFFER_FORMAT_YUV444P;
    for (int i = 0; i < 3; i++) {
      b.data[i] = p.p[i];
      b.row_stride_in_bytes[i] = p.width;
      b.plane_size_in_bytes[i] = p.width * p.height;
    }
    return b;
  }

public:
  pyrowave_device device = nullptr;
  Wavelet() {
#ifdef __APPLE__
    gpu = MTLCreateSystemDefaultDevice();
    if (!gpu || !pyrowave_device_is_supported((__bridge void *)gpu))
      return;
    queue = [gpu newCommandQueue];
    pyrowave_device_create_info info{};
    info.mtl_device = (__bridge void *)gpu;
    if (queue && pyrowave_device_create(&info, &device) != PYROWAVE_SUCCESS)
      device = nullptr;
#else
    if (pyrowave_create_default_device(&device) != PYROWAVE_SUCCESS)
      device = nullptr;
#endif
  }
  ~Wavelet() {
    if (enc)
      pyrowave_encoder_destroy(enc);
    if (dec)
      pyrowave_decoder_destroy(dec);
    if (device)
      pyrowave_device_destroy(device);
  }
  Bytes encode(const Image &image) override {
    if (!enc) {
      pyrowave_encoder_create_info info{device, int(image.w), int(image.h),
                                        PYROWAVE_CHROMA_SUBSAMPLING_444};
      if (pyrowave_encoder_create(&info, &enc))
        return {};
    }
    Planes p(image.w, image.h, 1);
    p.convert(image);
    auto buf = buffers(p);
    pyrowave_rate_control rate{std::max<size_t>(65536, image.w * image.h / 2)};
    if (pyrowave_encoder_encode_cpu(enc, &buf, &rate))
      return {};
    size_t n = 0;
    if (pyrowave_encoder_compute_num_packets(enc, rate.maximum_bitstream_size,
                                             &n) ||
        n != 1)
      return {};
    Bytes data(rate.maximum_bitstream_size);
    pyrowave_packet packet{};
    if (pyrowave_encoder_packetize(enc, &packet, data.size(), &n, data.data(),
                                   data.size()) ||
        n != 1 || packet.offset || packet.size > data.size())
      return {};
    data.resize(packet.size);
    return data;
  }
  Image decode(const Bytes &data, uint32_t w, uint32_t h) override {
    if (!dec) {
      pyrowave_decoder_create_info info{};
      info.device = device;
      info.width = w;
      info.height = h;
      info.chroma = PYROWAVE_CHROMA_SUBSAMPLING_444;
      if (pyrowave_decoder_create(&info, &dec))
        return {};
    }
    pyrowave_decoder_clear(dec);
    if (pyrowave_decoder_push_packet(dec, data.data(), data.size()) ||
        !pyrowave_decoder_decode_is_ready(dec, false))
      return {};
    Planes p(w, h, 1);
#ifdef __APPLE__
    @autoreleasepool {
      auto cmd = [queue commandBuffer];
      pyrowave_gpu_buffers b{};
      for (int i = 0; i < 3; i++) {
        if (!texture[i]) {
          auto desc = [MTLTextureDescriptor
              texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm
                                           width:w
                                          height:h
                                       mipmapped:NO];
          desc.usage = MTLTextureUsageShaderWrite;
          desc.storageMode = MTLStorageModeShared;
          texture[i] = [gpu newTextureWithDescriptor:desc];
        }
        b.planes[i] = (__bridge void *)texture[i];
      }
      if (pyrowave_decoder_decode_gpu_buffer(dec, (__bridge void *)cmd, &b))
        return {};
      [cmd commit];
      [cmd waitUntilCompleted];
      if (cmd.status != MTLCommandBufferStatusCompleted)
        return {};
      for (int i = 0; i < 3; i++)
        [texture[i] getBytes:p.p[i]
                 bytesPerRow:w
                  fromRegion:MTLRegionMake2D(0, 0, w, h)
                 mipmapLevel:0];
    }
#else
    auto b = buffers(p);
    if (pyrowave_decoder_decode_cpu_buffer_synchronous(dec, &b))
      return {};
#endif
    return Planes::rgb(w, h, 1, p.p, w, w);
  }
};
std::unique_ptr<Video> makeWave() {
#ifdef __APPLE__
  @autoreleasepool {
#endif
    auto p = std::make_unique<Wavelet>();
    if (!p->device)
      return {};
    return p;
#ifdef __APPLE__
  }
#endif
}
} // namespace riox
