#pragma once

// Hyperbolic plane maths. Deliberately free of any Hyprland / GL dependency, see tests/geometry.cpp.
//
// Points live on the hyperboloid x² + y² - z² = -1, z > 0. In this model every isometry (translation, rotation)
// is a plain 3x3 matrix, and the well known "disk" pictures are just projections of it:
//
//     p = (x, y) / (z + lambda)      lambda = 1 -> Poincaré disk (angles are right, straight lines look curved)
//                                    lambda = 0 -> Klein disk    (straight lines stay straight)
//
// The plane is tiled with "rectangles" whose corners are 60° instead of 90°, so six of them meet at every corner.
// In the Klein disk such a tile, when centered, is an *actual* rectangle. That gives us two things for free:
// an exact mapping of a flat screen onto a tile, and a seamless zoom animation from fullscreen into the disk.

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace Hyperbolic {

    struct SPoint {
        double x = 0, y = 0, z = 1;
    };

    // Minkowski product. For two points on the hyperboloid this is -cosh(distance).
    inline double dot(const SPoint& a, const SPoint& b) {
        return a.x * b.x + a.y * b.y - a.z * b.z;
    }

    // row-major
    struct SIsometry {
        std::array<double, 9> m = {1, 0, 0, 0, 1, 0, 0, 0, 1};

        SIsometry             operator*(const SIsometry& o) const {
            SIsometry r;
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    r.m[i * 3 + j] = m[i * 3] * o.m[j] + m[i * 3 + 1] * o.m[3 + j] + m[i * 3 + 2] * o.m[6 + j];
                }
            }
            return r;
        }

        SPoint operator*(const SPoint& p) const {
            return {m[0] * p.x + m[1] * p.y + m[2] * p.z, m[3] * p.x + m[4] * p.y + m[5] * p.z, m[6] * p.x + m[7] * p.y + m[8] * p.z};
        }

        // for isometries, M^-1 = J * M^T * J with J = diag(1, 1, -1)
        SIsometry inverse() const {
            return {{m[0], m[3], -m[6], m[1], m[4], -m[7], -m[2], -m[5], m[8]}};
        }

        // where the origin ends up
        SPoint origin() const {
            return {m[2], m[5], m[8]};
        }
    };

    inline SIsometry rotation(double angle) {
        const double C = std::cos(angle), S = std::sin(angle);
        return {{C, -S, 0, S, C, 0, 0, 0, 1}};
    }

    // Moves the origin by `distance` towards the unit vector (ux, uy), without any rotation.
    inline SIsometry translation(double ux, double uy, double distance) {
        const double CH = std::cosh(distance), SH = std::sinh(distance);
        return {{1 + (CH - 1) * ux * ux, (CH - 1) * ux * uy, SH * ux, //
                 (CH - 1) * ux * uy, 1 + (CH - 1) * uy * uy, SH * uy, //
                 SH * ux, SH * uy, CH}};
    }

    // Every orientation preserving isometry is translation(ux, uy, distance) * rotation(angle).
    struct SDecomposed {
        double ux = 1, uy = 0, distance = 0, angle = 0;

        SIsometry compose() const {
            return translation(ux, uy, distance) * rotation(angle);
        }
    };

    inline SDecomposed decompose(const SIsometry& iso) {
        SDecomposed  r;
        const SPoint O = iso.origin();
        const double S = std::hypot(O.x, O.y);
        if (S > 1e-12) {
            r.ux       = O.x / S;
            r.uy       = O.y / S;
            r.distance = std::asinh(S);
        }
        const SIsometry ROT = translation(r.ux, r.uy, -r.distance) * iso;
        r.angle             = std::atan2(ROT.m[3], ROT.m[0]);
        return r;
    }

    // Repeated multiplication slowly drifts away from being an isometry, this snaps it back.
    inline SIsometry normalized(const SIsometry& iso) {
        return decompose(iso).compose();
    }

    // Moves along the shortest path from a (t = 0) to b (t = 1).
    inline SIsometry interpolate(const SIsometry& a, const SIsometry& b, double t) {
        SDecomposed d = decompose(b * a.inverse());
        d.distance *= t;
        d.angle *= t;
        return d.compose() * a;
    }

    // The translation which takes `from` to `to` along the line through both. This is what dragging the plane does.
    // It's the product of two point reflections: around `from`, then around the midpoint.
    inline SIsometry drag(const SPoint& from, const SPoint& to) {
        SPoint       mid{from.x + to.x, from.y + to.y, from.z + to.z};
        const double NORM = std::sqrt(-dot(mid, mid));
        mid               = {mid.x / NORM, mid.y / NORM, mid.z / NORM};

        const auto POINTREFLECTION = [](const SPoint& c) -> SIsometry {
            // p -> -p - 2<p, c>c
            return {{-1 - 2 * c.x * c.x, -2 * c.x * c.y, 2 * c.x * c.z, //
                     -2 * c.y * c.x, -1 - 2 * c.y * c.y, 2 * c.y * c.z, //
                     -2 * c.z * c.x, -2 * c.z * c.y, -1 + 2 * c.z * c.z}};
        };

        return POINTREFLECTION(mid) * POINTREFLECTION(from);
    }

    // Doubles can't tell tiles apart anymore if we go too far away from the origin, as space grows exponentially.
    // There are more than a million tiles within this distance.
    constexpr double MAX_DISTANCE = 14;

    inline bool withinReach(const SPoint& p) {
        return p.z <= std::cosh(MAX_DISTANCE);
    }

    // Walking around a corner of the tiling turns tiles by 180°, so every tile has two equally valid placements.
    // Pick the one that looks upright. Same as in FRAGMENT_BACKGROUND. For an isometry with the angle a, m[0] + m[4] is
    // cos(a) and m[3] - m[1] is sin(a), times something positive. The latter is for the case of exactly 90°.
    inline SIsometry upright(const SIsometry& view, const SIsometry& placement) {
        const auto TOVIEW = view * placement;
        if (TOVIEW.m[0] + TOVIEW.m[4] + 0.01 * (TOVIEW.m[3] - TOVIEW.m[1]) >= 0)
            return placement;
        return placement * SIsometry{{-1, 0, 0, 0, -1, 0, 0, 0, 1}};
    }

    // Whether two placements are of the same tile, no matter which way around
    inline bool sameTile(const SIsometry& a, const SIsometry& b) {
        return dot(a.origin(), b.origin()) > -1.1;
    }

    // Projection from the plane onto the screen. Screen coordinates are relative to the center of the disk.
    struct SProjection {
        double                              radius = 1; // of the disk, in pixels
        double                              lambda = 1; // see top of the file

        std::pair<double, double>           project(const SPoint& p) const {
            return {radius * p.x / (p.z + lambda), radius * p.y / (p.z + lambda)};
        }

        // nullopt if outside of the disk. Has to match unproject() in Shaders.hpp.
        std::optional<SPoint> unproject(double x, double y) const {
            x /= radius;
            y /= radius;
            const double R2 = x * x + y * y;
            if (R2 >= 0.99999)
                return std::nullopt;
            const double Z = (R2 * lambda + std::sqrt(1 + R2 * lambda * lambda - R2)) / (1 - R2);
            return SPoint{x * (Z + lambda), y * (Z + lambda), Z};
        }
    };

    // A 60° cornered rectangle which has the proportions of the screen when viewed in the Klein disk.
    struct STile {
        double halfWidth = 0, halfHeight = 0;   // as hyperbolic distances
        double kleinWidth = 0, kleinHeight = 0; // half sizes in the Klein disk, = tanh() of the above

        STile() = default;

        explicit STile(double aspect) {
            // Cut the tile into quarters: each has three right angles and one 60° corner, and for such a shape
            // cos(60°) = sinh(halfWidth) * sinh(halfHeight). Solve that with kleinWidth = aspect * kleinHeight.
            constexpr double COS2 = 0.25; // cos²(60°)
            const double     A2   = aspect * aspect;
            const double     B    = COS2 * (A2 + 1);
            const double     W    = (-B + std::sqrt(B * B + 4 * A2 * (1 - COS2) * COS2)) / (2 * A2 * (1 - COS2));
            kleinHeight           = std::sqrt(W);
            kleinWidth            = aspect * kleinHeight;
            halfWidth             = std::atanh(kleinWidth);
            halfHeight            = std::atanh(kleinHeight);
        }

        // Placement of the tile reached by going `row` tiles down, then `column` tiles right.
        SIsometry placement(int column, int row) const {
            return translation(0, 1, 2 * halfHeight * row) * translation(1, 0, 2 * halfWidth * column);
        }

        // The placement of the tile that p is on. Walks there from the origin.
        SIsometry tileAt(const SPoint& p) const {
            constexpr int MAX_STEPS = 256;
            SIsometry     placement;
            for (int i = 0; i < MAX_STEPS; ++i) {
                const SPoint LOCAL = placement.inverse() * p;
                if (std::abs(LOCAL.x) > kleinWidth * LOCAL.z)
                    placement = placement * translation(1, 0, std::copysign(2 * halfWidth, LOCAL.x));
                else if (std::abs(LOCAL.y) > kleinHeight * LOCAL.z)
                    placement = placement * translation(0, 1, std::copysign(2 * halfHeight, LOCAL.y));
                else
                    break;
            }
            return normalized(placement);
        }

        // The tiles that share an edge with this one: right, down, left, up
        std::array<SIsometry, 4> neighbors(const SIsometry& placement) const {
            return {normalized(placement * translation(1, 0, 2 * halfWidth)), normalized(placement * translation(0, 1, 2 * halfHeight)),
                    normalized(placement * translation(1, 0, -2 * halfWidth)), normalized(placement * translation(0, 1, -2 * halfHeight))};
        }

        // p is relative to the tile's placement
        bool contains(const SPoint& p) const {
            return std::abs(p.x / p.z) <= kleinWidth && std::abs(p.y / p.z) <= kleinHeight;
        }

        struct SBounds {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        };

        // Bounding box on screen. toView = view * placement
        SBounds bounds(const SIsometry& toView, const SProjection& projection) const {
            constexpr int STEPS = 16;
            SBounds       b{1e30, 1e30, -1e30, -1e30};
            const auto    ADD = [&](double kx, double ky) {
                const double Z      = 1 / std::sqrt(1 - kx * kx - ky * ky);
                const auto [sx, sy] = projection.project(toView * SPoint{kx * Z, ky * Z, Z});
                b.x1                = std::min(b.x1, sx);
                b.y1                = std::min(b.y1, sy);
                b.x2                = std::max(b.x2, sx);
                b.y2                = std::max(b.y2, sy);
            };
            for (int i = 0; i <= STEPS; ++i) {
                const double T = 2.0 * i / STEPS - 1;
                ADD(T * kleinWidth, -kleinHeight);
                ADD(T * kleinWidth, kleinHeight);
                ADD(-kleinWidth, T * kleinHeight);
                ADD(kleinWidth, T * kleinHeight);
            }
            return b;
        }
    };
}
