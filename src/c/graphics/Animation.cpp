#include "Animation.h"
#include <algorithm>
#include <cmath>

namespace hg {

namespace {
constexpr float kFrameEps = 1e-3f;
}

void Track::setKey(float frame, float value, Interp interp) {
    if (!std::isfinite(frame) || !std::isfinite(value)) return;  // callers validate; never store NaN/inf
    auto it = std::lower_bound(keys.begin(), keys.end(), frame,
                               [](const Key& k, float f) { return k.frame < f - kFrameEps; });
    if (it != keys.end() && std::fabs(it->frame - frame) <= kFrameEps) {
        it->value = value;
        it->interp = interp;
        return;
    }
    keys.insert(it, Key{frame, value, interp});
}

bool Track::removeKey(float frame) {
    auto it = std::find_if(keys.begin(), keys.end(), [&](const Key& k) { return std::fabs(k.frame - frame) <= kFrameEps; });
    if (it == keys.end()) return false;
    keys.erase(it);
    return true;
}

float Track::evaluate(float frame) const {
    if (keys.empty()) return 0.0f;
    // Written so that a NaN frame takes the first branch (comparisons with NaN are false).
    if (!(frame > keys.front().frame)) return keys.front().value;
    if (!(frame < keys.back().frame)) return keys.back().value;
    auto it = std::upper_bound(keys.begin(), keys.end(), frame, [](float f, const Key& k) { return f < k.frame; });
    size_t i1 = static_cast<size_t>(it - keys.begin());
    size_t i0 = i1 - 1;
    const Key& a = keys[i0];
    const Key& b = keys[i1];
    float span = b.frame - a.frame;
    float t = span > 0 ? (frame - a.frame) / span : 0.0f;
    switch (a.interp) {
        case Interp::Step: return a.value;
        case Interp::Linear: return a.value + (b.value - a.value) * t;
        case Interp::Ease: {
            float s = t * t * (3.0f - 2.0f * t);
            return a.value + (b.value - a.value) * s;
        }
        case Interp::Smooth: {
            // Catmull-Rom with non-uniform spacing; clamped (flat) tangents at the ends.
            float m0 = 0.0f, m1 = 0.0f;
            if (i0 > 0) {
                const Key& p = keys[i0 - 1];
                m0 = (b.value - p.value) / (b.frame - p.frame) * span;
            }
            if (i1 + 1 < keys.size()) {
                const Key& n = keys[i1 + 1];
                m1 = (n.value - a.value) / (n.frame - a.frame) * span;
            }
            float t2 = t * t, t3 = t2 * t;
            return (2 * t3 - 3 * t2 + 1) * a.value + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * b.value +
                   (t3 - t2) * m1;
        }
    }
    return a.value;
}

Track* Timeline::find(TargetKind kind, uint32_t id, Prop p) {
    for (auto& t : tracks) if (t.kind == kind && t.targetId == id && t.prop == p) return &t;
    return nullptr;
}
const Track* Timeline::find(TargetKind kind, uint32_t id, Prop p) const {
    for (auto& t : tracks) if (t.kind == kind && t.targetId == id && t.prop == p) return &t;
    return nullptr;
}
Track& Timeline::findOrCreate(TargetKind kind, uint32_t id, Prop p) {
    if (Track* t = find(kind, id, p)) return *t;
    Track t;
    t.kind = kind;
    t.targetId = id;
    t.prop = p;
    tracks.push_back(t);
    return tracks.back();
}

void Timeline::setKey(TargetKind kind, uint32_t id, Prop p, float frame, float value, Interp interp) {
    findOrCreate(kind, id, p).setKey(frame, value, interp);
}

bool Timeline::removeKey(TargetKind kind, uint32_t id, Prop p, float frame) {
    Track* t = find(kind, id, p);
    if (!t || !t->removeKey(frame)) return false;
    if (t->keys.empty())
        tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [](const Track& x) { return x.keys.empty(); }),
                     tracks.end());
    return true;
}

int Timeline::removeKeysAt(TargetKind kind, uint32_t id, float frame) {
    int n = 0;
    for (auto& t : tracks)
        if (t.kind == kind && t.targetId == id && t.removeKey(frame)) ++n;
    tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [](const Track& x) { return x.keys.empty(); }),
                 tracks.end());
    return n;
}

void Timeline::removeTarget(TargetKind kind, uint32_t id) {
    tracks.erase(std::remove_if(tracks.begin(), tracks.end(),
                                [&](const Track& t) { return t.kind == kind && t.targetId == id; }),
                 tracks.end());
}

std::vector<float> Timeline::keyFrames(TargetKind kind, uint32_t id) const {
    std::vector<float> out;
    for (const auto& t : tracks)
        if (t.kind == kind && t.targetId == id)
            for (const auto& k : t.keys) out.push_back(k.frame);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end(), [](float a, float b) { return std::fabs(a - b) <= kFrameEps; }),
              out.end());
    return out;
}

std::vector<float> Timeline::allKeyFrames() const {
    std::vector<float> out;
    for (const auto& t : tracks)
        for (const auto& k : t.keys) out.push_back(k.frame);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end(), [](float a, float b) { return std::fabs(a - b) <= kFrameEps; }),
              out.end());
    return out;
}

} // namespace hg
