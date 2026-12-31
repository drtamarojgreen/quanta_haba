// Mesh.h - indexed triangle mesh, primitives and mesh operations.
#pragma once
#include "GfxMath.h"
#include <cstdint>
#include <string>
#include <vector>

namespace hg {

enum class Primitive : int {
    Cube = 0,
    Plane = 1,
    UVSphere = 2,
    IcoSphere = 3,
    Cylinder = 4,
    Cone = 5,
    Torus = 6,
};

class Mesh {
public:
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<uint32_t> indices;  // 3 per triangle

    size_t vertexCount() const { return positions.size(); }
    size_t triangleCount() const { return indices.size() / 3; }

    // Area-weighted smooth normals (parallel).
    void recomputeNormals();
    // 1 -> 4 midpoint subdivision with shared edge midpoints.
    void subdivide();
    // Uniform Laplacian smoothing.
    void smooth(int iterations, float factor);
    void bounds(Vec3& bmin, Vec3& bmax) const;
    // Remove duplicate positions (welding) - used after OBJ import / primitive creation.
    void weld(float epsilon = 1e-6f);

    // Vertex adjacency (CSR). Built lazily, invalidated when topology changes.
    const std::vector<uint32_t>& adjacencyOffsets();
    const std::vector<uint32_t>& adjacencyList();
    void invalidateTopology() { adjacencyValid_ = false; }

    static Mesh makePrimitive(Primitive p, int detail);

    bool writeObj(const std::string& path, const Mat4& transform, std::string& err) const;
    static bool readObj(const std::string& path, Mesh& out, std::string& err);

private:
    void buildAdjacency();
    std::vector<uint32_t> adjOffsets_;
    std::vector<uint32_t> adjList_;
    bool adjacencyValid_ = false;
};

} // namespace hg
