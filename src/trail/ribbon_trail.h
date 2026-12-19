#pragma once

#include <chrono>
#include <cstddef>
#include <deque>
#include <memory>

#include <Eigen/Core>

#include "../platform/gl.hpp"
#include "trail_shader.h"
#include "trail_texture.h"

struct Camera;
class Scene;

// Camera-facing ribbon trail. Samples the selected object's visual center once
// per frame, keeps a lifetime-bounded deque of trail nodes, expands them into a
// triangle strip (two vertices per node) and draws it with the shared trail
// shaders. Lifecycle: spawn on movement -> alive while now - birth < lifetime
// -> fade through aLifeRatio -> popped when expired or over max_segments.
class RibbonTrail
{
public:

    RibbonTrail() = default;
    ~RibbonTrail();

    RibbonTrail(const RibbonTrail&)            = delete;
    RibbonTrail& operator=(const RibbonTrail&) = delete;
    RibbonTrail(RibbonTrail&&)                 = delete;
    RibbonTrail& operator=(RibbonTrail&&)      = delete;

    // Sample, rebuild geometry and draw. Registered as a post-render callback.
    void render(Scene& scene, const Camera& camera);
    // Drop all trail nodes and forget the current source object.
    void clear();
    // Release all OpenGL resources owned by this module.
    void release();
    // Recompile every loaded shader, keeping the old program on failure.
    bool reload_shaders();

private:

    struct Node
    {
        Eigen::Vector3f position   = Eigen::Vector3f::Zero();
        float           birth      = 0.0f;
        float           arc_offset = 0.0f;
    };

    void initialize();
    void update(const Scene& scene, float now);
    void build_geometry(const Camera& camera, float now);
    void draw_sample_points(const Eigen::Matrix4f& view_projection);

    bool initialized_       = false;
    bool initialize_failed_ = false;

    std::chrono::steady_clock::time_point start_time_;

    std::deque<Node> nodes_;
    float            cumulative_arc_    = 0.0f;
    float            last_trail_length_ = 0.0f;
    float            last_update_now_  = -1.0f;
    const void*      source_object_     = nullptr;
    std::size_t      source_id_         = 0;
    bool             has_source_        = false;
    const void*      bounds_object_     = nullptr;
    Eigen::Vector3f  local_bbox_center_ = Eigen::Vector3f::Zero();

    std::unique_ptr<GL::VertexArrayObject>     vao_;
    std::unique_ptr<GL::ArrayBuffer<float, 3>> positions_;
    std::unique_ptr<GL::ArrayBuffer<float, 2>> uvs_;
    std::unique_ptr<GL::ArrayBuffer<float, 1>> lifetimes_;
    std::unique_ptr<GL::ElementArrayBuffer<3>> indices_;
    std::unique_ptr<TrailShader>               basic_shader_;
    std::unique_ptr<TrailShader>               energy_shader_;
    std::unique_ptr<TrailShader>               fire_shader_;
    std::unique_ptr<TrailShader>               blade_shader_;
    std::unique_ptr<TrailShader>               silk_shader_;
    std::unique_ptr<TrailTexture>              noise_texture_;
};

// Process-wide ribbon instance, created lazily on first use.
inline RibbonTrail& ribbon_trail()
{
    static RibbonTrail trail;
    return trail;
}
