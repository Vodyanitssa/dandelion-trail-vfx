#include "particle_trail.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

#include <Eigen/Core>
#include <Eigen/Geometry>

#include "../scene/camera.h"
#include "../scene/object.h"
#include "../scene/scene.h"
#include "../utils/logger.h"
#include "../utils/math.hpp"
#include "trail_config.h"
#include "trail_gl_state.h"

using Eigen::Matrix4f;
using Eigen::Vector3f;

namespace {
constexpr unsigned int position_location = 0;
constexpr unsigned int uv_location       = 1;
constexpr unsigned int life_location     = 2;

constexpr float fade_start_ratio         = 0.6f;
constexpr float teleport_distance        = 1.0f;
constexpr int   max_bursts_per_frame     = 64;
constexpr float emitter_velocity_inherit = 0.1f;

// Uniformly distributed direction inside a cone around `axis`.
Vector3f random_cone_direction(std::mt19937& rng, const Vector3f& axis, float half_angle_radians)
{
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const Vector3f a = axis.squaredNorm() > 1e-8f ? axis.normalized() : Vector3f(0.0f, 1.0f, 0.0f);
    const Vector3f helper =
        std::fabs(a.y()) < 0.99f ? Vector3f(0.0f, 1.0f, 0.0f) : Vector3f(1.0f, 0.0f, 0.0f);
    const Vector3f tangent   = a.cross(helper).normalized();
    const Vector3f bitangent = a.cross(tangent);
    const float    angle     = std::clamp(half_angle_radians, 0.0f, pi<float>());
    const float    cos_theta = 1.0f - unit(rng) * (1.0f - std::cos(angle));
    const float    sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
    const float    phi       = unit(rng) * 2.0f * pi<float>();
    return (a * cos_theta + tangent * (std::cos(phi) * sin_theta)
            + bitangent * (std::sin(phi) * sin_theta))
        .normalized();
}
} // namespace

ParticleTrail::~ParticleTrail()
{
    release();
}

void ParticleTrail::release()
{
    particle_shader_.reset();
    energy_shader_.reset();
    basic_shader_.reset();
    glow_texture_.reset();
    indices_.reset();
    lifetimes_.reset();
    uvs_.reset();
    positions_.reset();
    vao_.reset();
    initialized_       = false;
    initialize_failed_ = false;
}

void ParticleTrail::clear()
{
    for (Particle& particle: particles_) {
        particle.state = ParticleState::Dead;
        particle.age   = particle.lifetime;
    }
    emitter_object_   = nullptr;
    has_last_center_  = false;
    emitter_velocity_ = Vector3f::Zero();
    emit_accumulator_ = 0.0f;
    bounds_object_    = nullptr;
}

bool ParticleTrail::reload_shaders()
{
    bool         any       = false;
    bool         ok        = true;
    TrailShader* shaders[] = {
        particle_shader_.get(),
        energy_shader_.get(),
        basic_shader_.get(),
    };
    for (TrailShader* shader: shaders) {
        if (shader == nullptr)
            continue;
        any = true;
        if (!shader->reload()) {
            get_logger("Particle Trail")->error("Failed to reload shader, keeping previous");
            ok = false;
        }
    }
    return any && ok;
}

std::size_t ParticleTrail::active_count() const
{
    std::size_t count = 0;
    for (const Particle& particle: particles_) {
        if (particle.state != ParticleState::Dead)
            ++count;
    }
    return count;
}

void ParticleTrail::ensure_capacity(std::size_t capacity)
{
    if (capacity == capacity_)
        return;
    particles_.resize(capacity);
    capacity_ = capacity;
}

bool ParticleTrail::spawn_particle(
    const Vector3f& position, const Vector3f& velocity, float lifetime
)
{
    for (Particle& particle: particles_) {
        if (particle.state != ParticleState::Dead)
            continue;
        particle.position = position;
        particle.velocity = velocity;
        particle.age      = 0.0f;
        particle.lifetime = lifetime;
        particle.state    = ParticleState::Alive;
        return true;
    }
    return false;
}

