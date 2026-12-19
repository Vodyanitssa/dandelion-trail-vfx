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
    Blade,
    Silk
};

enum class TrailBlendMode
{
    Alpha,
    Additive,
    Premultiplied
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
    // Global switches and mode selection. Defaults target the Columbina-style
    // pale blue organza ribbon + ordered lunar phase chain; UI buttons restore
    // Fire/Blade.
    bool              enabled    = true;
    TrailMode         mode       = TrailMode::Both;
    TrailShaderPreset shader     = TrailShaderPreset::Silk;
    TrailBlendMode    blend      = TrailBlendMode::Premultiplied;
    float             time_scale = 1.0f;

    // Lifetime and spawn budget.
    float lifetime          = 1.2f;
    float particle_lifetime = 0.40f;
    int   max_segments      = 320;
    int   max_particles     = 512;
    float emission_rate     = 18.0f;

    // Ribbon width and particle size. The Columbina ribbon is a wide, sheer
    // pale-blue organza veil with fine glowing beaded filaments.
    float width_head              = 0.44f;
    float width_tail              = 0.10f;
    float particle_size           = 0.015f;
    float particle_size_end_scale = 0.20f;

    // Head/start color and tail/end color. Icy white-cyan -> azure -> twilight blue.
    Eigen::Vector3f color_head{0.92f, 0.98f, 1.00f};
    Eigen::Vector3f color_mid{0.46f, 0.76f, 1.00f};
    Eigen::Vector3f color_tail{0.24f, 0.38f, 0.90f};
    Eigen::Vector3f burn_color{1.00f, 0.55f, 0.15f};

    // Flow, texture tiling, noise and dissolve.
    float flow_speed     = 0.55f;
    float uv_tiling      = 1.0f;
    float noise_scale    = 2.0f;
    float noise_strength = 0.20f;
    float dissolve       = 0.0f;

    // Appearance.
    float glow_intensity = 1.25f;
    float global_alpha   = 0.88f;
    float breath_speed   = 0.28f;
    float life_power     = 1.6f;
    float core_power     = 1.8f;
    float edge_softness  = 0.65f;

    // Silk ribbon style: braided beaded starlight filaments + transverse wave.
    int   silk_strands = 3;
    float silk_wave    = 0.28f;

    // Motion presets and physics parameters for particle trails.
    TrailMotionPreset motion        = TrailMotionPreset::None;
    float             gravity       = 9.8f;
    float             drag          = 1.6f;
    float             initial_speed = 1.6f;
    float             spread_angle  = 6.0f;
    Eigen::Vector3f   wind{1.0f, 0.0f, 0.0f};
    float             wind_strength   = 0.0f;
    float             vortex_strength = 0.0f;
    float             vortex_radius   = 1.0f;

    // Particle layering: smoke, sparks and crescent moons are emitted and drawn
    // as independent layers, each with its own blending so all read correctly.
    bool smoke_enabled  = false;
    bool sparks_enabled = false;
    bool moon_enabled   = true;

    // Spawn points scatter on a thin shell around the object's bounding sphere
    // (this scale × bounding-sphere radius) so particles well up from all around
    // the silhouette instead of a single trailing point.
    float spawn_sphere_scale = 0.3f;

    // Smoke layer: alpha blended so it keeps a sense of volume and occludes the
    // background. Puffs grow and fade over their life, drift upward, slow down
    // through drag and rotate slowly. Dark grey body cooling to ember red.
    // The existing emission/physics fields above drive the spark layer.
    float           smoke_emission_rate = 30.0f;
    float           smoke_lifetime      = 1.8f;
    float           smoke_size_start    = 0.15f;
    float           smoke_size_end      = 0.60f;
    float           smoke_rise          = 0.90f;
    float           smoke_drag          = 1.50f;
    float           smoke_spin          = 0.60f;
    Eigen::Vector3f smoke_color_start{0.16f, 0.15f, 0.14f};
    Eigen::Vector3f smoke_color_end{0.28f, 0.10f, 0.06f};

    // Spark layer: additive, small bright points stretched along their velocity.
    // In the Columbina preset these act as thin blue-white speed lines.
    float           spark_stretch = 0.50f;
    Eigen::Vector3f spark_color_start{0.92f, 0.98f, 1.00f};
    Eigen::Vector3f spark_color_end{0.42f, 0.68f, 1.00f};

    // Crescent moon layer: ordered lunar phase chain (full -> gibbous -> half
    // -> waning crescent) spaced evenly along the dash path, or legacy random
    // rotating crescents when moon_phase_anim is disabled.
    bool            moon_phase_anim     = true;
    float           moon_spacing        = 0.38f;
    float           moon_emission_rate  = 10.0f;
    float           moon_lifetime       = 1.15f;
    float           moon_size           = 0.08f;
    float           moon_size_end_scale = 0.55f;
    float           moon_initial_speed  = 0.08f;
    float           moon_drag           = 2.00f;
    float           moon_rise           = 0.04f;
    float           moon_spin           = 0.00f;
    float           moon_inner_offset   = 0.36f; // Offset of the cut-out circle in quad UV units.
    float           moon_inner_radius   = 0.32f; // Radius of the cut-out circle in quad UV units.
    Eigen::Vector3f moon_color_start{0.95f, 0.99f, 1.00f};
    Eigen::Vector3f moon_color_end{0.34f, 0.56f, 0.98f};

    // Dash burst: optional one-shot flash on speed spike (off for pure artistic trail).
    bool  burst_enabled   = false;
    float burst_threshold = 2.2f;
    float burst_cooldown  = 0.75f;
    int   burst_count     = 12;
    float burst_speed     = 2.4f;
    float burst_size_mult = 1.45f;
    float burst_lifetime  = 0.38f;

    // Ribbon overlap handling: draw only the first layer per pixel so additive
    // blending does not double-brighten folded or overlapping quads.
    bool stencil_dedupe = true;

    // Debug switches.
    bool show_test_quad  = false;
    bool wireframe       = false;
    bool dark_background = true;
};

inline TrailConfig& trail_config()
{
    static TrailConfig config;
    return config;
}
