#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace cg {
constexpr float pi = 3.14159265358979323846f;

struct Vec {
    float x = 0, y = 0, z = 0;
};

inline Vec operator+(Vec a, Vec b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec operator-(Vec a, Vec b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec operator*(Vec a, float s) {
    return {a.x * s, a.y * s, a.z * s};
}

inline float dot(Vec a, Vec b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec cross(Vec a, Vec b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vec unit(Vec v) {
    return v * (1 / std::sqrt(dot(v, v)));
}

// Храним матрицу по столбцам; формат памяти совпадает с GLSL mat4
struct alignas(16) Mat {
    float a[16]{};

    float& at(int r, int c) {
        return a[4 * c + r];
    }

    float at(int r, int c) const {
        return a[4 * c + r];
    }
};

inline Mat identity() {
    Mat m;
    for (int i = 0; i < 4; ++i) {
        m.at(i, i) = 1;
    }
    return m;
}

inline Mat operator*(Mat a, Mat b) {
    Mat m;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            for (int k = 0; k < 4; ++k) {
                m.at(r, c) += a.at(r, k) * b.at(k, c);
            }
        }
    }
    return m;
}

inline std::array<float, 4> operator*(Mat a, std::array<float, 4> b) {
    std::array<float, 4> v{};
    for (int r = 0; r < 4; ++r) {
        for (int k = 0; k < 4; ++k) {
            v[r] += a.at(r, k) * b[k];
        }
    }
    return v;
}

inline Mat translate(Vec t) {
    Mat m = identity();
    m.at(0, 3) = t.x;
    m.at(1, 3) = t.y;
    m.at(2, 3) = t.z;
    return m;
}

inline Mat scale(Vec s) {
    Mat m = identity();
    m.at(0, 0) = s.x;
    m.at(1, 1) = s.y;
    m.at(2, 2) = s.z;
    return m;
}

inline Mat rotate(int axis, float a) {
    Mat m = identity();
    const int i = (axis + 1) % 3, j = (axis + 2) % 3;
    m.at(i, i) = m.at(j, j) = std::cos(a);
    m.at(i, j) = -std::sin(a);
    m.at(j, i) = std::sin(a);
    return m;
}

// Составное вращение по углам Эйлера: X, затем Y, затем Z
inline Mat rotation(Vec d) {
    return rotate(2, d.z * pi / 180) * rotate(1, d.y * pi / 180) * rotate(0, d.x * pi / 180);
}

// Модельная матрица T*R*S: сначала масштаб, затем поворот и перенос
inline Mat model(Vec t, Vec d, Vec s) {
    return translate(t) * rotation(d) * scale(s);
}

// Перспективная проекция: размер зависит от глубины, w = -z камеры
inline Mat perspective(float fov, float aspect, float n, float f) {
    Mat m;
    const float k = 1 / std::tan(fov / 2);
    // Учитываем пропорции области вывода и направление оси Y в Vulkan
    m.at(0, 0) = k / aspect;
    m.at(1, 1) = -k;
    // Отображаем глубину в диапазон Vulkan [0; 1]
    m.at(2, 2) = f / (n - f);
    m.at(2, 3) = f * n / (n - f);
    m.at(3, 2) = -1;
    return m;
}

// Ортографическая проекция сохраняет видимые размеры независимо от глубины
inline Mat orthographic(float h, float aspect, float n, float f) {
    Mat m = identity();
    m.at(0, 0) = 1 / (h * aspect);
    m.at(1, 1) = -1 / h;
    m.at(2, 2) = 1 / (n - f);
    m.at(2, 3) = n / (n - f);
    return m;
}

struct Vec2 {
    float u = 0, v = 0;
};

struct Vertex {
    Vec p, n;
    Vec2 uv;
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

Mesh make_octahedron();
Mesh make_floor();
}
