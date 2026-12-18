#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <random>
#include <vector>

#include <Eigen/Core>

#include "../platform/gl.hpp"
#include "trail_shader.h"
#include "trail_texture.h"

struct Camera;
class Object;
class Scene;

// Life cycle states of one particle in the pool.
// A particle is spawned as Alive, switches to Fading after the fade threshold,
// and is marked Dead (returned to the pool) once its lifetime is over.
enum class ParticleState
{
    Alive,
    Fading,
    Dead
};

struct Particle
{
    Eigen::Vector3f position = Eigen::Vector3f::Zero();
    Eigen::Vector3f velocity = Eigen::Vector3f::Zero();
    float           age      = 0.0f;
    float           lifetime = 1.0f;
    float           rotation = 0.0f; // Current roll angle of the billboard (smoke/moons).
    float           spin     = 0.0f; // Angular velocity in rad/s (smoke/moons).
    float           size_scale = 1.0f; // Per-particle size multiplier (moons/burst).
    float           seed       = 0.0f; // Per-particle random seed (moons).
    ParticleState   state    = ParticleState::Dead;
};

// Particle trail emitter + fixed-capacity object pools + billboard renderer.
// The emitter follows Scene::selected_object; particles keep their own state so
// the trail remains visible after the object has moved on.
//
// The trail is split into two independent layers so each can use the blending
// that matches its look:
//   * smoke  — alpha blended, grows and fades, drifts up and rotates slowly;
//   * sparks — additive, small bright points stretched along their velocity.
// The two layers are drawn by separate entry points (render_smoke /
// render_sparks) so the draw order can interleave the main fire ribbon between
// them: opaque -> smoke -> fire + sparks.
class ParticleTrail
{
public:

    ParticleTrail() = default;
    ~ParticleTrail();

    ParticleTrail(const ParticleTrail&)            = delete;
    ParticleTrail& operator=(const ParticleTrail&) = delete;
    ParticleTrail(ParticleTrail&&)                 = delete;
    ParticleTrail& operator=(ParticleTrail&&)      = delete;

    // Advance emission and particle simulation of both layers. Call once/frame.
    void update(const Scene& scene, float dt);
    // Draw the smoke layer (alpha blending).
    void render_smoke(const Camera& camera);
    // Draw the spark layer (additive blending, stretched along velocity).
    void render_sparks(const Camera& camera);
    // Draw the crescent moon layer (additive blending, rotating billboards).
    void render_moons(const Camera& camera);
    // Draw all layers back to back (smoke, sparks then moons). Convenience wrapper.
    void render(const Camera& camera);
    // Drop all particles and reset the emitter state.
    void clear();
    // Release all OpenGL resources owned by this module.
    void release();
    // Recompile every loaded shader, keeping the old program on failure.
    bool reload_shaders();

    std::size_t active_count() const;

private:

    void initialize();

    void ensure_smoke_capacity(std::size_t capacity);
    void ensure_spark_capacity(std::size_t capacity);
    void ensure_moon_capacity(std::size_t capacity);

    bool spawn_smoke(
        const Eigen::Vector3f& position, const Eigen::Vector3f& velocity, float lifetime,
        float spin
    );
    bool spawn_spark(
        const Eigen::Vector3f& position, const Eigen::Vector3f& velocity, float lifetime
    );
    bool spawn_moon(
        const Eigen::Vector3f& position, const Eigen::Vector3f& velocity, float lifetime,
        float rotation, float spin, float size_scale, float seed
    );

    bool initialized_       = false;
    bool initialize_failed_ = false;

    std::chrono::steady_clock::time_point start_time_;

    std::vector<Particle> particles_;       // Spark layer.
    std::vector<Particle> smoke_particles_; // Smoke layer.
    std::vector<Particle> moons_;           // Crescent moon layer.
    std::size_t           capacity_       = 0; // Spark capacity.
    std::size_t           smoke_capacity_ = 0; // Smoke capacity.
    std::size_t           moon_capacity_  = 0; // Moon capacity.

    const Object*   emitter_object_   = nullptr;
    bool            has_last_center_  = false;
    Eigen::Vector3f last_center_      = Eigen::Vector3f::Zero();
    Eigen::Vector3f emitter_velocity_ = Eigen::Vector3f::Zero();
    float           emit_accumulator_        = 0.0f; // Spark emission accumulator.
    float           smoke_emit_accumulator_  = 0.0f; // Smoke emission accumulator.
    float           moon_emit_accumulator_   = 0.0f; // Time-based moon emission accumulator.
    float           moon_distance_acc_       = 0.0f; // Distance-based moon spacing accumulator.
    float           burst_cooldown_          = 0.0f; // Dash burst cooldown timer.

    // Local-space bounds of the selected object, used to emit particles at
    // the trailing side instead of inside the opaque mesh.
    const Object*   bounds_object_     = nullptr;
    Eigen::Vector3f local_bbox_center_ = Eigen::Vector3f::Zero();
    Eigen::Vector3f local_half_extent_ = Eigen::Vector3f::Zero();

    std::mt19937 rng_{0x5e'ed'12'34u};

    std::unique_ptr<GL::VertexArrayObject>     vao_;
    std::unique_ptr<GL::ArrayBuffer<float, 3>> positions_;
    std::unique_ptr<GL::ArrayBuffer<float, 2>> uvs_;
    std::unique_ptr<GL::ArrayBuffer<float, 1>> lifetimes_;
    std::unique_ptr<GL::ElementArrayBuffer<3>> indices_;
    std::unique_ptr<TrailShader>               particle_shader_; // Fallback for sparks.
    std::unique_ptr<TrailShader>               smoke_shader_;
    std::unique_ptr<TrailShader>               spark_shader_;
    std::unique_ptr<TrailShader>               moon_shader_;
    std::unique_ptr<TrailShader>               energy_shader_;
    std::unique_ptr<TrailShader>               basic_shader_;
    std::unique_ptr<TrailTexture>              glow_texture_;
};

// Process-wide particle trail instance, created lazily on first use.
inline ParticleTrail& particle_trail()
{
    static ParticleTrail trail;
    return trail;
}
