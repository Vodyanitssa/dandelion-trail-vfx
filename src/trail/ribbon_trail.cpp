#include "ribbon_trail.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include <Eigen/Core>
#include <Eigen/Geometry>

#include "../platform/gl.hpp"
#include "../scene/camera.h"
#include "../scene/object.h"
#include "../scene/scene.h"
#include "../utils/logger.h"
#include "trail_config.h"
#include "trail_gl_state.h"

using Eigen::Matrix4f;
using Eigen::Vector3f;

namespace {
constexpr unsigned int position_location = 0;
constexpr unsigned int uv_location       = 1;
constexpr unsigned int life_location     = 2;
constexpr int          max_new_per_frame  = 4;
} // namespace

RibbonTrail::~RibbonTrail()
{
    release();
}

void RibbonTrail::release()
{
    fire_shader_.reset();
    energy_shader_.reset();
    silk_shader_.reset();
    blade_shader_.reset();
    basic_shader_.reset();
    noise_texture_.reset();
    indices_.reset();
    lifetimes_.reset();
    uvs_.reset();
    positions_.reset();
    vao_.reset();
    nodes_.clear();
    cumulative_arc_    = 0.0f;
    last_trail_length_ = 0.0f;
    last_update_now_   = -1.0f;
    source_object_     = nullptr;
    bounds_object_     = nullptr;
    has_source_        = false;
    initialized_       = false;
    initialize_failed_ = false;
}

void RibbonTrail::clear()
{
    nodes_.clear();
    cumulative_arc_    = 0.0f;
    last_trail_length_ = 0.0f;
    last_update_now_   = -1.0f;
    source_object_     = nullptr;
    has_source_        = false;
    bounds_object_     = nullptr;
}

bool RibbonTrail::reload_shaders()
{
    bool                                       ok        = true;
    bool                                       any       = false;
    const std::pair<const char*, TrailShader*> shaders[] = {
        {"basic",  basic_shader_.get() },
        {"energy", energy_shader_.get()},
        {"fire",   fire_shader_.get()  },
        {"blade",  blade_shader_.get() },
        {"silk",   silk_shader_.get()  },
    };
    for (const auto& [name, shader]: shaders) {
        if (shader == nullptr)
            continue;
        any = true;
        if (!shader->reload()) {
            get_logger("Ribbon Trail")->error("Failed to reload {} shader, keeping previous", name);
            ok = false;
        }
    }
    return any && ok;
}

void RibbonTrail::initialize()
{
    initialized_       = true;
    initialize_failed_ = false;

    const auto logger = get_logger("Ribbon Trail");

    basic_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_basic.frag"
    );
    if (!basic_shader_->load()) {
        logger->error("Failed to load ribbon basic shader");
        initialize_failed_ = true;
        return;
    }

    energy_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_energy.frag"
    );
    if (!energy_shader_->load()) {
        logger->error("Failed to load ribbon energy shader, falling back to basic");
        energy_shader_.reset();
    }

    fire_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_fire.frag"
    );
    if (!fire_shader_->load()) {
        logger->error("Failed to load ribbon fire shader, falling back");
        fire_shader_.reset();
    }

    blade_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_blade.frag"
    );
    if (!blade_shader_->load()) {
        logger->error("Failed to load ribbon blade shader, falling back");
        blade_shader_.reset();
    }

    silk_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_silk.frag"
    );
    if (!silk_shader_->load()) {
        logger->error("Failed to load ribbon silk shader, falling back");
        silk_shader_.reset();
    }

    noise_texture_ = std::make_unique<TrailTexture>();
    if (!noise_texture_->load("resources/textures/noise_perlin.png", true)) {
        logger->error("Failed to load noise texture, fire/silk presets disabled for ribbon");
        noise_texture_.reset();
        fire_shader_.reset();
    }

    start_time_ = std::chrono::steady_clock::now();

    vao_ = std::make_unique<GL::VertexArrayObject>();
    vao_->bind();

    positions_ = std::make_unique<GL::ArrayBuffer<float, 3>>(GL_DYNAMIC_DRAW, position_location);
    uvs_       = std::make_unique<GL::ArrayBuffer<float, 2>>(GL_DYNAMIC_DRAW, uv_location);
    lifetimes_ = std::make_unique<GL::ArrayBuffer<float, 1>>(GL_DYNAMIC_DRAW, life_location);
    indices_   = std::make_unique<GL::ElementArrayBuffer<3>>(GL_DYNAMIC_DRAW);

    // Seed one dummy quad so attribute pointers and the element buffer are
    // recorded into the VAO before the first real trail exists.
    positions_->append(0.0f, 0.0f, 0.0f);
    positions_->append(1.0f, 0.0f, 0.0f);
    positions_->append(1.0f, 1.0f, 0.0f);
    positions_->append(0.0f, 1.0f, 0.0f);
    uvs_->append(0.0f, 0.0f);
    uvs_->append(1.0f, 0.0f);
    uvs_->append(1.0f, 1.0f);
    uvs_->append(0.0f, 1.0f);
    lifetimes_->append(1.0f);
    lifetimes_->append(0.5f);
    lifetimes_->append(0.0f);
    lifetimes_->append(1.0f);
    indices_->append(0u, 1u, 2u);
    indices_->append(0u, 2u, 3u);
    positions_->to_gpu();
    uvs_->to_gpu();
    lifetimes_->to_gpu();
    indices_->to_gpu();
    vao_->release();

    GLint stencil_bits = 0;
    glGetFramebufferAttachmentParameteriv(
        GL_FRAMEBUFFER, GL_STENCIL, GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE, &stencil_bits
    );
    logger->info("Ribbon trail initialized (stencil bits: {})", stencil_bits);
}

