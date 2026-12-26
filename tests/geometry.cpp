// c++ -std=c++23 -o /tmp/geometry tests/geometry.cpp && /tmp/geometry   (or: make test)
#include "../Hyperbolic.hpp"
#include "../Layout.hpp"
#include <cstdio>

using namespace Hyperbolic;

static int  failures = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

static bool near(double a, double b, double eps = 1e-7) {
    return std::abs(a - b) < eps;
}

static bool near(const SPoint& a, const SPoint& b) {
    return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
}

static bool near(const SIsometry& a, const SIsometry& b) {
    for (int i = 0; i < 9; ++i) {
        if (!near(a.m[i], b.m[i]))
            return false;
    }
    return true;
}

int main() {
    const SIsometry A = translation(0.6, 0.8, 1.3) * rotation(0.7), B = rotation(-2) * translation(1, 0, 0.4);

    check(near(A * A.inverse(), SIsometry{}), "inverse");
    check(near(normalized(A * B), A * B), "decompose / compose roundtrip");
    check(near(interpolate(A, B, 0), A), "interpolate at 0");
    check(near(interpolate(A, B, 1), B), "interpolate at 1");
    check(near(dot((A * B).origin(), (A * B).origin()), -1), "stays on the hyperboloid");

    const SPoint P = A.origin(), Q = B.origin();
    check(near(drag(P, Q) * P, Q), "drag takes from to to");
    check(near(drag(P, P), SIsometry{}), "drag without movement");

    for (const double LAMBDA : {0.0, 0.3, 1.0}) {
        const SProjection PROJ{900, LAMBDA};
        const auto [x, y] = PROJ.project(P);
        const auto BACK   = PROJ.unproject(x, y);
        check(BACK && near(*BACK, P), "project / unproject roundtrip");
    }
    check(!SProjection{900, 1}.unproject(900, 1), "outside of the disk");

    for (const double ASPECT : {1.6, 16 / 9.0, 21 / 9.0, 1.0, 9 / 16.0}) {
        const STile T{ASPECT};
        check(near(T.kleinWidth / T.kleinHeight, ASPECT), "tile aspect");
        check(near(std::sinh(T.halfWidth) * std::sinh(T.halfHeight), 0.5), "60 degree corners");

        // Six tiles around a corner: right, down, left, up, right, down has to end on the tile we started from.
        // We turned by 6 * 90 degrees relative to the tiles, but only by 6 * 60 in reality, so it's upside down now.
        const SIsometry R = translation(1, 0, 2 * T.halfWidth), D = translation(0, 1, 2 * T.halfHeight);
        check(near(R * D * R.inverse() * D.inverse() * R * D, rotation(M_PI)), "six tiles around a corner");

        // no two tiles of the grid may overlap: their centers must not be inside of each other, nor may any edge point
        for (int i = -12; i <= 12; ++i) {
            for (int j = -12; j <= 12; ++j) {
                if (i == j)
                    continue;
                const auto      PA = T.placement((i + 12) % 5 - 2, (i + 12) / 5 - 2), PB = T.placement((j + 12) % 5 - 2, (j + 12) / 5 - 2);
                const SIsometry REL = PA.inverse() * PB;
                for (double kx = -0.99; kx < 1; kx += 0.18) {
                    for (double ky = -0.99; ky < 1; ky += 0.18) {
                        const double X = kx * T.kleinWidth, Y = ky * T.kleinHeight, Z = 1 / std::sqrt(1 - X * X - Y * Y);
                        if (T.contains(REL * SPoint{X * Z, Y * Z, Z})) {
                            check(false, "tiles overlap");
                            goto done;
                        }
                    }
                }
            }
        }
    done:;

        // Finding tiles, up to as far away as we allow
        for (int i = 0; i < 2000; ++i) {
            const SPoint    P    = translation(std::cos(i * 0.7), std::sin(i * 0.7), MAX_DISTANCE * i / 2000).origin();
            const SIsometry TILE = T.tileAt(P);
            const SPoint    L    = TILE.inverse() * P;
            check(std::abs(L.x / L.z) <= T.kleinWidth + 1e-3 && std::abs(L.y / L.z) <= T.kleinHeight + 1e-3, "tileAt finds the tile");
            check(sameTile(T.tileAt(TILE.origin()), TILE), "tileAt of the center");
            const auto N = T.neighbors(TILE);
            for (int j = 0; j < 4; ++j) {
                check(!sameTile(N[j], TILE) && !sameTile(N[j], N[(j + 1) % 4]), "neighbors are different tiles");
                check(sameTile(T.neighbors(N[j])[(j + 2) % 4], TILE), "there and back again");
                check(sameTile(T.tileAt(N[j].origin()), N[j]), "neighbors are tiles");
            }

            const SIsometry VIEW = rotation(i) * TILE.inverse();
            check(std::abs(decompose(VIEW * upright(VIEW, TILE)).angle) < M_PI / 2 + 0.02, "upright");
        }

        // No two workspaces on the same tile, and no holes
        CLayout                layout{T, 3};
        std::vector<SIsometry> placed;
        for (int i = 1; i <= 60; ++i) {
            const auto P = layout.place(std::to_string(i));
            for (const auto& o : placed) {
                check(!sameTile(o, P), "layout: one workspace per tile");
            }
            check(sameTile(layout.place(std::to_string(i)), P), "layout: stays where it is");
            check(sameTile(T.tileAt(P.origin()), P), "layout: on a tile");
            check(layout.at(P) && *layout.at(P) == std::to_string(i), "layout: at");
            placed.push_back(P);
        }
        check(sameTile(placed[4], {}), "layout: 5 is in the middle");
        check(sameTile(placed[1], T.neighbors(placed[4])[3]) && sameTile(placed[5], T.neighbors(placed[4])[0]), "layout: 2 above, 6 to the right");
        layout.claim("60", placed[9]);
        check(*layout.at(placed[9]) == "60" && !layout.at(placed[59]), "layout: claim moves");
        check(sameTile(layout.place("10"), placed[59]), "layout: evicted ones get a free tile");

        // at the start of the zoom animation the tile has to cover the screen exactly
        const double      W = 2880, H = W / ASPECT;
        const SProjection FLAT{W / 2 / T.kleinWidth, 0};
        const auto        BOUNDS = T.bounds({}, FLAT);
        check(near(BOUNDS.x1, -W / 2, 1e-6) && near(BOUNDS.x2, W / 2, 1e-6) && near(BOUNDS.y1, -H / 2, 1e-6) && near(BOUNDS.y2, H / 2, 1e-6), "fullscreen tile");
    }

    if (!failures)
        std::printf("all good\n");
    return failures != 0;
}
