// TimelineModel.h - animation timeline state & playback (toolkit independent).
#pragma once
#include "Session.h"
#include <vector>

namespace haba {

class TimelineModel {
public:
    static const std::vector<const char*>& interpolationNames();  // English

    explicit TimelineModel(Session& s);
    float fps() const;
    int start() const;
    int end() const;
    bool setRange(float fps, int start, int end);  // false if invalid (document unchanged)

    int frame() const { return static_cast<int>(s_.frame); }
    void setFrame(int f) { s_.frame = static_cast<float>(f); }
    bool playing() const { return playing_; }
    bool loop = true;
    int interpolation = HG_INTERP_EASE;

    void togglePlay(double nowSeconds);
    void stop() { playing_ = false; }
    // Advances playback by real elapsed time (frames are skipped when rendering is slow).
    // Returns true when the visible frame changed.
    bool tick(double nowSeconds);
    int intervalMs() const;  // suggested timer period while playing

    int prevKey(const std::vector<float>& keys) const;  // -1 if none
    int nextKey(const std::vector<float>& keys) const;

    // Geometry helpers for a timeline strip `width` pixels wide (10 px margins).
    float xForFrame(float frame, int width) const;
    int frameForX(float x, int width) const;
    int tickStep(int width) const;  // frames between ticks

private:
    Session& s_;
    bool playing_ = false;
    double last_ = 0;
    double playFrame_ = 0;
};

}  // namespace haba