void RibbonTrail::update(const Scene& scene, float now)
{
    const TrailConfig& config = trail_config();

    float dt = (last_update_now_ >= 0.0f) ? (now - last_update_now_) : (1.0f / 60.0f);
    dt       = std::clamp(dt, 0.0f, 0.1f);
    last_update_now_ = now;

    const Object*      src    = scene.selected_object;
    const bool active         = src != nullptr && config.enabled
                             && (config.mode == TrailMode::Ribbon || config.mode == TrailMode::Both);

    if (!active) {
        nodes_.clear();
        has_source_    = false;
        source_object_ = nullptr;
        bounds_object_ = nullptr;
        return;
    }

    // Switching the selected object clears the trail so it never jumps between
    // two unrelated positions.
    if (!has_source_ || src != source_object_ || src->id != source_id_) {
        nodes_.clear();
        cumulative_arc_ = 0.0f;
        source_object_  = src;
        source_id_      = src->id;
        has_source_     = true;
    }

    // Same emitter convention as the particle trail: the visual center of the
    // mesh after the object transform, not the raw translation field.
    if (src != bounds_object_) {
        bounds_object_        = src;
        local_bbox_center_    = Vector3f::Zero();
        const auto& positions = src->mesh.positions;
        if (!positions.empty()) {
            Vector3f min = positions.front();
            Vector3f max = positions.front();
            for (const Vector3f& p: positions) {
                min = min.cwiseMin(p);
                max = max.cwiseMax(p);
            }
            local_bbox_center_ = 0.5f * (min + max);
        }
    }
    const Matrix4f model  = src->model();
    const Vector3f target = (model * local_bbox_center_.homogeneous()).head<3>();

    const int   max_nodes = std::max(2, config.max_segments);
    const float lifetime  = std::max(config.lifetime, 0.01f);

    // 1) Lifetime expiration: back is the oldest node.
    while (!nodes_.empty() && now - nodes_.back().birth > lifetime) nodes_.pop_back();

    // 2) Segment budget.
    while (nodes_.size() > static_cast<std::size_t>(max_nodes)) nodes_.pop_back();

    if (nodes_.empty()) {
        cumulative_arc_ = 0.0f;
        nodes_.push_front({target, now, 0.0f});
        return;
    }

    const float    min_dist = std::max(0.01f, std::max(config.width_head, 0.0f) * 0.12f);
    const Vector3f head_pos = nodes_.front().position;
    const Vector3f delta    = target - head_pos;
    const float    dist     = delta.norm();

    if (dist >= min_dist) {
        // Spread this frame's displacement across a few interpolated nodes so the
        // ribbon stays continuous; the last node lands exactly on the target.
        const int steps =
            std::min(max_new_per_frame, std::max(1, static_cast<int>(std::ceil(dist / min_dist))));
        const float born_start = now - dt;
        const float arc_base   = cumulative_arc_;
        for (int k = 1; k <= steps; ++k) {
            const float a     = static_cast<float>(k) / static_cast<float>(steps);
            const float birth = born_start + a * dt;
            nodes_.push_front({head_pos + delta * a, birth, arc_base + dist * a});
        }
        cumulative_arc_ = arc_base + dist;
        while (nodes_.size() > static_cast<std::size_t>(max_nodes)) nodes_.pop_back();
    }
}

