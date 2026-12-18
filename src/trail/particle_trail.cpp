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

// Smoke rises slightly against gravity (buoyancy) while drag slows it down.
constexpr float smoke_buoyancy = 0.4f;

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

// Uniformly distributed direction on the unit sphere.
Vector3f random_sphere_direction(std::mt19937& rng)
{
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const float cos_theta = 1.0f - 2.0f * unit(rng);
    const float sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
    const float phi       = unit(rng) * 2.0f * pi<float>();
    return Vector3f(sin_theta * std::cos(phi), cos_theta, sin_theta * std::sin(phi));
}
} // namespace

ParticleTrail::~ParticleTrail()
{
    release();
}

void ParticleTrail::release()
{
    spark_shader_.reset();
    smoke_shader_.reset();
    moon_shader_.reset();
    particle_shader_.reset();
    energy_shader_.reset();
    basic_shader_.reset();
    glow_texture_.reset();
    indices_.reset();
    lifetimes_.reset();
    uvs_.reset();
    positions_.reset();
    vao_.reset();
    particles_.clear();
    smoke_particles_.clear();
    moons_.clear();
    capacity_       = 0;
    smoke_capacity_ = 0;
    moon_capacity_  = 0;
    emitter_object_         = nullptr;
    emit_accumulator_       = 0.0f;
    smoke_emit_accumulator_ = 0.0f;
    moon_emit_accumulator_  = 0.0f;
    moon_distance_acc_      = 0.0f;
    burst_cooldown_         = 0.0f;
    initialized_            = false;
    initialize_failed_ = false;
}

void ParticleTrail::clear()
{
    for (Particle& particle: particles_) {
        particle.state = ParticleState::Dead;
        particle.age   = particle.lifetime;
    }
    for (Particle& particle: smoke_particles_) {
        particle.state = ParticleState::Dead;
        particle.age   = particle.lifetime;
    }
    for (Particle& particle: moons_) {
        particle.state = ParticleState::Dead;
        particle.age   = particle.lifetime;
    }
    emitter_object_         = nullptr;
    has_last_center_        = false;
    emitter_velocity_       = Vector3f::Zero();
    emit_accumulator_       = 0.0f;
    smoke_emit_accumulator_ = 0.0f;
    moon_emit_accumulator_  = 0.0f;
    moon_distance_acc_      = 0.0f;
    burst_cooldown_         = 0.0f;
    bounds_object_          = nullptr;
}

