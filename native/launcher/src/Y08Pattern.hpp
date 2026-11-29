#pragma once
#include <cstdint>
#include <stdexcept>
#include <vector>
namespace penchat {
inline std::vector<std::uint32_t> y08Pattern(int width, int height) {
  if (width < 2 || height < 2 || width > 4096 || height > 4096 ||
      std::uint64_t(width) * height > 4 * 1024 * 1024)
    throw std::runtime_error("Invalid Y08 pattern geometry");
  const std::uint32_t colors[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00};
  std::vector<std::uint32_t> pixels(std::size_t(width) * height);
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x)
      pixels[std::size_t(y) * width + x] = colors[(y >= height/2) * 2 + (x >= width/2)];
  return pixels;
}
}
