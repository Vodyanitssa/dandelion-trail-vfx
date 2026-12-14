#pragma once

#include <cstddef>
#include <vector>

#include <glad/glad.h>

// RAII helper that snapshots the OpenGL state touched by trail rendering and
// restores it on destruction. Construct it before changing state and let it
// fall out of scope to leave the caller's state untouched.
class GLStateGuard
{
public:

    GLStateGuard()
    {
        blend_enabled_ = glIsEnabled(GL_BLEND) == GL_TRUE;
        glGetIntegerv(GL_BLEND_SRC_RGB, &blend_src_rgb_);
        glGetIntegerv(GL_BLEND_DST_RGB, &blend_dst_rgb_);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &blend_src_alpha_);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &blend_dst_alpha_);

        depth_test_enabled_  = glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
        GLboolean depth_mask = GL_TRUE;
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
        depth_mask_ = depth_mask == GL_TRUE;

        cull_enabled_ = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
        glGetIntegerv(GL_POLYGON_MODE, polygon_mode_);

        glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vertex_array_);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture_);

        GLint max_units = 0;
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &max_units);
        if (max_units > 0) {
            texture_bindings_.resize(static_cast<std::size_t>(max_units));
            for (GLint i = 0; i < max_units; ++i) {
                glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(i));
                glGetIntegerv(
                    GL_TEXTURE_BINDING_2D, &texture_bindings_[static_cast<std::size_t>(i)]
                );
            }
            glActiveTexture(static_cast<GLenum>(active_texture_));
        }
    }

    ~GLStateGuard()
    {
        for (std::size_t i = 0; i < texture_bindings_.size(); ++i) {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(i));
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture_bindings_[i]));
        }
        glActiveTexture(static_cast<GLenum>(active_texture_));

        glUseProgram(static_cast<GLuint>(program_));
        glBindVertexArray(static_cast<GLuint>(vertex_array_));

        glPolygonMode(GL_FRONT, static_cast<GLenum>(polygon_mode_[0]));
        glPolygonMode(GL_BACK, static_cast<GLenum>(polygon_mode_[1]));

        if (blend_enabled_)
            glEnable(GL_BLEND);
        else
            glDisable(GL_BLEND);
        glBlendFuncSeparate(
            static_cast<GLenum>(blend_src_rgb_), static_cast<GLenum>(blend_dst_rgb_),
            static_cast<GLenum>(blend_src_alpha_), static_cast<GLenum>(blend_dst_alpha_)
        );

        if (depth_test_enabled_)
            glEnable(GL_DEPTH_TEST);
        else
            glDisable(GL_DEPTH_TEST);
        glDepthMask(depth_mask_ ? GL_TRUE : GL_FALSE);

        if (cull_enabled_)
            glEnable(GL_CULL_FACE);
        else
            glDisable(GL_CULL_FACE);
    }

    GLStateGuard(const GLStateGuard&)            = delete;
    GLStateGuard& operator=(const GLStateGuard&) = delete;
    GLStateGuard(GLStateGuard&&)                 = delete;
    GLStateGuard& operator=(GLStateGuard&&)      = delete;

private:

    bool               blend_enabled_      = false;
    GLint              blend_src_rgb_      = GL_ONE;
    GLint              blend_dst_rgb_      = GL_ZERO;
    GLint              blend_src_alpha_    = GL_ONE;
    GLint              blend_dst_alpha_    = GL_ZERO;
    bool               depth_test_enabled_ = false;
    bool               depth_mask_         = true;
    bool               cull_enabled_       = false;
    GLint              polygon_mode_[2]    = {GL_FILL, GL_FILL};
    GLint              program_            = 0;
    GLint              vertex_array_       = 0;
    GLint              active_texture_     = GL_TEXTURE0;
    std::vector<GLint> texture_bindings_;
};