bool ParticleTrail::reload_shaders()
{
    bool         any       = false;
    bool         ok        = true;
    TrailShader* shaders[] = {
        spark_shader_.get(), smoke_shader_.get(), moon_shader_.get(), particle_shader_.get(),
        energy_shader_.get(), basic_shader_.get(),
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
    for (const Particle& particle: smoke_particles_) {
        if (particle.state != ParticleState::Dead)
            ++count;
    }
    for (const Particle& particle: moons_) {
        if (particle.state != ParticleState::Dead)
            ++count;
    }
    return count;
}

void ParticleTrail::ensure_spark_capacity(std::size_t capacity)
{
    if (capacity == capacity_)
        return;
    particles_.resize(capacity);
    capacity_ = capacity;
}

void ParticleTrail::ensure_smoke_capacity(std::size_t capacity)
{
    if (capacity == smoke_capacity_)
        return;
    smoke_particles_.resize(capacity);
    smoke_capacity_ = capacity;
}

void ParticleTrail::ensure_moon_capacity(std::size_t capacity)
{
    if (capacity == moon_capacity_)
        return;
    moons_.resize(capacity);
    moon_capacity_ = capacity;
}

bool ParticleTrail::spawn_spark(
    const Vector3f& position, const Vector3f& velocity, float lifetime
)
{
    for (Particle& particle: particles_) {
        if (particle.state != ParticleState::Dead)
            continue;
        particle.position   = position;
        particle.velocity   = velocity;
        particle.age        = 0.0f;
        particle.lifetime   = lifetime;
        particle.rotation   = 0.0f;
        particle.spin       = 0.0f;
        particle.size_scale = 1.0f;
        particle.seed       = 0.0f;
        particle.state      = ParticleState::Alive;
        return true;
    }
    return false;
}

bool ParticleTrail::spawn_smoke(
    const Vector3f& position, const Vector3f& velocity, float lifetime, float spin
)
{
    for (Particle& particle: smoke_particles_) {
        if (particle.state != ParticleState::Dead)
            continue;
        particle.position   = position;
        particle.velocity   = velocity;
        particle.age        = 0.0f;
        particle.lifetime   = lifetime;
        particle.rotation   = 0.0f;
        particle.spin       = spin;
        particle.size_scale = 1.0f;
        particle.seed       = 0.0f;
        particle.state      = ParticleState::Alive;
        return true;
    }
    return false;
}

bool ParticleTrail::spawn_moon(
    const Vector3f& position, const Vector3f& velocity, float lifetime, float rotation, float spin,
    float size_scale, float seed
)
{
    for (Particle& particle: moons_) {
        if (particle.state != ParticleState::Dead)
            continue;
        particle.position   = position;
        particle.velocity   = velocity;
        particle.age        = 0.0f;
        particle.lifetime   = lifetime;
        particle.rotation   = rotation;
        particle.spin       = spin;
        particle.size_scale = size_scale;
        particle.seed       = seed;
        particle.state      = ParticleState::Alive;
        return true;
    }
    return false;
}

void ParticleTrail::initialize()
{
    initialized_       = true;
    initialize_failed_ = false;

    const auto logger = get_logger("Particle Trail");

    // Dedicated layered shaders. Both fall back to the legacy particle shader
    // (glow texture) or the energy/basic shaders if a file is missing.
    smoke_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_smoke.frag"
    );
    if (!smoke_shader_->load()) {
        logger->error("Failed to load smoke shader, falling back");
        smoke_shader_.reset();
    }

    spark_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_spark.frag"
    );
    if (!spark_shader_->load()) {
        logger->error("Failed to load spark shader, falling back");
        spark_shader_.reset();
    }

    moon_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_moon.frag"
    );
    if (!moon_shader_->load()) {
        logger->error("Failed to load moon shader, falling back");
        moon_shader_.reset();
    }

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

    if (!smoke_shader_ && !spark_shader_ && !moon_shader_ && !particle_shader_ && !energy_shader_
        && !basic_shader_) {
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

    logger->info("Particle trail initialized (smoke + sparks + moons)");
}

