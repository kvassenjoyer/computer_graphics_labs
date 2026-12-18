#include "scene.hpp"

namespace cg {
Mesh make_octahedron() {
    Mesh mesh;

    constexpr Vec points[]{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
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
                // Отдельные записи для каждой грани сохраняют плоские нормали
                for (Vec p : {a, b, c}) {
                    mesh.indices.push_back(static_cast<std::uint32_t>(mesh.vertices.size()));
                    mesh.vertices.push_back({p, n});
                }
            }
        }
    }
    return mesh;
}
}
