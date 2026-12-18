#pragma once

#include <chrono>
#include <memory>

#include "../platform/gl.hpp"
#include "trail_shader.h"
#include "trail_texture.h"

struct Camera;

// Standalone preview of the trail vertex contract. Draws a camera-facing quad
// using the shared vertex layout (position/uv/lifetime) so the trail state and
// shaders can be exercised without the geometry generators.
class TrailTestSandbox
{
public:

    TrailTestSandbox() = default;
    ~TrailTestSandbox();

    TrailTestSandbox(const TrailTestSandbox&)            = delete;
    TrailTestSandbox& operator=(const TrailTestSandbox&) = delete;
    TrailTestSandbox(TrailTestSandbox&&)                 = delete;
    TrailTestSandbox& operator=(TrailTestSandbox&&)      = delete;

    void render(const Camera& camera);
    void release();
    // Recompile every loaded shader, keeping the old program on failure.
    bool reload_shaders();

private:

    void initialize();
    void update_quad_vertices(const Camera& camera);

    bool initialized_       = false;
    bool initialize_failed_ = false;

    std::chrono::steady_clock::time_point start_time_;

    std::unique_ptr<GL::VertexArrayObject>     vao_;
    std::unique_ptr<GL::ArrayBuffer<float, 3>> positions_;
    std::unique_ptr<GL::ArrayBuffer<float, 2>> uvs_;
    std::unique_ptr<GL::ArrayBuffer<float, 1>> lifetimes_;
    std::unique_ptr<GL::ElementArrayBuffer<3>> indices_;
    std::unique_ptr<TrailShader>               basic_shader_;
    std::unique_ptr<TrailShader>               energy_shader_;
    std::unique_ptr<TrailShader>               fire_shader_;
    std::unique_ptr<TrailShader>               silk_shader_;
    std::unique_ptr<TrailTexture>              noise_texture_;
};

// Process-wide sandbox instance, created lazily on first use.
inline TrailTestSandbox& trail_test_sandbox()
{
    static TrailTestSandbox sandbox;
    return sandbox;
}
