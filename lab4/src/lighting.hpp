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

// LookAt строит матрицу вида из положения наблюдателя, цели и направления вверх
inline Mat look_at(Vec eye, Vec target, Vec up) {
    const Vec f = unit(target - eye);
    // Если направление почти вертикальное, меняем вспомогательную ось, избегая вырождения
    if (std::abs(dot(f, unit(up))) > .98f) {
        up = {0, 0, 1};
    }
    const Vec r = unit(cross(f, up));
    const Vec u = cross(r, f);
    Mat m = identity();
    m.at(0, 0) = r.x;
    m.at(0, 1) = r.y;
    m.at(0, 2) = r.z;
    m.at(0, 3) = -dot(r, eye);
    m.at(1, 0) = u.x;
    m.at(1, 1) = u.y;
    m.at(1, 2) = u.z;
    m.at(1, 3) = -dot(u, eye);
    m.at(2, 0) = -f.x;
    m.at(2, 1) = -f.y;
    m.at(2, 2) = -f.z;
    m.at(2, 3) = dot(f, eye);
    return m;
}

// У направленного света лучи параллельны, поэтому нужна ортографическая проекция
inline Mat sun_view_projection(Vec ray, float halfExtent) {
    const Vec target{0, .5f, 0};
    const Vec eye = target - unit(ray) * 12.f;
    return orthographic(halfExtent, 1.f, .1f, 30.f) * look_at(eye, target, {0, 1, 0});
}

struct Camera {
    Vec eye{4.2f, 4.1f, 7.0f};
    float yaw = -31, pitch = -24, roll = 0, fov = 43;
};

struct Material {
    Vec specular{.94f, .95f, 1};
    float gloss = 42;
};

// Структура одной модели в массиве динамического uniform-буфера
// Поля mat4 и vec4 имеют подходящий формат std140 для GLSL
struct alignas(16) Uniform {
    Mat viewProjection, transform, normalMatrix, lightViewProjection;
    Vec4 eye, ambient, dirRay, dirColorIntensity, specularGloss;
    // surface.a выбирает альбедо из текстуры (1) или постоянный цвет пола (0)
    Vec4 surface, shadowParams; // shadowParams.x - bias, .y - включение показа теней
};

static_assert(sizeof(Uniform) == 368 && offsetof(Uniform, eye) == 256 &&
              offsetof(Uniform, shadowParams) == 352);

// Vulkan требует, чтобы смещение динамического UBO было кратно minUniformBufferOffsetAlignment
constexpr std::size_t aligned_size(std::size_t size, std::size_t alignment) {
    return alignment ? ((size + alignment - 1) / alignment) * alignment : size;
}
}
