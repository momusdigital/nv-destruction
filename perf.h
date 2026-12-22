// Where a frame's time goes (22 Dec, the creator: "tons of stutters due to the constant destruction"). Every step of the
// mod on the game's thread is a zone; a zone inside another is taken off the outer one, so a frame's zones add up to what
// the mod took of it. Frames over kSlowMs get a line in the log (kSlowLines a session at most); `nvd perf` reads the counts.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace perf  // inside dmg
{
struct Zone
{
    const char* name;
    double frame = 0, total = 0, most = 0;  // ms: this frame's, all, the most in one frame
    unsigned n = 0, frameN = 0;
    bool listed = false;
    explicit Zone(const char* s) : name(s) {}
};
inline std::vector<Zone*> zones;
inline unsigned long thread = 0;  // the game's loop
inline double* inner = nullptr;   // the outer scope's sum of its inner ones
constexpr double kSlowMs = 3.0;
constexpr int kSlowLines = 400;
inline int lines = 0;
struct Tally
{
    unsigned frames = 0, over1 = 0, over3 = 0, over8 = 0, over16 = 0;  // by the mod's own ms
    unsigned dt20 = 0, dt25 = 0, dt33 = 0, dt50 = 0;                   // by the whole frame's
    double total = 0, most = 0, dtMost = 0;
} T;
inline std::vector<float> dts;  // each frame's length since the last reset (at most 20000)
inline double lastFrame = 0;

struct Scope
{
    Zone* z = nullptr;
    double t0 = 0, in = 0;
    double* outer = nullptr;
    explicit Scope(Zone& zone)
    {
        if (thread == 0 || GetCurrentThreadId() != thread)
            return;
        z = &zone, outer = inner, inner = &in, t0 = NowMs();
        if (!z->listed)
            z->listed = true, zones.push_back(z);
    }
    ~Scope()
    {
        if (!z)
            return;
        const double ms = NowMs() - t0;
        z->frame += ms - in, ++z->n, ++z->frameN;
        inner = outer;
        if (outer)
            *outer += ms;
    }
};
#define NVD_PERF_CAT2(a, b) a##b
#define NVD_PERF_CAT(a, b) NVD_PERF_CAT2(a, b)
#define NVD_PERF(name)                                             \
    static ::dmg::perf::Zone NVD_PERF_CAT(s_zone, __LINE__)(name);        \
    ::dmg::perf::Scope NVD_PERF_CAT(s_scope, __LINE__)(NVD_PERF_CAT(s_zone, __LINE__))

inline void Reset()
{
    T = Tally();
    dts.clear();
    for (Zone* z : zones)
        z->total = z->most = 0, z->n = 0;
}

// Between two frames (first thing in the loop's message): the last frame's zones added up. A line for the log, or "".
inline std::string Next()
{
    const double now = NowMs(), dt = lastFrame > 0 ? now - lastFrame : 0;
    lastFrame = now;
    double sum = 0;
    for (Zone* z : zones)
        sum += z->frame;
    std::string line;
    if (sum >= kSlowMs && lines < kSlowLines)
    {
        ++lines;
        std::vector<Zone*> by(zones);
        std::sort(by.begin(), by.end(), [](const Zone* a, const Zone* b) { return a->frame > b->frame; });
        char b[96];
        std::snprintf(b, sizeof b, "slow frame: %.1f of %.1f ms ours:", sum, dt);
        line = b;
        for (size_t i = 0; i < by.size() && i < 7 && by[i]->frame >= 0.2; ++i)
            std::snprintf(b, sizeof b, " %s %.1f (%u)", by[i]->name, by[i]->frame, by[i]->frameN), line += b;
    }
    ++T.frames, T.total += sum, T.most = std::max(T.most, sum), T.dtMost = std::max(T.dtMost, dt);
    T.over1 += sum > 1, T.over3 += sum > 3, T.over8 += sum > 8, T.over16 += sum > 16;
    T.dt20 += dt > 20, T.dt25 += dt > 25, T.dt33 += dt > 33.4, T.dt50 += dt > 50;
    if (dts.size() < 20000)
        dts.push_back((float)dt);
    for (Zone* z : zones)
        z->total += z->frame, z->most = std::max(z->most, z->frame), z->frame = 0, z->frameN = 0;
    return line;
}
}  // namespace perf
