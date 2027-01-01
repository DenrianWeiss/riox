#pragma once
#include "core.hpp"
#include <filesystem>
namespace riox {
namespace fs = std::filesystem;
using Roots = std::vector<fs::path>;
std::string appIdentity(const fs::path &);
void openProgram(const fs::path &);
Browser programBrowser(const Policy &, Roots);
void serveApps(const Policy &, const Roots &);
} // namespace riox
