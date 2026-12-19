#include "../core/cut.h"
#include "../core/record.h"
#include "../core/rules.h"
#include <chrono>
#include <cstdio>
using namespace nvd;
int main()
{
    Mesh plank = Box(-100, -1, 0, 100, 1, 150);
    float lo[3], hi[3];
    Bounds(plank, lo, hi);
    Frame f;
    MakeFrame(lo, hi, f);
    for (const char* mat : {"thin wood", "sheet metal"})
        for (int K : {0, 10, 50, 100, 200, 400})
        {
            Record r;
            InitPanel(r, f, MaterialByName(mat), 7);
            Rng g(11);
            for (int k = 0; k < K; ++k)
            {
                RoundHole h;
                h.u = r.u0 + 5 + g.F() * (r.nu * kCell - 10);
                h.v = r.v0 + 5 + g.F() * (r.nv * kCell - 10);
                h.r = 1.4f;
                r.holes.push_back(h);
            }
            auto t0 = std::chrono::steady_clock::now();
            Grid grid = PanelGrid(r);
            Mesh out = CutPanel(plank, f, PanelOutlines(r, true), kCell, true, nullptr, &grid, nullptr);
            double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            Mesh nor = CutPanel(plank, f, PanelOutlines(r, true), kCell, false, nullptr, &grid, nullptr);
            std::printf("%-12s holes %4d: tris %6zu (no rims %6zu) verts %6zu  per hole %.1f  %.1f ms\n", mat, K, out.Tris(),
                        nor.Tris(), out.v.size(), K ? (out.Tris() - 12.0) / K : 0.0, ms);
        }
}
