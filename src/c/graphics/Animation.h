// Animation.h - keyframe tracks and timeline.
#pragma once
#include <cstdint>
#include <vector>

namespace hg {

enum class Interp : uint8_t { Step = 0, Linear = 1, Ease = 2, Smooth = 3 };

enum class TargetKind : uint8_t { Node = 0, Camera = 1, Shape = 2 };

// Property ids (stable: stored in files).
enum class Prop : uint16_t {
    TX = 0, TY = 1, TZ = 2,
    RX = 3, RY = 4, RZ = 5,
    SX = 6, SY = 7, SZ = 8,
    ColorR = 9, ColorG = 10, ColorB = 11, ColorA = 12,
    Opacity = 13,
    Visible = 14,
    // Camera
    CamPX = 20, CamPY = 21, CamPZ = 22, CamTX = 23, CamTY = 24, CamTZ = 25, CamFov = 26,
    // 2D shapes
    Rotation2D = 30, StrokeWidth = 31,
    StrokeR = 32, StrokeG = 33, StrokeB = 34, StrokeA = 35,
};

struct Key {
    float frame = 0;
    float value = 0;
    Interp interp = Interp::Linear;
};

struct Track {
    TargetKind kind = TargetKind::Node;
    uint32_t targetId = 0;
    Prop prop = Prop::TX;
    std::vector<Key> keys;  // sorted by frame

    void setKey(float frame, float value, Interp interp);
    bool removeKey(float frame);
    float evaluate(float frame) const;
};

class Timeline {
public:
    float fps = 24.0f;
    int32_t startFrame = 0;
    int32_t endFrame = 96;
    std::vector<Track> tracks;

    Track* find(TargetKind kind, uint32_t id, Prop p);
    const Track* find(TargetKind kind, uint32_t id, Prop p) const;
    Track& findOrCreate(TargetKind kind, uint32_t id, Prop p);
    void setKey(TargetKind kind, uint32_t id, Prop p, float frame, float value, Interp interp);
    bool removeKey(TargetKind kind, uint32_t id, Prop p, float frame);  // p ignored if allProps
    int removeKeysAt(TargetKind kind, uint32_t id, float frame);
    void removeTarget(TargetKind kind, uint32_t id);
    // Sorted unique frames that have keys for a target (all properties).
    std::vector<float> keyFrames(TargetKind kind, uint32_t id) const;
    std::vector<float> allKeyFrames() const;
};

} // namespace hg
