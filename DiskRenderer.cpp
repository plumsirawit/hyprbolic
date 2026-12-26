#include "DiskRenderer.hpp"
#include "Shaders.hpp"
#include "globals.hpp"

#include <hyprland/src/render/OpenGL.hpp>

#include <algorithm>
#include <cmath>
#include <string>

using namespace Hyperbolic;

static GLuint compileShader(GLenum type, const std::string& source) {
    const GLuint SHADER = glCreateShader(type);
    const char*  SRC    = source.c_str();
    glShaderSource(SHADER, 1, &SRC, nullptr);
    glCompileShader(SHADER);

    GLint ok = GL_FALSE;
    glGetShaderiv(SHADER, GL_COMPILE_STATUS, &ok);
    if (ok == GL_TRUE)
        return SHADER;

    GLint length = 0;
    glGetShaderiv(SHADER, GL_INFO_LOG_LENGTH, &length);
    std::string log(std::max(length, 1), '\0');
    glGetShaderInfoLog(SHADER, log.size(), nullptr, log.data());
    LOG(Log::ERR, "[hyprbolic] shader compilation failed: {}", log.c_str());

    glDeleteShader(SHADER);
    return 0;
}

bool CDiskRenderer::SProgram::compile(const char* fragment) {
    const GLuint VERT = compileShader(GL_VERTEX_SHADER, Shaders::VERTEX);
    const GLuint FRAG = compileShader(GL_FRAGMENT_SHADER, std::string{Shaders::FRAGMENT_COMMON} + fragment);

    if (VERT && FRAG) {
        id = glCreateProgram();
        glAttachShader(id, VERT);
        glAttachShader(id, FRAG);
        glLinkProgram(id);

        GLint ok = GL_FALSE;
        glGetProgramiv(id, GL_LINK_STATUS, &ok);
        if (ok != GL_TRUE) {
            LOG(Log::ERR, "[hyprbolic] linking the shaders failed");
            glDeleteProgram(id);
            id = 0;
        }
    }

    // no-ops for 0. The program keeps what it needs.
    glDeleteShader(VERT);
    glDeleteShader(FRAG);
    return id;
}

GLint CDiskRenderer::SProgram::uniform(const char* name) const {
    return glGetUniformLocation(id, name);
}

CDiskRenderer::CDiskRenderer() {
    Render::GL::g_pHyprOpenGL->makeEGLCurrent();

    m_tile.compile(Shaders::FRAGMENT_TILE);
    m_background.compile(Shaders::FRAGMENT_BACKGROUND);
    glGenVertexArrays(1, &m_vao);
}

CDiskRenderer::~CDiskRenderer() {
    if (!Render::GL::g_pHyprOpenGL)
        return;

    Render::GL::g_pHyprOpenGL->makeEGLCurrent();
    glDeleteProgram(m_tile.id);
    glDeleteProgram(m_background.id);
    glDeleteVertexArrays(1, &m_vao);
}

bool CDiskRenderer::good() const {
    return m_tile.id && m_background.id;
}

void CDiskRenderer::begin() {
    glGetIntegerv(GL_CURRENT_PROGRAM, &m_previousProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &m_previousVAO);

    Render::GL::g_pHyprOpenGL->disableScissor();
    Render::GL::g_pHyprOpenGL->blend(true);
    Render::GL::g_pHyprOpenGL->setActiveTexture(GL_TEXTURE0);
    glBindVertexArray(m_vao);
}

void CDiskRenderer::end() {
    glBindVertexArray(m_previousVAO);
    // Hyprland skips glUseProgram() if it thinks that its shader is still bound
    glUseProgram(m_previousProgram);
}

