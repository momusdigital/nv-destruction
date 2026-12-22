// Triangles as long strips (pure: no game, no Windows). nv-visuals patches 3, 5 and 7 (17-18 Dec): one strip per triangle
// was one draw per triangle under New Vegas RTX (a cut water tank: 3,600 a frame). A triangle that shares the strip's
// last edge (in the winding the strip's parity gives) joins with one index; any other starts after degenerate joins, at an
// even place so it keeps its winding. Strips stop at 60,000 indices. The strip walks the mesh: after each triangle it goes
// on with any unused triangle across its last edge (a directed-edge table), and a new strip starts at the unused triangle
// with the fewest free neighbours, turned so its last edge leads on.
// 22 Dec (the frame spikes): the same walk with a flat edge table and a list of the unused triangles, in place of a hash
// map with one allocation an edge and a scan that passed the used triangles again at every new strip: 5 to 8 times as fast.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nvd
{
// st: every strip's indices one after the other, lens: each strip's count. Returns the triangles the strips hold,
// degenerate ones included (the 16-bit count NiTriStripsData keeps).
inline unsigned Stitch(const std::vector<uint32_t>& idx, std::vector<uint16_t>& st, std::vector<uint16_t>& lens)
{
    constexpr uint32_t kNone = ~0u;
    const uint32_t nt = (uint32_t)(idx.size() / 3);
    // directed edge (a << 16 | b) -> the corners i with a = idx[i] and b the next corner of the same triangle, linked
    uint32_t cap = 16;
    while (cap < nt * 6)
        cap *= 2;
    const uint32_t mask = cap - 1;
    std::vector<uint32_t> key(cap), head(cap, kNone), link(nt * 3);
    auto slot = [&](uint32_t k) {
        uint32_t h = k * 2654435769u;
        h = (h ^ (h >> 15)) & mask;
        while (head[h] != kNone && key[h] != k)
            h = (h + 1) & mask;
        return h;
    };
    auto nextOf = [](uint32_t i) { return i % 3 == 2 ? i - 2 : i + 1; };
    for (uint32_t i = nt * 3; i-- > 0;)
    {
        const uint32_t k = (idx[i] & 0xFFFF) << 16 | (idx[nextOf(i)] & 0xFFFF), h = slot(k);
        link[i] = head[h], head[h] = i, key[h] = k;
    }
    // the unused triangles in order (nt: both ends)
    std::vector<uint32_t> after(nt + 1), before(nt + 1);
    for (uint32_t t = 0; t <= nt; ++t)
        after[t] = t + 1, before[t] = t ? t - 1 : nt;
    after[nt] = 0;
    std::vector<uint8_t> used(nt, 0);
    auto use = [&](uint32_t t) {
        used[t] = 1;
        after[before[t]] = after[t], before[after[t]] = before[t];
    };
    std::vector<uint16_t> one;
    one.reserve(nt * 3);
    auto flush = [&]() {
        if (one.empty())
            return;
        st.insert(st.end(), one.begin(), one.end());
        lens.push_back((uint16_t)one.size());
        one.clear();
    };
    auto across = [&](uint16_t x, uint16_t y) {  // a corner of an unused triangle holding directed edge x->y, or kNone
        for (uint32_t i = head[slot((uint32_t)x << 16 | y)]; i != kNone; i = link[i])
            if (!used[i / 3])
                return i;
        return kNone;
    };
    for (;;)
    {
        // extend the current strip across its last edge while a neighbour fits
        if (one.size() >= 2 && one.size() <= 60000)
        {
            const bool odd = one.size() % 2;
            const uint16_t p = one[one.size() - 2], q = one.back();
            const uint32_t i = across(odd ? q : p, odd ? p : q);
            if (i != kNone)
            {
                use(i / 3);
                one.push_back((uint16_t)idx[nextOf(nextOf(i))]);
                continue;
            }
        }
        // a new strip: the unused triangle with the fewest unused neighbours (strips grow from the ends of regions inward)
        uint32_t t = after[nt];
        if (t == nt)
            break;
        uint32_t best = t;
        int bestDeg = 4;
        for (int seen = 0; t != nt && seen < 64; t = after[t], ++seen)
        {
            int deg = 0;
            for (uint32_t e = 0; e < 3; ++e)
                deg += across((uint16_t)idx[t * 3 + (e + 1) % 3], (uint16_t)idx[t * 3 + e]) != kNone;
            if (deg > 0 && deg < bestDeg)
                bestDeg = deg, best = t;
            if (deg == 1)
                break;
        }
        use(best);
        uint16_t a = (uint16_t)idx[best * 3], b = (uint16_t)idx[best * 3 + 1], c = (uint16_t)idx[best * 3 + 2];
        if (one.size() > 60000)
            flush();
        // the strip's next triangle sits after position 3 of this one; from an even start it needs directed edge c->b
        for (int rot = 0; rot < 3 && across(c, b) == kNone; ++rot)
        {
            const uint16_t t0 = a;
            a = b, b = c, c = t0;
        }
        if (!one.empty())
        {
            one.push_back(one.back());
            one.push_back(a);
            one.push_back(a);
            if ((one.size() - 1) % 2)
                one.push_back(a);
        }
        else
            one.push_back(a);
        one.push_back(b);
        one.push_back(c);
    }
    flush();
    unsigned n = 0;
    for (uint16_t l : lens)
        n += l - 2u;
    return n;
}
}  // namespace nvd
