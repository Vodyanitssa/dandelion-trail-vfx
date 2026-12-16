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
    Eigen::Vector3f position    = Eigen::Vector3f::Zero();
    Eigen::Vector3f velocity    = Eigen::Vector3f::Zero();
    float           age         = 0.0f;
    float           lifetime    = 1.0f;
    ParticleState   state       = ParticleState::Dead;
};

// Particle trail emitter + fixed-capacity object pool + billboard renderer.
// The emitter follows Scene::selected_object; particles keep their own state
// so the trail remains visible after the object has moved on.
class ParticleTrail
{
public:

    ParticleTrail() = default;
    ~ParticleTrail();

    ParticleTrail(const ParticleTrail&)            = delete;
    ParticleTrail& operator=(const ParticleTrail&) = delete;
    ParticleTrail(ParticleTrail&&)                 = delete;
    ParticleTrail& operator=(ParticleTrail&&)      = delete;

    // Advance emission and particle simulation. Call once per frame.
    void update(const Scene& scene, float dt);
    // Draw the live particles as camera-facing quads.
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
    void ensure_capacity(std::size_t capacity);
    bool spawn_particle(
        const Eigen::Vector3f& position, const Eigen::Vector3f& velocity,
        float lifetime
    );

    bool initialized_       = false;
    bool initialize_failed_ = false;

    std::chrono::steady_clock::time_point start_time_;

    std::vector<Particle> particles_;
    std::size_t           capacity_ = 0;

    const Object*   emitter_object_  = nullptr;
    bool            has_last_center_ = false;
    Eigen::Vector3f last_center_     = Eigen::Vector3f::Zero();
    Eigen::Vector3f emitter_velocity_= Eigen::Vector3f::Zero();
    float           emit_accumulator_= 0.0f;

    // Local-space bounds of the selected object, used to emit particles at
    // the trailing side instead of inside the opaque mesh.
    const Object*   bounds_object_    = nullptr;
    Eigen::Vector3f local_bbox_center_ = Eigen::Vector3f::Zero();
    Eigen::Vector3f local_half_extent_ = Eigen::Vector3f::Zero();

    std::mt19937 rng_{0x5eed1234u};

    std::unique_ptr<GL::VertexArrayObject>      vao_;
    std::unique_ptr<GL::ArrayBuffer<float, 3>>  positions_;
    std::unique_ptr<GL::ArrayBuffer<float, 2>>  uvs_;
    std::unique_ptr<GL::ArrayBuffer<float, 1>>  lifetimes_;
    std::unique_ptr<GL::ElementArrayBuffer<3>>  indices_;
    std::unique_ptr<TrailShader>                particle_shader_;
    std::unique_ptr<TrailShader>                energy_shader_;
    std::unique_ptr<TrailShader>                basic_shader_;
    std::unique_ptr<TrailTexture>               glow_texture_;
};

// Process-wide particle trail instance, created lazily on first use.
inline ParticleTrail& particle_trail()
{
    static ParticleTrail trail;
    return trail;
}