void CDiskRenderer::setCommonUniforms(const SProgram& program, const SFrame& frame, const SIsometry& fromView, const STile::SBounds& rect) {
    std::array<GLfloat, 9> matrix;
    std::ranges::copy(fromView.m, matrix.begin());

    glUseProgram(program.id);
    glUniform4f(program.uniform("u_rect"), rect.x1, rect.y1, rect.x2, rect.y2);
    glUniform2f(program.uniform("u_resolution"), frame.resolution.x, frame.resolution.y);
    glUniform1f(program.uniform("u_radius"), frame.projection.radius);
    glUniform1f(program.uniform("u_lambda"), frame.projection.lambda);
    glUniformMatrix3fv(program.uniform("u_fromView"), 1, GL_TRUE, matrix.data());
    glUniform2f(program.uniform("u_cellSize"), frame.tile.kleinWidth, frame.tile.kleinHeight);
    glUniform2f(program.uniform("u_tileSize"), std::tanh(frame.tile.halfWidth - frame.gap / 2), std::tanh(frame.tile.halfHeight - frame.gap / 2));
    glUniform1f(program.uniform("u_rounding"), frame.rounding);
    glUniform4f(program.uniform("u_bgColor"), frame.background.r, frame.background.g, frame.background.b, 1);
    glUniform1i(program.uniform("u_texture"), 0);
}

void CDiskRenderer::drawBackground(const SFrame& frame, SP<Render::ITexture> texture, float opacity, const CHyprColor& outline, float outlineSize) {
    if (!texture || !texture->ok())
        return;

    // Start at the tile in the center of the screen. The shader only has floats, and this keeps the numbers small, no
    // matter how far away from the origin we are.
    const auto CENTER = upright(frame.view, frame.tile.tileAt(frame.view.inverse().origin()));
    setCommonUniforms(m_background, frame, (frame.view * CENTER).inverse(), {0, 0, frame.resolution.x, frame.resolution.y});

    glUniform2f(m_background.uniform("u_stepX"), std::cosh(2 * frame.tile.halfWidth), std::sinh(2 * frame.tile.halfWidth));
    glUniform2f(m_background.uniform("u_stepY"), std::cosh(2 * frame.tile.halfHeight), std::sinh(2 * frame.tile.halfHeight));
    glUniform1f(m_background.uniform("u_opacity"), opacity);
    glUniform4f(m_background.uniform("u_outlineColor"), outline.r, outline.g, outline.b, outline.a);
    glUniform1f(m_background.uniform("u_outlineSize"), outlineSize);

    drawWith(texture);
}

void CDiskRenderer::drawTile(const SFrame& frame, const SIsometry& placement, SP<Render::ITexture> texture, const STileStyle& style) {
    if (!texture || !texture->ok())
        return;

    const auto TOVIEW = frame.view * upright(frame.view, placement);
    auto       rect   = frame.tile.bounds(TOVIEW, frame.projection);
    // it's there, but nobody could see it
    if (rect.x2 - rect.x1 < 1 || rect.y2 - rect.y1 < 1)
        return;

    // to screen coordinates, plus a bit of space for antialiasing
    rect.x1 = std::max(std::floor(rect.x1 + frame.resolution.x / 2) - 2, 0.0);
    rect.y1 = std::max(std::floor(rect.y1 + frame.resolution.y / 2) - 2, 0.0);
    rect.x2 = std::min(std::ceil(rect.x2 + frame.resolution.x / 2) + 2, frame.resolution.x);
    rect.y2 = std::min(std::ceil(rect.y2 + frame.resolution.y / 2) + 2, frame.resolution.y);
    if (rect.x1 >= rect.x2 || rect.y1 >= rect.y2)
        return;

    setCommonUniforms(m_tile, frame, TOVIEW.inverse(), rect);

    glUniform1f(m_tile.uniform("u_borderSize"), style.borderSize);
    glUniform4f(m_tile.uniform("u_borderColor"), style.borderColor.r, style.borderColor.g, style.borderColor.b, style.borderColor.a);

    drawWith(texture);
}

void CDiskRenderer::drawWith(SP<Render::ITexture> texture) {
    texture->bind();
    texture->setTexParameter(GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    texture->unbind();
}

void CDiskRenderer::generateMipmaps(SP<Render::ITexture> texture) {
    Render::GL::g_pHyprOpenGL->makeEGLCurrent();
    Render::GL::g_pHyprOpenGL->setActiveTexture(GL_TEXTURE0);
    texture->bind();
    glGenerateMipmap(GL_TEXTURE_2D);
    texture->unbind();
}
