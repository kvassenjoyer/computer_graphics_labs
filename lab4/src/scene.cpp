#include "scene.hpp"

namespace cg {
Mesh make_octahedron() {
    constexpr Vec points[]{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    Mesh mesh;
    mesh.vertices.reserve(24);
    mesh.indices.reserve(24);

    // По одной точке с каждой оси: всего 2*2*2 = 8 треугольных граней
    for (int x = 0; x < 2; ++x) {
        for (int y = 2; y < 4; ++y) {
            for (int z = 4; z < 6; ++z) {
                const Vec a = points[x];
                Vec b = points[y], c = points[z];
                Vec n = cross(b - a, c - a);
                // При необходимости меняем порядок обхода, чтобы нормаль смотрела наружу
                if (dot(n, a + b + c) < 0) {
                    const Vec tmp = b;
                    b = c;
                    c = tmp;
                    n = n * (-1);
                }
                n = unit(n);
                // Три UV-точки покрывают треугольную область единственной текстуры
                // Для каждой грани используем её собственные вершины, поэтому UV могут различаться на швах
                const Vec face[]{a, b, c};
                constexpr Vec2 uv[]{{.5f, 0.f}, {0.f, 1.f}, {1.f, 1.f}};
                for (int i = 0; i < 3; ++i) {
                    mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
                    mesh.vertices.push_back({face[i], n, uv[i]});
                }
            }
        }
    }
    return mesh;
}

// Пол - горизонтальный квадрат, состоящий из двух треугольников
Mesh make_floor() {
    constexpr float half = 3.5f;
    Mesh mesh;
    mesh.vertices = {{{-half, 0, -half}, {0, 1, 0}, {0, 0}},
                     {{half, 0, -half}, {0, 1, 0}, {1, 0}},
                     {{half, 0, half}, {0, 1, 0}, {1, 1}},
                     {{-half, 0, half}, {0, 1, 0}, {0, 1}}};
    // Обход треугольников согласован с нормалью (правая система координат)
    mesh.indices = {0, 2, 1, 0, 3, 2};
    return mesh;
}
}
