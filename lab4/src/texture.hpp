#pragma once
#include <cstdint>
#include <filesystem>
#include <vector>

namespace cg {
// Декодированное изображение: 4 канала RGBA, строки идут сверху вниз
struct ImageRgba {
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
};

ImageRgba read_image(const std::filesystem::path& path);
}
