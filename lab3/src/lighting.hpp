#pragma once
#include "scene.hpp"
#include <cstddef>

namespace cg {
using Vec4 = std::array<float, 4>;

constexpr float radians(float a) {
    return a * pi / 180.f;
}

inline Vec4 pack(Vec a, float w) {
    return {a.x, a.y, a.z, w};
}

// Направление взгляда или лучей света по yaw и pitch
inline Vec forward(float yaw, float pitch) {
    const float y = radians(yaw), p = radians(pitch);
    return {std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)};
}

// Матрица вида - обратное преобразование камеры
inline Mat camera_view(Vec eye, float yaw, float pitch, float roll) {
    return rotate(2, -radians(roll)) * rotate(0, -radians(pitch)) * rotate(1, radians(yaw)) *
           translate(eye * (-1));
}

struct Camera {
    Vec eye{3.5f, 2.55f, 6.6f};
    float yaw = -28, pitch = -17, roll = 0, fov = 46;
};

struct Material {
    Vec specular{.94f, .95f, 1};
    float gloss = 42;
};

// Структура одной модели в массиве динамического uniform-буфера
// Поля mat4 и vec4 имеют подходящий формат std140 для GLSL
struct alignas(16) Uniform {
    Mat viewProjection, transform, normalMatrix;
    Vec4 eye, ambient, dirRay, dirColorIntensity, specularGloss;
};

static_assert(sizeof(Uniform) == 272 && offsetof(Uniform, eye) == 192);

// Vulkan требует, чтобы смещение динамического UBO было кратно minUniformBufferOffsetAlignment
constexpr std::size_t aligned_size(std::size_t size, std::size_t alignment) {
    return alignment ? ((size + alignment - 1) / alignment) * alignment : size;
}
}