void ParticleTrail::update(const Scene& scene, float dt)
{
    const TrailConfig& config = trail_config();

    dt = std::clamp(dt, 0.0f, 0.1f) * std::max(0.0f, config.time_scale);
    if (dt <= 0.0f)
        return;

    burst_cooldown_ = std::max(0.0f, burst_cooldown_ - dt);

    // Spark pool is bounded by max_particles; smoke and moons each use half
    // the budget so secondary layers do not starve the primary sparks.
    const std::size_t spark_wanted = static_cast<std::size_t>(std::max(0, config.max_particles));
    const std::size_t smoke_wanted = static_cast<std::size_t>(std::max(0, config.max_particles / 2));
    const std::size_t moon_wanted  = static_cast<std::size_t>(std::max(0, config.max_particles / 2));
    ensure_spark_capacity(spark_wanted);
    ensure_smoke_capacity(smoke_wanted);
    ensure_moon_capacity(moon_wanted);

    const Object* selected = scene.selected_object;
    if (selected != emitter_object_) {
        emitter_object_         = selected;
        has_last_center_        = false;
        emitter_velocity_       = Vector3f::Zero();
        emit_accumulator_       = 0.0f;
        smoke_emit_accumulator_ = 0.0f;
        moon_emit_accumulator_  = 0.0f;
        moon_distance_acc_      = 0.0f;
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
                emitter_velocity_       = Vector3f::Zero();
                emit_accumulator_       = 0.0f;
                smoke_emit_accumulator_ = 0.0f;
                moon_emit_accumulator_  = 0.0f;
                moon_distance_acc_      = 0.0f;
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

                const bool trail_mode_on =
                    config.enabled
                    && (config.mode == TrailMode::Particle || config.mode == TrailMode::Both);
                const bool emitting_sparks =
                    trail_mode_on && config.sparks_enabled && config.emission_rate > 0.0f
                    && capacity_ > 0;
                const bool emitting_smoke =
                    trail_mode_on && config.smoke_enabled && config.smoke_emission_rate > 0.0f
                    && smoke_capacity_ > 0;
                const bool emitting_moons =
                    trail_mode_on && config.moon_enabled && moon_capacity_ > 0
                    && ((config.moon_phase_anim && config.moon_spacing > 1e-4f)
                        || (!config.moon_phase_anim && config.moon_emission_rate > 0.0f));

                std::uniform_real_distribution<float> unit(0.0f, 1.0f);

                // Orthonormal basis perpendicular to the motion direction, used
                // to scatter spawn points across the trail cross-section so the
                // trail fills a volume instead of collapsing onto a thin line.
                const Vector3f offset_helper =
                    std::fabs(motion_dir.y()) < 0.99f ? Vector3f(0.0f, 1.0f, 0.0f)
                                                      : Vector3f(1.0f, 0.0f, 0.0f);
                const Vector3f offset_axis_a = motion_dir.cross(offset_helper).normalized();
                const Vector3f offset_axis_b = motion_dir.cross(offset_axis_a).normalized();

                if (emitting_sparks) {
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

                    for (int b = 0; b < bursts; ++b) {
                        const float fraction =
                            (static_cast<float>(b) + 0.5f) / static_cast<float>(bursts);
                        const float    offset_angle  = unit(rng_) * 2.0f * pi<float>();
                        const float    offset_radius = config.spawn_radius * std::sqrt(unit(rng_));
                        const Vector3f spawn_offset =
                            (offset_axis_a * std::cos(offset_angle)
                             + offset_axis_b * std::sin(offset_angle))
                            * offset_radius;
                        const Vector3f spawn_position = last_center_ + delta * fraction
                                                      - motion_dir * trailing_offset + spawn_offset;
                        Vector3f spawn_velocity = emitter_velocity_ * emitter_velocity_inherit;
                        if (config.initial_speed > 0.0f) {
                            const Vector3f direction =
                                random_cone_direction(rng_, base_dir, half_angle);
                            const float speed = config.initial_speed * (0.5f + 0.5f * unit(rng_));
                            spawn_velocity += direction * speed;
                        }
                        if (!spawn_spark(spawn_position, spawn_velocity, lifetime))
                            break;
                    }
                }

                if (emitting_smoke) {
                    smoke_emit_accumulator_ += config.smoke_emission_rate * dt;
                    int bursts = static_cast<int>(smoke_emit_accumulator_);
                    if (bursts > max_bursts_per_frame)
                        bursts = max_bursts_per_frame;
                    if (bursts > 0)
                        smoke_emit_accumulator_ -= static_cast<float>(bursts);

                    const float lifetime = std::max(config.smoke_lifetime, 0.01f);
                    const float smoke_offset =
                        trailing_offset + config.smoke_size_start * 0.5f;
                    for (int b = 0; b < bursts; ++b) {
                        const float fraction =
                            (static_cast<float>(b) + 0.5f) / static_cast<float>(bursts);
                        const float    offset_angle  = unit(rng_) * 2.0f * pi<float>();
                        const float    offset_radius = config.spawn_radius * std::sqrt(unit(rng_));
                        const Vector3f spawn_offset =
                            (offset_axis_a * std::cos(offset_angle)
                             + offset_axis_b * std::sin(offset_angle))
                            * offset_radius;
                        const Vector3f spawn_position = last_center_ + delta * fraction
                                                      - motion_dir * smoke_offset + spawn_offset;
                        // Rise upward, inherit a little emitter motion and add a
                        // small lateral jitter so puffs spread out.
                        const Vector3f lateral(unit(rng_) - 0.5f, 0.0f, unit(rng_) - 0.5f);
                        const Vector3f spawn_velocity =
                            Vector3f(0.0f, config.smoke_rise, 0.0f)
                            + emitter_velocity_ * emitter_velocity_inherit
                            + lateral * (config.smoke_size_start * 2.0f);
                        const float spin =
                            (unit(rng_) - 0.5f) * 2.0f * config.smoke_spin;
                        if (!spawn_smoke(spawn_position, spawn_velocity, lifetime, spin))
                            break;
                    }
                }

                if (emitting_moons) {
                    const float lifetime = std::max(config.moon_lifetime, 0.01f);
                    if (config.moon_phase_anim && config.moon_spacing > 1e-4f) {
                        // Ordered lunar phase chain: emit one moon every moon_spacing
                        // world units along the dash path with consistent orientation.
                        const float spacing = std::max(config.moon_spacing, 0.05f);
                        moon_distance_acc_ += distance;
                        int bursts = static_cast<int>(moon_distance_acc_ / spacing);
                        if (bursts > max_bursts_per_frame)
                            bursts = max_bursts_per_frame;
                        if (bursts > 0)
                            moon_distance_acc_ -= static_cast<float>(bursts) * spacing;

                        for (int b = 0; b < bursts; ++b) {
                            const float fraction =
                                (static_cast<float>(b) + 0.5f) / static_cast<float>(bursts);
                            const float    offset_angle = unit(rng_) * 2.0f * pi<float>();
                            const float    offset_r = config.moon_spawn_radius * unit(rng_);
                            const Vector3f spawn_offset =
                                (offset_axis_a * std::cos(offset_angle)
                                 + offset_axis_b * std::sin(offset_angle))
                                * offset_r;
                            const Vector3f spawn_position = last_center_ + delta * fraction
                                                          - motion_dir * trailing_offset
                                                          + spawn_offset;
                            const Vector3f drift_dir = random_sphere_direction(rng_);
                            const Vector3f spawn_velocity =
                                emitter_velocity_ * 0.03f
                                + drift_dir * (config.moon_initial_speed * unit(rng_))
                                + Vector3f(
                                    0.0f, config.moon_rise * (0.5f + 0.5f * unit(rng_)), 0.0f
                                );
                            const float rotation   = (unit(rng_) - 0.5f) * 0.14f;
                            const float spin       = (unit(rng_) - 0.5f) * 2.0f * config.moon_spin;
                            const float size_scale = 0.92f + 0.16f * unit(rng_);
                            if (!spawn_moon(
                                    spawn_position, spawn_velocity, lifetime, rotation, spin,
                                    size_scale, unit(rng_)
                                ))
                                break;
                        }
                    } else {
                        moon_emit_accumulator_ += config.moon_emission_rate * dt;
                        int bursts = static_cast<int>(moon_emit_accumulator_);
                        if (bursts > max_bursts_per_frame)
                            bursts = max_bursts_per_frame;
                        if (bursts > 0)
                            moon_emit_accumulator_ -= static_cast<float>(bursts);

                        for (int b = 0; b < bursts; ++b) {
                            const float fraction =
                                (static_cast<float>(b) + 0.5f) / static_cast<float>(bursts);
                            const float    offset_angle = unit(rng_) * 2.0f * pi<float>();
                            const float    offset_radius =
                                config.moon_spawn_radius * std::sqrt(unit(rng_));
                            const Vector3f spawn_offset =
                                (offset_axis_a * std::cos(offset_angle)
                                 + offset_axis_b * std::sin(offset_angle))
                                * offset_radius;
                            const Vector3f spawn_position = last_center_ + delta * fraction
                                                          - motion_dir * trailing_offset
                                                          + spawn_offset;
                            const Vector3f direction = random_sphere_direction(rng_);
                            const float    speed =
                                config.moon_initial_speed * (0.4f + 0.8f * unit(rng_));
                            const Vector3f spawn_velocity =
                                emitter_velocity_ * emitter_velocity_inherit + direction * speed
                                + Vector3f(0.0f, config.moon_rise * (0.5f + unit(rng_)), 0.0f);
                            const float seed       = unit(rng_);
                            const float rotation   = seed * 6.2831853f;
                            const float spin       = (unit(rng_) - 0.5f) * 2.0f * config.moon_spin;
                            const float size_scale = 0.7f + 0.6f * unit(rng_);
                            if (!spawn_moon(
                                    spawn_position, spawn_velocity, lifetime, rotation, spin,
                                    size_scale, seed
                                ))
                                break;
                        }
                    }
                }

                // One-shot dash initiation burst: a clean luminous full-moon flash
                // at the dash origin plus a narrow rearward fan of high-speed streaks.
                if (trail_mode_on && config.burst_enabled && burst_cooldown_ <= 0.0f
                    && emitter_velocity_.norm() > config.burst_threshold) {
                    burst_cooldown_ = std::max(config.burst_cooldown, 0.05f);
                    const Vector3f burst_center =
                        emitter_center - motion_dir * trailing_offset * 0.35f;
                    const float burst_life = std::max(config.burst_lifetime, 0.05f);
                    if (config.moon_enabled && moon_capacity_ > 0) {
                        spawn_moon(
                            burst_center,
                            Vector3f(0.0f, config.moon_rise * 0.3f, 0.0f),
                            burst_life * 1.15f, 0.0f, 0.0f, config.burst_size_mult, unit(rng_)
                        );
                    }
                    if (config.sparks_enabled && capacity_ > 0) {
                        const int   burst_count = std::clamp(config.burst_count, 1, 64);
                        const float cone_rad    = radians(18.0f);
                        for (int b = 0; b < burst_count; ++b) {
                            const Vector3f dir =
                                random_cone_direction(rng_, -motion_dir, cone_rad);
                            const float spd =
                                config.burst_speed * (0.65f + 0.70f * unit(rng_));
                            const float offset_angle = unit(rng_) * 2.0f * pi<float>();
                            const float offset_r     = config.spawn_radius * unit(rng_);
                            const Vector3f lateral =
                                (offset_axis_a * std::cos(offset_angle)
                                 + offset_axis_b * std::sin(offset_angle))
                                * offset_r;
                            spawn_spark(
                                burst_center + lateral,
                                dir * spd,
                                burst_life * (0.65f + 0.50f * unit(rng_))
                            );
                        }
                    }
                }
            }
        }

        last_center_     = emitter_center;
        has_last_center_ = true;
    } else {
        has_last_center_        = false;
        emitter_velocity_       = Vector3f::Zero();
        emit_accumulator_       = 0.0f;
        smoke_emit_accumulator_ = 0.0f;
        moon_emit_accumulator_  = 0.0f;
        moon_distance_acc_      = 0.0f;
    }

    // ---- simulate spark layer (Alive -> Fading -> Dead) ----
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

    // ---- simulate smoke layer: buoyancy + drag + slow rotation ----
    const float smoke_drag = std::max(config.smoke_drag, 0.0f);
    for (Particle& particle: smoke_particles_) {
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

        particle.velocity.y() += smoke_buoyancy * dt;
        if (smoke_drag > 0.0f)
            particle.velocity *= std::exp(-smoke_drag * dt);
        particle.position += particle.velocity * dt;
        particle.rotation += particle.spin * dt;
    }

    // ---- simulate moon layer: slow drag + spin, no gravity unless configured ----
    const float moon_drag = std::max(config.moon_drag, 0.0f);
    for (Particle& particle: moons_) {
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

        if (config.motion == TrailMotionPreset::Gravity)
            particle.velocity.y() -= config.gravity * dt * 0.35f;
        if (moon_drag > 0.0f)
            particle.velocity *= std::exp(-moon_drag * dt);
        particle.position += particle.velocity * dt;
        particle.rotation += particle.spin * dt;
    }
}

