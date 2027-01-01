#pragma once
#include "srvx.h"
#include <chrono>
#include <string>
#include <thread>

namespace riox {
// An exiting publisher may still own its binding until its pending accept
// finishes. Never take over a live publisher or retry permission failures.
inline int registerDesktop(srvx_client *client, const char *type,
                           uint32_t *number) {
  using namespace std::chrono;
  const auto deadline = steady_clock::now() + seconds(6);
  for (;;) {
    int status = srvx_service_register(client, type, "desktop", 1, number);
    if (!status || std::string(srvx_error_code()) != "SERVICE_INSTANCE_ACTIVE" ||
        steady_clock::now() >= deadline)
      return status;
    std::this_thread::sleep_for(milliseconds(150));
  }
}
} // namespace riox
