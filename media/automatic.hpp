#pragma once
#include "fusion.hpp"
#include <set>
namespace riox {
struct AutoWindow {
  Window window;
  std::string handle;
};
struct AutoCapture {
  virtual ~AutoCapture() = default;
  virtual void pump() = 0;
  virtual uint32_t node() const = 0;
  virtual uint64_t serial() const { return 0; }
  virtual bool closed() const = 0;
};
struct AutoSource {
  virtual ~AutoSource() = default;
  virtual std::vector<AutoWindow> list(const std::set<std::string> &apps) = 0;
  virtual std::unique_ptr<AutoCapture> open(const AutoWindow &) = 0;
};
std::unique_ptr<AutoSource> kdeCapture();
std::unique_ptr<AutoSource> gnomeCapture();
} // namespace riox
