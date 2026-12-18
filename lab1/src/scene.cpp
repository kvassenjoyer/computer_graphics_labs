#include "scene.hpp"

namespace cg {
Mesh make_octahedron() {
    Mesh mesh;

    constexpr Vec points[]{
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, 
        {0, -1, 0}, {0, 0, 1}, {0, 0, -1}
    };

    const Vec edge = points[2] - points[0];
    const float edgeSquared = dot(edge, edge);
    const float eps = edgeSquared * 1e-5f;

    mesh.vertices.reserve(24);
    mesh.indices.reserve(24);

    for (int x = 0; x < 6; ++x) {
        for (int y = x + 1; y < 6; ++y) {
            for (int z = y + 1; z < 6; ++z) {
                const Vec a = points[x];
                Vec b = points[y], c = points[z];

                const Vec ab = b - a, bc = c - b, ac = c - a;
                if (std::abs(dot(ab, ab) - edgeSquared) > eps
                    || std::abs(dot(bc, bc) - edgeSquared) > eps
                    || std::abs(dot(ac, ac) - edgeSquared) > eps) {
                    continue;
                }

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
