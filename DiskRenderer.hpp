#pragma once

#include "Hyperbolic.hpp"

#include <hyprland/src/helpers/Color.hpp>
#include <hyprland/src/helpers/math/Math.hpp>
#include <hyprland/src/render/Texture.hpp>
#include <GLES3/gl32.h>

// Everything that talks to OpenGL directly.
class CDiskRenderer {
  public:
    CDiskRenderer();
    ~CDiskRenderer();

    CDiskRenderer(const CDiskRenderer&)            = delete;
    CDiskRenderer& operator=(const CDiskRenderer&) = delete;

    bool           good() const;

    struct SFrame {
        Vector2D                resolution;
        Hyperbolic::SProjection projection;
        Hyperbolic::SIsometry   view; // plane -> what's in front of the camera
        Hyperbolic::STile       tile;
        CHyprColor              background;
        float                   gap      = 0; // between tiles, in hyperbolic units
        float                   rounding = 0; // in Klein units
    };

    struct STileStyle {
        CHyprColor borderColor;
        float      borderSize = 0; // in Klein units
    };

    // Has to surround the draw calls. Hyprland tracks the GL state, so we have to leave it as we found it.
    void begin();
    void end();

    // Fills the whole plane with tiles that look like `texture`. The outline is in pixels.
    void drawBackground(const SFrame& frame, SP<Render::ITexture> texture, float opacity, const CHyprColor& outline, float outlineSize);
    void drawTile(const SFrame& frame, const Hyperbolic::SIsometry& placement, SP<Render::ITexture> texture, const STileStyle& style);

    // To be called after the contents of the texture have changed
    static void generateMipmaps(SP<Render::ITexture> texture);

  private:
    struct SProgram {
        GLuint id = 0;

        bool   compile(const char* fragment);
        GLint  uniform(const char* name) const;
    };

    void     setCommonUniforms(const SProgram& program, const SFrame& frame, const Hyperbolic::SIsometry& fromView, const Hyperbolic::STile::SBounds& rect);
    void     drawWith(SP<Render::ITexture> texture);

    SProgram m_tile, m_background;
    GLuint   m_vao             = 0;
    GLint    m_previousProgram = 0;
    GLint    m_previousVAO     = 0;
};
