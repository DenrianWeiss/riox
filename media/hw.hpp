#pragma once
#include "codecs.hpp"
namespace riox {
struct HardwareDecoder {
  virtual ~HardwareDecoder() = default;
  virtual Image decode(const Bytes &, uint32_t, uint32_t) = 0;
  virtual const char *name() const = 0;
};
std::unique_ptr<HardwareDecoder> platformDecoder();
} // namespace riox
