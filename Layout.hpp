#pragma once

// Remembers which tile belongs to which workspace. There are infinitely many tiles, only those that have been used are
// in here. Doesn't depend on Hyprland either, see tests/geometry.cpp.

#include "Hyperbolic.hpp"

#include <string>
#include <vector>

class CLayout {
  public:
    // The workspaces from 1 to columns² start as a grid around the origin.
    CLayout(const Hyperbolic::STile& shape, int columns) : m_shape(shape), m_reserved(columns * columns) {
        for (int i = 0; i < m_reserved; ++i) {
            m_claims.push_back({std::to_string(i + 1), shape.placement(i % columns - columns / 2, i / columns - columns / 2)});
        }
    }

    // nullptr if nobody has been there yet. The workspace might not exist anymore, or not yet.
    const std::string* at(const Hyperbolic::SIsometry& tile) const {
        for (const auto& c : m_claims) {
            if (sameTile(c.placement, tile))
                return &c.name;
        }
        return nullptr;
    }

    // part of the initial grid
    bool isReserved(int number) const {
        return number <= m_reserved;
    }

    void claim(const std::string& name, const Hyperbolic::SIsometry& tile) {
        std::erase_if(m_claims, [&](const auto& c) { return c.name == name || sameTile(c.placement, tile); });
        m_claims.push_back({name, tile});
    }

    // Where the workspace is. If it's new, it gets the free tile that's the closest to the origin.
    Hyperbolic::SIsometry place(const std::string& name) {
        for (const auto& c : m_claims) {
            if (c.name == name)
                return c.placement;
        }

        std::vector<Hyperbolic::SIsometry> seen{{}};
        std::vector<Hyperbolic::SIsometry> open{{}};
        while (true) {
            const auto CLOSEST = std::ranges::min_element(open, {}, [](const auto& p) { return p.origin().z; });
            const auto TILE    = *CLOSEST;
            if (!at(TILE)) {
                m_claims.push_back({name, Hyperbolic::upright({}, TILE)});
                return m_claims.back().placement;
            }

            open.erase(CLOSEST);
            for (const auto& n : m_shape.neighbors(TILE)) {
                if (std::ranges::any_of(seen, [&](const auto& s) { return sameTile(s, n); }))
                    continue;
                seen.push_back(n);
                open.push_back(n);
            }
        }
    }

  private:
    struct SClaim {
        std::string           name;
        Hyperbolic::SIsometry placement;
    };

    Hyperbolic::STile   m_shape;
    int                 m_reserved = 0;
    std::vector<SClaim> m_claims;
};