void ParticleTrail::render_smoke(const Camera& camera)
{
    const TrailConfig& config = trail_config();
    if (!config.enabled || !config.smoke_enabled)
        return;
    if (config.mode != TrailMode::Particle && config.mode != TrailMode::Both)
        return;

    std::size_t live_count = 0;
    for (const Particle& particle: smoke_particles_) {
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

    const bool   textured = glow_texture_ != nullptr;
    TrailShader* shader   = nullptr;
    bool         use_smoke_shader = false;
    if (textured && smoke_shader_) {
        shader           = smoke_shader_.get();
        use_smoke_shader = true;
    } else if (textured && particle_shader_) {
        shader = particle_shader_.get();
    }
    if (shader == nullptr)
        return;

    Camera         cam             = camera;
    const Matrix4f view            = cam.view();
    const Matrix4f view_projection = cam.projection() * view;
    const Matrix4f inv_view        = view.inverse();
    const Vector3f right           = inv_view.block<3, 1>(0, 0).normalized();
    const Vector3f up              = inv_view.block<3, 1>(0, 1).normalized();

    vao_->bind();
    positions_->data.clear();
    uvs_->data.clear();
    lifetimes_->data.clear();
    indices_->data.clear();

    unsigned int vertex_base = 0;
    for (const Particle& particle: smoke_particles_) {
        if (particle.state == ParticleState::Dead)
            continue;

        const float life_ratio =
            std::clamp(1.0f - particle.age / std::max(particle.lifetime, 1e-4f), 0.0f, 1.0f);
        const float age = 1.0f - life_ratio;
        // Smoke grows as it ages: from smoke_size_start to smoke_size_end.
        const float size = config.smoke_size_start
                         + (config.smoke_size_end - config.smoke_size_start) * age;
        if (size <= 0.0f)
            continue;

        // Rotate the billboard around the view axis to fake a rolling puff.
        const float  c = std::cos(particle.rotation);
        const float  s = std::sin(particle.rotation);
        const Vector3f axis_r = right * c - up * s;
        const Vector3f axis_u = right * s + up * c;

        const Vector3f& center = particle.position;
        const Vector3f  p0     = center - axis_r * size - axis_u * size;
        const Vector3f  p1     = center + axis_r * size - axis_u * size;
        const Vector3f  p2     = center + axis_r * size + axis_u * size;
        const Vector3f  p3     = center - axis_r * size + axis_u * size;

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

    // Smoke must use regular alpha blending so it keeps a sense of volume and
    // occludes the background instead of glowing.
    glEnable(GL_BLEND);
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

    shader->use();
    shader->set_uniform("model", model);
    shader->set_uniform("view_projection", view_projection);
    shader->set_uniform("uTime", elapsed);
    glow_texture_->bind(1);
    if (use_smoke_shader)
        shader->set_uniform("uSmokeTex", 1);
    else
        shader->set_uniform("uGlowTex", 1);
    shader->set_uniform("uColorStart", config.smoke_color_start);
    shader->set_uniform("uColorEnd", config.smoke_color_end);
    shader->set_uniform("uLifePower", config.life_power);
    shader->set_uniform("uGlobalAlpha", config.global_alpha);

    indices_->bind();
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT, (void*)0
    );
    vao_->release();
}

void ParticleTrail::render_sparks(const Camera& camera)
{
    const TrailConfig& config = trail_config();
    if (!config.enabled || !config.sparks_enabled)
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

    const bool   textured = glow_texture_ != nullptr;
    TrailShader* shader   = nullptr;
    bool         use_particle_shader = false;
    if (textured && spark_shader_) {
        shader = spark_shader_.get();
    } else if (textured && particle_shader_) {
        shader              = particle_shader_.get();
        use_particle_shader = true;
    } else if (energy_shader_) {
        shader = energy_shader_.get();
    } else if (basic_shader_) {
        shader = basic_shader_.get();
    }
    if (shader == nullptr)
        return;

    Camera         cam             = camera;
    const Matrix4f view            = cam.view();
    const Matrix4f view_projection = cam.projection() * view;
    const Matrix4f inv_view        = view.inverse();
    const Vector3f right           = inv_view.block<3, 1>(0, 0).normalized();
    const Vector3f up              = inv_view.block<3, 1>(0, 1).normalized();
    const Vector3f forward         = -inv_view.block<3, 1>(0, 2).normalized();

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
        const float base_size = config.particle_size
                              * (config.particle_size_end_scale
                                 + (1.0f - config.particle_size_end_scale) * life_ratio);
        if (base_size <= 0.0f)
            continue;

        // Stretched billboard: project the velocity onto the screen plane and
        // stretch the quad along that direction, keeping the width at base_size.
        const Vector3f vel     = particle.velocity;
        Vector3f       long_axis;
        const Vector3f vel_screen = vel - forward * vel.dot(forward);
        if (vel_screen.squaredNorm() > 1e-8f)
            long_axis = vel_screen.normalized();
        else
            long_axis = right;
        Vector3f short_axis = forward.cross(long_axis);
        if (short_axis.squaredNorm() < 1e-8f)
            short_axis = up;
        else
            short_axis.normalize();

        const float speed    = vel.norm();
        const float half_len = base_size + speed * config.spark_stretch * 0.5f;
        const float half_wid = base_size;

        const Vector3f& center = particle.position;
        const Vector3f  p0     = center - long_axis * half_len - short_axis * half_wid;
        const Vector3f  p1     = center + long_axis * half_len - short_axis * half_wid;
        const Vector3f  p2     = center + long_axis * half_len + short_axis * half_wid;
        const Vector3f  p3     = center - long_axis * half_len + short_axis * half_wid;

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

    // Sparks use additive blending so bright points build up into a glow.
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    if (config.wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    const float elapsed = std::fmod(
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start_time_).count(),
        1000.0f
    );
    const Matrix4f model = Matrix4f::Identity();

    shader->use();
    shader->set_uniform("model", model);
    shader->set_uniform("view_projection", view_projection);
    shader->set_uniform("uTime", elapsed);

    if (shader == energy_shader_.get()) {
        shader->set_uniform("uColorHead", config.spark_color_start);
        shader->set_uniform("uColorTail", config.spark_color_end);
        shader->set_uniform("uSpeed", config.flow_speed);
        shader->set_uniform("uCorePower", config.core_power);
        shader->set_uniform("uEdgeSoftness", config.edge_softness);
        shader->set_uniform("uGlobalAlpha", config.global_alpha * config.glow_intensity);
    } else if (shader == basic_shader_.get()) {
        // No uniforms beyond model / view_projection.
    } else {
        glow_texture_->bind(1);
        if (use_particle_shader)
            shader->set_uniform("uGlowTex", 1);
        else
            shader->set_uniform("uSparkTex", 1);
        shader->set_uniform("uColorStart", config.spark_color_start);
        shader->set_uniform("uColorEnd", config.spark_color_end);
        shader->set_uniform("uLifePower", config.life_power);
        shader->set_uniform("uGlobalAlpha", config.global_alpha * config.glow_intensity);
    }

    indices_->bind();
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT, (void*)0
    );
    vao_->release();
}

