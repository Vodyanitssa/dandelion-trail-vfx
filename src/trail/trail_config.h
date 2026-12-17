#pragma once

#include <Eigen/Core>

// Shared configuration for trail geometry and effect shaders.
// Field names are part of the public interface; avoid renaming once adopted.

enum class TrailMode
{
    Off,
    Ribbon,
    Particle,
    Both
};

enum class TrailShaderPreset
{
    Basic,
    Energy,
    Fire,
    ParticleGlow,
    Blade
};

enum class TrailBlendMode
{
    Alpha,
    Additive
};

enum class TrailMotionPreset
{
    None,
    Gravity, // projectile / parabola with config.gravity
    Vortex,
    Orbit,
    Wind,
    Uniform, // constant-speed straight line (ping-pong along config.wind)
    Swing    // sword-slash arc
};

struct TrailConfig
{
    // Global switches and mode selection.
    bool              enabled    = true;
    TrailMode         mode       = TrailMode::Both;
    TrailShaderPreset shader     = TrailShaderPreset::Energy;
    TrailBlendMode    blend      = TrailBlendMode::Additive;
    float             time_scale = 1.0f;

    // Lifetime and spawn budget.
    float lifetime          = 1.0f;
    float particle_lifetime = 1.0f;
    int   max_segments      = 64;
    int   max_particles     = 512;
    float emission_rate     = 60.0f;

    // Ribbon width and particle size.
    float width_head              = 0.25f;
    float width_tail              = 0.02f;
    float particle_size           = 0.08f;
    float particle_size_end_scale = 0.25f;

    // Head/start color and tail/end color. Shared by ribbon and particles.
    Eigen::Vector3f color_head{0.30f, 0.80f, 1.00f};
    Eigen::Vector3f color_mid{0.55f, 0.95f, 1.00f};
    Eigen::Vector3f color_tail{0.10f, 0.15f, 0.60f};
    Eigen::Vector3f burn_color{1.00f, 0.55f, 0.15f};

    // Flow, texture tiling, noise and dissolve.
    float flow_speed     = 1.0f;
    float uv_tiling      = 1.0f;
    float noise_scale    = 2.0f;
    float noise_strength = 0.15f;
    float dissolve       = 0.0f;

    // Appearance.
    float glow_intensity = 1.0f;
    float global_alpha   = 1.0f;
    float breath_speed   = 1.0f;
    float life_power     = 2.0f;
    float core_power     = 3.0f;
    float edge_softness  = 0.35f;

    // Motion presets and physics parameters for particle trails.
    TrailMotionPreset motion        = TrailMotionPreset::None;
    float             gravity       = 9.8f;
    float             drag          = 0.0f;
    float             initial_speed = 0.0f;
    float             spread_angle  = 30.0f;
    Eigen::Vector3f   wind{1.0f, 0.0f, 0.0f};
    float             wind_strength   = 0.0f;
    float             vortex_strength = 0.0f;
    float             vortex_radius   = 1.0f;

    // Particle layering: smoke and sparks are emitted and drawn as two
    // independent layers, each with its own blending so both read correctly.
    bool smoke_enabled  = true;
    bool sparks_enabled = true;

    // Shared lateral spawn radius for both layers: scatters spawn points across
    // the trail cross-section so particles fill a volume instead of a thin line.
    float spawn_radius = 0.10f;

    // Smoke layer: alpha blended so it keeps a sense of volume and occludes the
    // background. Puffs grow and fade over their life, drift upward, slow down
    // through drag and rotate slowly. Dark grey body cooling to ember red.
    // The existing emission/physics fields above drive the spark layer.
    float smoke_emission_rate             = 30.0f;
    float smoke_lifetime                  = 1.8f;
    float smoke_size_start                = 0.15f;
    float smoke_size_end                  = 0.60f;
    float smoke_rise                      = 0.90f;
    float smoke_drag                      = 1.50f;
    float smoke_spin                      = 0.60f;
    Eigen::Vector3f smoke_color_start{0.16f, 0.15f, 0.14f};
    Eigen::Vector3f smoke_color_end{0.28f, 0.10f, 0.06f};

    // Spark layer: additive, small bright points stretched along their velocity.
    float           spark_stretch = 0.08f;
    Eigen::Vector3f spark_color_start{1.00f, 0.85f, 0.35f};
    Eigen::Vector3f spark_color_end{0.90f, 0.25f, 0.05f};

    // Ribbon overlap handling: draw only the first layer per pixel so additive
    // blending does not double-brighten folded or overlapping quads.
    bool stencil_dedupe = true;

    // Debug switches.
    bool show_test_quad  = false;
    bool wireframe       = false;
    bool dark_background = false;
};

inline TrailConfig& trail_config()
{
    static TrailConfig config;
    return config;
}