void ParticleTrail::initialize()
{
    initialized_       = true;
    initialize_failed_ = false;

    const auto logger = get_logger("Particle Trail");

    // C owns trail_particle.frag; if it is not present yet, fall back to the
    // energy flow shader and finally to the plain UV debug shader.
    if (std::filesystem::exists("resources/shaders/trail_particle.frag")) {
        particle_shader_ = std::make_unique<TrailShader>(
            "resources/shaders/trail_common.vert", "resources/shaders/trail_particle.frag"
        );
        if (!particle_shader_->load()) {
            logger->error("Failed to load particle shader, falling back to energy shader");
            particle_shader_.reset();
        }
    }

    energy_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_energy.frag"
    );
    if (!energy_shader_->load()) {
        logger->error("Failed to load energy shader, falling back to basic shader");
        energy_shader_.reset();
    }

    basic_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_basic.frag"
    );
    if (!basic_shader_->load()) {
        logger->error("Failed to load basic trail shader");
        basic_shader_.reset();
    }

    if (!particle_shader_ && !energy_shader_ && !basic_shader_) {
        logger->error("No usable particle trail shader");
        initialize_failed_ = true;
        return;
    }

    if (std::filesystem::exists("resources/textures/particle_glow.png")) {
        glow_texture_ = std::make_unique<TrailTexture>();
        if (!glow_texture_->load("resources/textures/particle_glow.png", false)) {
            logger->error("Failed to load particle glow texture");
            glow_texture_.reset();
        }
    }

    start_time_ = std::chrono::steady_clock::now();

    vao_ = std::make_unique<GL::VertexArrayObject>();
    vao_->bind();

    positions_ = std::make_unique<GL::ArrayBuffer<float, 3>>(GL_DYNAMIC_DRAW, position_location);
    uvs_       = std::make_unique<GL::ArrayBuffer<float, 2>>(GL_DYNAMIC_DRAW, uv_location);
    lifetimes_ = std::make_unique<GL::ArrayBuffer<float, 1>>(GL_DYNAMIC_DRAW, life_location);
    indices_   = std::make_unique<GL::ElementArrayBuffer<3>>(GL_DYNAMIC_DRAW);

    // Seed all buffers with one dummy quad so attribute pointers are valid
    // even before the first particle is spawned.
    for (int i = 0; i < 4; ++i) {
        positions_->append(0.0f, 0.0f, 0.0f);
        lifetimes_->append(0.0f);
    }
    uvs_->append(0.0f, 0.0f);
    uvs_->append(1.0f, 0.0f);
    uvs_->append(1.0f, 1.0f);
    uvs_->append(0.0f, 1.0f);
    indices_->append(0u, 1u, 2u);
    indices_->append(0u, 2u, 3u);
    positions_->to_gpu();
    uvs_->to_gpu();
    lifetimes_->to_gpu();
    indices_->to_gpu();
    vao_->release();

    logger->info("Particle trail initialized");
}

