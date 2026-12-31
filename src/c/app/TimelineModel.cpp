#include "TimelineModel.h"
#include "I18n.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace haba {

const std::vector<const char*>& TimelineModel::interpolationNames() {
    static const std::vector<const char*> v = {N_("Step"), N_("Linear"), N_("Ease"), N_("Smooth")};
    return v;
}

TimelineModel::TimelineModel(Session& s) : s_(s) {}

float TimelineModel::fps() const { float t[3] = {24, 0, 96}; hg_time_get(s_.doc(), t); return t[0]; }
int TimelineModel::start() const { float t[3] = {24, 0, 96}; hg_time_get(s_.doc(), t); return static_cast<int>(t[1]); }
int TimelineModel::end() const { float t[3] = {24, 0, 96}; hg_time_get(s_.doc(), t); return static_cast<int>(t[2]); }

bool TimelineModel::setRange(float fps, int start, int end) {
    float cur[3];
    hg_time_get(s_.doc(), cur);
    if (cur[0] == fps && static_cast<int>(cur[1]) == start && static_cast<int>(cur[2]) == end) return false;
    float in[3] = {fps, static_cast<float>(start), static_cast<float>(end)};
    if (hg_time_set(s_.doc(), in) < 0) return false;
    s_.dirty = true;
    return true;
}

void TimelineModel::togglePlay(double now) {
    playing_ = !playing_;
    if (playing_) {
        last_ = now;
        playFrame_ = s_.frame;
    }
}

bool TimelineModel::tick(double now) {
    if (!playing_) return false;
    float f = std::max(1.0f, fps());
    playFrame_ += (now - last_) * f;
    last_ = now;
    int s = start(), e = end();
    if (playFrame_ > e) {
        if (loop) {
            int span = std::max(1, e - s + 1);
            playFrame_ = s + std::fmod(playFrame_ - e - 1, static_cast<double>(span));
        } else {
            playFrame_ = e;
            playing_ = false;
        }
    }
    int nf = static_cast<int>(playFrame_);
    if (nf != frame()) {
        setFrame(nf);
        return true;
    }
    return false;
}

int TimelineModel::intervalMs() const { return std::max(1, static_cast<int>(1000.0f / std::max(1.0f, fps()) / 2)); }

int TimelineModel::prevKey(const std::vector<float>& keys) const {
    int best = -1;
    bool found = false;
    for (float k : keys)
        if (k < frame() - 1e-3f && (!found || k > best)) { best = static_cast<int>(std::lround(k)); found = true; }
    return found ? best : -1;
}

int TimelineModel::nextKey(const std::vector<float>& keys) const {
    int best = -1;
    bool found = false;
    for (float k : keys)
        if (k > frame() + 1e-3f && (!found || k < best)) { best = static_cast<int>(std::lround(k)); found = true; }
    return found ? best : -1;
}

float TimelineModel::xForFrame(float f, int width) const {
    int s = start(), e = end();
    float w = static_cast<float>(std::max(1, width - 20));
    return 10 + (f - s) / std::max(1, e - s) * w;
}

int TimelineModel::frameForX(float x, int width) const {
    int s = start(), e = end();
    float w = static_cast<float>(std::max(1, width - 20));
    int f = static_cast<int>(std::lround(s + (x - 10) / w * std::max(1, e - s)));
    return std::min(e, std::max(s, f));
}

int TimelineModel::tickStep(int width) const {
    int span = std::max(1, end() - start());
    int step = 1;
    while (static_cast<double>(span) / step * 8 > width && step < 100000)
        step *= (std::to_string(step)[0] == '1') ? 5 : 2;
    return step;
}

}  // namespace haba
