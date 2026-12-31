// Scene3D.h - nodes, materials, camera and lights.
#pragma once
#include "GfxMath.h"
#include "Mesh.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace hg {

struct Material {
    Color4 baseColor{0.8f, 0.8f, 0.8f, 1.0f};
    float roughness = 0.5f;
    float metallic = 0.0f;
    float emission = 0.0f;
};

struct Node {
    uint32_t id = 0;
    std::string name;
    int32_t meshId = -1;
    Vec3 translate{0, 0, 0};
    Vec3 rotate{0, 0, 0};  // Euler XYZ degrees
    Vec3 scale{1, 1, 1};
    bool visible = true;
    Material material;
    Mat4 worldMatrix() const { return Mat4::trs(translate, rotate, scale); }
};

struct Camera {
    Vec3 position{4.0f, 3.0f, 6.0f};
    Vec3 target{0, 0, 0};
    Vec3 up{0, 1, 0};
    float fovY = 45.0f;
    float zNear = 0.05f;
    float zFar = 500.0f;

    Mat4 view() const { return Mat4::lookAt(position, target, up); }
    Mat4 projection(float aspect) const { return Mat4::perspective(fovY, aspect, zNear, zFar); }
    void orbit(float yawDeg, float pitchDeg);
    void pan(float dx, float dy);    // dx, dy as fractions of the view height
    void dolly(float factor);        // factor < 1 moves closer
    // Ray through normalized device coordinates (x,y in [-1,1]).
    Ray rayFromNdc(float nx, float ny, float aspect) const;
};

enum class LightType : uint8_t { Directional = 0, Point = 1 };

struct Light {
    LightType type = LightType::Directional;
    Vec3 color{1, 1, 1};
    float intensity = 1.0f;
    Vec3 vector{-0.5f, -1.0f, -0.3f};  // direction (directional) or position (point)
};

class Scene3D {
public:
    std::map<uint32_t, std::shared_ptr<Mesh>> meshes;
    std::vector<Node> nodes;
    Camera camera;
    std::vector<Light> lights;
    uint32_t nextNodeId = 1;
    uint32_t nextMeshId = 1;

    Scene3D();
    void setDefaultLights();
    Node* findNode(uint32_t id);
    const Node* findNode(uint32_t id) const;
    Mesh* meshOf(const Node& n);
    const Mesh* meshOf(const Node& n) const;
    uint32_t addMesh(std::shared_ptr<Mesh> m);
    uint32_t addNode(const std::string& name, uint32_t meshId);
    bool removeNode(uint32_t id);
    // Deep-copies the mesh so the duplicate can be sculpted independently.
    int64_t duplicateNode(uint32_t id);
    void frameAll();
    // Removes meshes no node references.
    void collectGarbage();
    // Mesh is shared between nodes? Makes it unique before destructive edits.
    Mesh* uniqueMeshOf(Node& n);
};

} // namespace hg