void ParticleTrail::update(const Scene& scene, float dt)
{
    const TrailConfig& config = trail_config();

    dt = std::clamp(dt, 0.0f, 0.1f) * std::max(0.0f, config.time_scale);
    if (dt <= 0.0f)
        return;

    const std::size_t wanted = static_cast<std::size_t>(std::max(0, config.max_particles));
    ensure_capacity(wanted);

    const Object* selected = scene.selected_object;
    if (selected != emitter_object_) {
        emitter_object_   = selected;
        has_last_center_  = false;
        emitter_velocity_ = Vector3f::Zero();
        emit_accumulator_ = 0.0f;
    }

    Vector3f emitter_center = Vector3f::Zero();
    if (selected != nullptr) {
        if (selected != bounds_object_) {
            bounds_object_        = selected;
            local_bbox_center_    = Vector3f::Zero();
            local_half_extent_    = Vector3f::Zero();
            const auto& positions = selected->mesh.positions;
            if (!positions.empty()) {
                Vector3f min = positions.front();
                Vector3f max = positions.front();
                for (const Vector3f& p: positions) {
                    min = min.cwiseMin(p);
                    max = max.cwiseMax(p);
                }
                local_bbox_center_ = 0.5f * (min + max);
                local_half_extent_ = 0.5f * (max - min);
            }
        }
        const Matrix4f model         = selected->model();
        const Vector3f visual_center = (model * local_bbox_center_.homogeneous()).head<3>();
        emitter_center               = visual_center;
        const Eigen::Matrix3f linear = model.block<3, 3>(0, 0);

        if (has_last_center_) {
            const Vector3f delta    = emitter_center - last_center_;
            const float    distance = delta.norm();

            if (distance > teleport_distance) {
                // The object was teleported (motion loop / scene reset): do not
                // fill the whole jump with particles.
                emitter_velocity_ = Vector3f::Zero();
                emit_accumulator_ = 0.0f;
            } else if (distance > 1e-4f) {
                emitter_velocity_         = delta / dt;
                const Vector3f motion_dir = delta.normalized();
                // Distance from the visual center to the trailing surface of
                // the object along the motion direction. Using the real mesh
                // vertices keeps the trail attached to the object silhouette;
                // very large meshes fall back to the bounding box support.
                float       trailing_extent = 0.0f;
                const auto& positions       = selected->mesh.positions;
                if (!positions.empty() && positions.size() <= 20'000) {
                    const Vector3f local_dir = linear.transpose() * motion_dir;
                    float          min_proj  = 0.0f;
                    for (const Vector3f& p: positions) {
                        const float proj = local_dir.dot(p - local_bbox_center_);
                        if (proj < min_proj)
                            min_proj = proj;
                    }
                    trailing_extent = -min_proj;
                } else if (!positions.empty()) {
                    trailing_extent =
                        std::fabs(motion_dir.dot(linear.col(0) * local_half_extent_.x()))
                        + std::fabs(motion_dir.dot(linear.col(1) * local_half_extent_.y()))
                        + std::fabs(motion_dir.dot(linear.col(2) * local_half_extent_.z()));
                }
                const float trailing_offset = trailing_extent + config.particle_size * 0.5f;

                const bool emitting =
                    config.enabled
                    && (config.mode == TrailMode::Particle || config.mode == TrailMode::Both)
                    && config.emission_rate > 0.0f && capacity_ > 0;
                if (emitting) {
                    emit_accumulator_ += config.emission_rate * dt;
                    int bursts = static_cast<int>(emit_accumulator_);
                    if (bursts > max_bursts_per_frame)
                        bursts = max_bursts_per_frame;
                    if (bursts > 0)
                        emit_accumulator_ -= static_cast<float>(bursts);

                    const float    lifetime = std::max(config.particle_lifetime, 0.01f);
                    const Vector3f base_dir = emitter_velocity_.squaredNorm() > 1e-6f
                                                ? -emitter_velocity_.normalized()
                                                : Vector3f(0.0f, 1.0f, 0.0f);
                    const float half_angle = radians(std::clamp(config.spread_angle, 0.0f, 180.0f));
                    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

                    for (int b = 0; b < bursts; ++b) {
                        const float fraction =
                            (static_cast<float>(b) + 0.5f) / static_cast<float>(bursts);
                        const Vector3f spawn_position =
                            last_center_ + delta * fraction - motion_dir * trailing_offset;
                        Vector3f spawn_velocity = emitter_velocity_ * emitter_velocity_inherit;
                        if (config.initial_speed > 0.0f) {
                            const Vector3f direction =
                                random_cone_direction(rng_, base_dir, half_angle);
                            const float speed = config.initial_speed * (0.5f + 0.5f * unit(rng_));
                            spawn_velocity += direction * speed;
                        }
                        if (!spawn_particle(spawn_position, spawn_velocity, lifetime))
                            break;
                    }
                }
            }
        }

        last_center_     = emitter_center;
        has_last_center_ = true;
    } else {
        has_last_center_  = false;
        emitter_velocity_ = Vector3f::Zero();
        emit_accumulator_ = 0.0f;
    }

    // ---- simulate existing particles (Alive -> Fading -> Dead) ----
    const float    gravity    = config.motion == TrailMotionPreset::Gravity ? config.gravity : 0.0f;
    const Vector3f wind_accel = config.wind * config.wind_strength;
    const float    vortex_radius = std::max(config.vortex_radius, 0.05f);
    const Vector3f vortex_center = selected != nullptr ? emitter_center : last_center_;

    for (Particle& particle: particles_) {
        if (particle.state == ParticleState::Dead)
            continue;

        particle.age += dt;
        if (particle.age >= particle.lifetime) {
            particle.state = ParticleState::Dead;
            continue;
        }
        particle.state = particle.age >= particle.lifetime * fade_start_ratio
                           ? ParticleState::Fading
                           : ParticleState::Alive;

        Vector3f acceleration(0.0f, -gravity, 0.0f);
        acceleration += wind_accel;

        if (config.vortex_strength != 0.0f) {
            Vector3f relative  = particle.position - vortex_center;
            relative.y()       = 0.0f;
            const float radius = relative.norm();
            if (radius > 1e-4f && radius < vortex_radius) {
                Vector3f    tangent(-relative.z(), 0.0f, relative.x());
                const float falloff = 1.0f - radius / vortex_radius;
                acceleration += tangent.normalized() * (config.vortex_strength * falloff);
            }
        }

        particle.velocity += acceleration * dt;
        if (config.drag > 0.0f)
            particle.velocity *= std::exp(-config.drag * dt);
        particle.position += particle.velocity * dt;
    }
}