void RibbonTrail::build_geometry(const Camera& camera, float now)
{
    positions_->data.clear();
    uvs_->data.clear();
    lifetimes_->data.clear();
    indices_->data.clear();
    last_trail_length_ = 0.0f;

    const int n = static_cast<int>(nodes_.size());
    if (n < 2)
        return;

    const TrailConfig& config   = trail_config();
    const float        lifetime = std::max(config.lifetime, 0.01f);

    std::vector<float> arc(static_cast<std::size_t>(n), 0.0f);
    for (int i = 1; i < n; ++i)
        arc[static_cast<std::size_t>(i)] = arc[static_cast<std::size_t>(i - 1)]
                                         + (nodes_[static_cast<std::size_t>(i)].position
                                            - nodes_[static_cast<std::size_t>(i - 1)].position)
                                               .norm();

    const float total = arc.back();
    if (total < 1e-6f)
        return;
    last_trail_length_ = total;

    Vector3f prev_side     = Vector3f::Zero();
    bool     has_prev_side = false;

    for (int i = 0; i < n; ++i) {
        const Vector3f p = nodes_[static_cast<std::size_t>(i)].position;

        // Tangent points toward the head (front of the deque is the newest).
        Vector3f tangent = Vector3f::Zero();
        if (i == 0)
            tangent = nodes_[0].position - nodes_[1].position;
        else if (i == n - 1)
            tangent = nodes_[static_cast<std::size_t>(n - 2)].position - p;
        else
            tangent = nodes_[static_cast<std::size_t>(i - 1)].position
                    - nodes_[static_cast<std::size_t>(i + 1)].position;

        Vector3f side = Vector3f::Zero();
        if (tangent.squaredNorm() >= 1e-12f) {
            tangent.normalize();
            Vector3f view = camera.position - p;
            if (view.squaredNorm() >= 1e-12f) {
                view.normalize();
                side = tangent.cross(view);
            }
            // Degenerate when the tangent is parallel to the view direction.
            if (side.squaredNorm() < 1e-6f)
                side = tangent.cross(camera.world_up);
        }
        // Fall back to the previous cross-section, then to any perpendicular
        // direction. Never skip a node: indices are built from a fixed
        // two-vertices-per-node layout.
        if (side.squaredNorm() < 1e-6f && has_prev_side)
            side = prev_side;
        if (side.squaredNorm() < 1e-6f && tangent.squaredNorm() >= 1e-12f) {
            Vector3f axis = Vector3f::UnitX();
            if (std::fabs(tangent.x()) > std::fabs(tangent.y()))
                axis = Vector3f::UnitY();
            if (std::fabs(tangent.z()) > std::fabs(tangent.x())
                && std::fabs(tangent.z()) > std::fabs(tangent.y()))
                axis = Vector3f::UnitZ();
            side = tangent.cross(axis);
        }
        if (side.squaredNorm() >= 1e-12f) {
            side.normalize();
            if (has_prev_side && side.dot(prev_side) < 0.0f)
                side = -side;
            prev_side     = side;
            has_prev_side = true;
        } else {
            side = Vector3f::Zero();
        }

        const float u         = arc[static_cast<std::size_t>(i)] / total;
        const float time_life = std::clamp(
            1.0f - (now - nodes_[static_cast<std::size_t>(i)].birth) / lifetime, 0.0f, 1.0f
        );
        const float life = time_life;
        // For Silk, keep the mid-section gracefully broad and airy before tapering.
        const float taper =
            (config.shader == TrailShaderPreset::Silk) ? std::pow(u, 1.45f) : u;
        const float width =
            std::max(0.0f, config.width_head + (config.width_tail - config.width_head) * taper);
        const float half_w = 0.5f * width;

        const Vector3f left  = p - side * half_w;
        const Vector3f right = p + side * half_w;

        positions_->append(left.x(), left.y(), left.z());
        positions_->append(right.x(), right.y(), right.z());
        uvs_->append(u, 0.0f);
        uvs_->append(u, 1.0f);
        lifetimes_->append(life);
        lifetimes_->append(life);
    }

    const int segments = static_cast<int>(positions_->count() / 2) - 1;
    for (int i = 0; i < segments; ++i) {
        const unsigned base = static_cast<unsigned>(2 * i);
        indices_->append(base, base + 1u, base + 2u);
        indices_->append(base + 1u, base + 3u, base + 2u);
    }
}