void ParticleTrail::render_moons(const Camera& camera)
{
    const TrailConfig& config = trail_config();
    if (!config.enabled || !config.moon_enabled)
        return;
    if (config.mode != TrailMode::Particle && config.mode != TrailMode::Both)
        return;

    std::size_t live_count = 0;
    for (const Particle& particle: moons_) {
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

    TrailShader* shader            = nullptr;
    bool         fallback_particle = false;
    if (moon_shader_) {
        shader = moon_shader_.get();
    } else if (glow_texture_ && particle_shader_) {
        shader            = particle_shader_.get();
        fallback_particle = true;
    }
    if (shader == nullptr)
        return;

    Camera         cam             = camera;
    const Matrix4f view            = cam.view();
    const Matrix4f view_projection = cam.projection() * view;
    const Matrix4f inv_view        = view.inverse();
    const Vector3f right           = inv_view.block<3, 1>(0, 0).normalized();
    const Vector3f up              = inv_view.block<3, 1>(0, 1).normalized();

    vao_->bind();
    positions_->data.clear();
    uvs_->data.clear();
    lifetimes_->data.clear();
    indices_->data.clear();

    unsigned int vertex_base = 0;
    for (const Particle& particle: moons_) {
        if (particle.state == ParticleState::Dead)
            continue;

        const float life_ratio =
            std::clamp(1.0f - particle.age / std::max(particle.lifetime, 1e-4f), 0.0f, 1.0f);
        const float base_size = config.moon_size * particle.size_scale
                              * (config.moon_size_end_scale
                                 + (1.0f - config.moon_size_end_scale) * life_ratio);
        if (base_size <= 0.0f)
            continue;

        // Rotating camera-facing billboard; the moon shader carves the crescent
        // shape procedurally inside the quad UV range.
        const float    c      = std::cos(particle.rotation);
        const float    s      = std::sin(particle.rotation);
        const Vector3f axis_r = right * c - up * s;
        const Vector3f axis_u = right * s + up * c;

        const Vector3f& center = particle.position;
        const Vector3f  p0     = center - axis_r * base_size - axis_u * base_size;
        const Vector3f  p1     = center + axis_r * base_size - axis_u * base_size;
        const Vector3f  p2     = center + axis_r * base_size + axis_u * base_size;
        const Vector3f  p3     = center - axis_r * base_size + axis_u * base_size;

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
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    if (config.wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    const float elapsed = std::fmod(
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start_time_).count(),
        1000.0f
    );
    const Matrix4f model = Matrix4f::Identity();

    shader->use();
    shader->set_uniform("model", model);
    shader->set_uniform("view_projection", view_projection);
    shader->set_uniform("uTime", elapsed);
    shader->set_uniform("uColorStart", config.moon_color_start);
    shader->set_uniform("uColorEnd", config.moon_color_end);
    shader->set_uniform("uLifePower", config.life_power);
    shader->set_uniform("uGlobalAlpha", config.global_alpha * config.glow_intensity);
    shader->set_uniform("uInnerOffset", config.moon_inner_offset);
    shader->set_uniform("uInnerRadius", config.moon_inner_radius);
    shader->set_uniform("uPhaseAnim", config.moon_phase_anim ? 1 : 0);
    if (fallback_particle) {
        glow_texture_->bind(1);
        shader->set_uniform("uGlowTex", 1);
    }

    indices_->bind();
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT, (void*)0
    );
    vao_->release();
}

void ParticleTrail::render(const Camera& camera)
{
    render_smoke(camera);
    render_sparks(camera);
    render_moons(camera);
}