void ParticleTrail::render(const Camera& camera)
{
    const TrailConfig& config = trail_config();
    if (!config.enabled)
        return;
    if (config.mode != TrailMode::Particle && config.mode != TrailMode::Both)
        return;

    std::size_t live_count = 0;
    for (const Particle& particle: particles_) {
        if (particle.state != ParticleState::Dead)
            ++live_count;
    }
    if (live_count == 0)
        return;

    GLStateGuard state_guard;

    if (!initialized_)
        initialize();
    if (initialize_failed_)
        return;

    Camera         cam             = camera;
    const Matrix4f view            = cam.view();
    const Matrix4f view_projection = cam.projection() * view;
    const Matrix4f inv_view        = view.inverse();
    const Vector3f right           = inv_view.block<3, 1>(0, 0).normalized();
    const Vector3f up              = inv_view.block<3, 1>(0, 1).normalized();

    // Rebuild the dynamic vertex / index buffers from the live particles.
    vao_->bind();
    positions_->data.clear();
    uvs_->data.clear();
    lifetimes_->data.clear();
    indices_->data.clear();

    unsigned int vertex_base = 0;
    for (const Particle& particle: particles_) {
        if (particle.state == ParticleState::Dead)
            continue;

        const float life_ratio =
            std::clamp(1.0f - particle.age / std::max(particle.lifetime, 1e-4f), 0.0f, 1.0f);
        const float size = config.particle_size
                         * (config.particle_size_end_scale
                            + (1.0f - config.particle_size_end_scale) * life_ratio);
        if (size <= 0.0f)
            continue;

        const Vector3f& center = particle.position;
        const Vector3f  p0     = center - right * size - up * size;
        const Vector3f  p1     = center + right * size - up * size;
        const Vector3f  p2     = center + right * size + up * size;
        const Vector3f  p3     = center - right * size + up * size;

        positions_->append(p0.x(), p0.y(), p0.z());
        positions_->append(p1.x(), p1.y(), p1.z());
        positions_->append(p2.x(), p2.y(), p2.z());
        positions_->append(p3.x(), p3.y(), p3.z());

        uvs_->append(0.0f, 0.0f);
        uvs_->append(1.0f, 0.0f);
        uvs_->append(1.0f, 1.0f);
        uvs_->append(0.0f, 1.0f);

        lifetimes_->append(life_ratio);
        lifetimes_->append(life_ratio);
        lifetimes_->append(life_ratio);
        lifetimes_->append(life_ratio);

        indices_->append(vertex_base + 0u, vertex_base + 1u, vertex_base + 2u);
        indices_->append(vertex_base + 0u, vertex_base + 2u, vertex_base + 3u);
        vertex_base += 4u;
    }

    if (indices_->data.empty()) {
        vao_->release();
        return;
    }

    positions_->to_gpu();
    uvs_->to_gpu();
    lifetimes_->to_gpu();
    indices_->bind();
    indices_->to_gpu();

    glEnable(GL_BLEND);
    if (config.blend == TrailBlendMode::Additive)
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    else
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    if (config.wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    const float elapsed = std::fmod(
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start_time_).count(),
        1000.0f
    );
    const Matrix4f model = Matrix4f::Identity();

    TrailShader* shader              = basic_shader_.get();
    bool         use_particle_shader = false;
    if (particle_shader_ && glow_texture_) {
        shader              = particle_shader_.get();
        use_particle_shader = true;
    } else if (energy_shader_) {
        shader = energy_shader_.get();
    }

    if (shader == nullptr) {
        vao_->release();
        return;
    }

    shader->use();
    shader->set_uniform("model", model);
    shader->set_uniform("view_projection", view_projection);
    shader->set_uniform("uTime", elapsed);

    if (use_particle_shader) {
        glow_texture_->bind(1);
        shader->set_uniform("uGlowTex", 1);
        shader->set_uniform("uColorStart", config.color_head);
        shader->set_uniform("uColorEnd", config.color_tail);
        shader->set_uniform("uLifePower", config.life_power);
        shader->set_uniform("uGlobalAlpha", config.global_alpha * config.glow_intensity);
    } else if (shader == energy_shader_.get()) {
        shader->set_uniform("uColorHead", config.color_head);
        shader->set_uniform("uColorTail", config.color_tail);
        shader->set_uniform("uSpeed", config.flow_speed);
        shader->set_uniform("uCorePower", config.core_power);
        shader->set_uniform("uEdgeSoftness", config.edge_softness);
        shader->set_uniform("uGlobalAlpha", config.global_alpha * config.glow_intensity);
    }

    indices_->bind();
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT, (void*)0
    );
    vao_->release();
}
