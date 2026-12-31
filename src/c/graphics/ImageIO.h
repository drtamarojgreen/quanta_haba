// ImageIO.h - minimal PNG / PPM writers (no external dependencies).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace hg {

// rgba: width*height*4 bytes, top row first.
bool writePng(const std::string& path, const uint8_t* rgba, int width, int height, std::string& err);
std::vector<uint8_t> encodePng(const uint8_t* rgba, int width, int height);
bool writePpm(const std::string& path, const uint8_t* rgba, int width, int height, std::string& err);

} // namespace hg