void RibbonTrail::render(Scene& scene, const Camera& camera)
{
    const TrailConfig& config = trail_config();
    if (!config.enabled || config.mode == TrailMode::Off || config.mode == TrailMode::Particle) {
        clear();
        return;
    }

    if (!initialized_) {
        initialize();
        if (initialize_failed_)
            return;
    }

    const float now =
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start_time_).count();

    update(scene, now);
    if (nodes_.size() < 2)
        return;

    GLStateGuard state_guard;

    build_geometry(camera, now);
    if (indices_->data.empty())
        return;

    vao_->bind();
    positions_->to_gpu();
    uvs_->to_gpu();
    lifetimes_->to_gpu();
    indices_->bind();
    indices_->to_gpu();

    glEnable(GL_BLEND);
    if (config.blend == TrailBlendMode::Additive)
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    else if (config.blend == TrailBlendMode::Premultiplied)
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    else
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    if (config.wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    TrailShader* shader = basic_shader_.get();
    if (config.shader == TrailShaderPreset::Energy && energy_shader_) {
        shader = energy_shader_.get();
    } else if (config.shader == TrailShaderPreset::Fire && fire_shader_ && noise_texture_) {
        shader = fire_shader_.get();
    } else if (config.shader == TrailShaderPreset::ParticleGlow && energy_shader_) {
        // Ribbons do not use the particle glow texture; use the closest ribbon look.
        shader = energy_shader_.get();
    } else if (config.shader == TrailShaderPreset::Blade && blade_shader_) {
        shader = blade_shader_.get();
    } else if (config.shader == TrailShaderPreset::Silk && silk_shader_) {
        shader = silk_shader_.get();
    }

    if (shader == nullptr) {
        vao_->release();
        return;
    }

    Camera         cam             = camera;
    const Matrix4f view_projection = cam.projection() * cam.view();
    const Matrix4f model           = Matrix4f::Identity();

    shader->use();
    shader->set_uniform("model", model);
    shader->set_uniform("view_projection", view_projection);

    const float elapsed = std::fmod(now, 1000.0f);

    if (shader == energy_shader_.get()) {
        shader->set_uniform("uTime", elapsed);
        shader->set_uniform("uColorHead", config.color_head);
        shader->set_uniform("uColorTail", config.color_tail);
        shader->set_uniform("uSpeed", config.flow_speed);
        shader->set_uniform("uCorePower", config.core_power);
        shader->set_uniform("uEdgeSoftness", config.edge_softness);
        shader->set_uniform("uGlobalAlpha", config.global_alpha);
    } else if (shader == fire_shader_.get()) {
        noise_texture_->bind(0);
        shader->set_uniform("uTime", elapsed);
        shader->set_uniform("uNoiseTex", 0);
        shader->set_uniform("uNoiseScale", config.noise_scale);
        shader->set_uniform("uNoiseStrength", config.noise_strength);
        shader->set_uniform("uDissolve", config.dissolve);
        shader->set_uniform("uColorHot", config.burn_color);
        shader->set_uniform("uFlowSpeed", config.flow_speed);
        shader->set_uniform("uTiling", config.uv_tiling);
        shader->set_uniform("uCorePower", config.core_power);
        shader->set_uniform("uEdgeSoftness", config.edge_softness);
        shader->set_uniform("uGlowIntensity", config.glow_intensity);
        shader->set_uniform("uGlobalAlpha", config.global_alpha);
        shader->set_uniform("uLifePower", config.life_power);
    } else if (shader == blade_shader_.get()) {
        shader->set_uniform("uTime", elapsed);
        shader->set_uniform("uColorHead", config.color_head);
        shader->set_uniform("uColorMid", config.color_mid);
        shader->set_uniform("uColorTail", config.color_tail);
        shader->set_uniform("uSpeed", config.flow_speed);
        shader->set_uniform("uCorePower", config.core_power);
        shader->set_uniform("uEdgeSoftness", config.edge_softness);
        shader->set_uniform("uGlobalAlpha", config.global_alpha);
        shader->set_uniform("uBreathSpeed", config.breath_speed);
        shader->set_uniform("uGlowIntensity", config.glow_intensity);
        shader->set_uniform("uTiling", config.uv_tiling);
        if (noise_texture_) {
            noise_texture_->bind(0);
            shader->set_uniform("uNoiseTex", 0);
            shader->set_uniform("uNoiseScale", config.noise_scale);
            shader->set_uniform("uNoiseStrength", config.noise_strength);
        } else {
            shader->set_uniform("uNoiseStrength", 0.0f);
        }
    } else if (shader == silk_shader_.get()) {
        shader->set_uniform("uTime", elapsed);
        shader->set_uniform("uColorHead", config.color_head);
        shader->set_uniform("uColorMid", config.color_mid);
        shader->set_uniform("uColorTail", config.color_tail);
        shader->set_uniform("uSpeed", config.flow_speed);
        shader->set_uniform("uCorePower", config.core_power);
        shader->set_uniform("uEdgeSoftness", config.edge_softness);
        shader->set_uniform("uGlobalAlpha", config.global_alpha);
        shader->set_uniform("uBreathSpeed", config.breath_speed);
        shader->set_uniform("uGlowIntensity", config.glow_intensity);
        shader->set_uniform("uTiling", config.uv_tiling);
        shader->set_uniform("uStrands", config.silk_strands);
        shader->set_uniform("uWave", config.silk_wave);
        shader->set_uniform("uTrailLength", last_trail_length_);
        shader->set_uniform("uArcHead", nodes_.front().arc_offset);
        shader->set_uniform("uRibbonWidth", std::max(config.width_head, 0.05f));
        shader->set_uniform(
            "uPremultiplied", config.blend == TrailBlendMode::Premultiplied ? 1 : 0
        );
        if (noise_texture_) {
            noise_texture_->bind(0);
            shader->set_uniform("uNoiseTex", 0);
            shader->set_uniform("uNoiseScale", config.noise_scale);
            shader->set_uniform("uNoiseStrength", config.noise_strength);
        } else {
            shader->set_uniform("uNoiseStrength", 0.0f);
        }
    }

    if (config.stencil_dedupe) {
        glStencilMask(0xFF);
        glClearStencil(0);
        glClear(GL_STENCIL_BUFFER_BIT);
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_EQUAL, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
    }

    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT,
        static_cast<void*>(0)
    );

    if (config.stencil_dedupe)
        glDisable(GL_STENCIL_TEST);

    if (config.wireframe && basic_shader_) {
        draw_sample_points(view_projection);
    }

    vao_->release();
}

void RibbonTrail::draw_sample_points(const Matrix4f& view_projection)
{
    // Debug view: show the trail nodes (sampling points) on top of the mesh
    // wireframe. GLStateGuard does not save the point size, so save it here.
    GLfloat previous_point_size = 1.0f;
    glGetFloatv(GL_POINT_SIZE, &previous_point_size);

    positions_->data.clear();
    for (const Node& node: nodes_)
        positions_->append(node.position.x(), node.position.y(), node.position.z());
    positions_->to_gpu();

    const Matrix4f model = Matrix4f::Identity();
    basic_shader_->use();
    basic_shader_->set_uniform("model", model);
    basic_shader_->set_uniform("view_projection", view_projection);
    glPointSize(8.0f);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(nodes_.size()));
    glPointSize(previous_point_size);
}
