#include "trail_test_sandbox.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <Eigen/Core>
#include <Eigen/Geometry>

#include "../scene/camera.h"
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
} // namespace

TrailTestSandbox::~TrailTestSandbox()
{
    release();
}

void TrailTestSandbox::release()
{
    fire_shader_.reset();
    silk_shader_.reset();
    energy_shader_.reset();
    basic_shader_.reset();
    noise_texture_.reset();
    indices_.reset();
    lifetimes_.reset();
    uvs_.reset();
    positions_.reset();
    vao_.reset();
    initialized_       = false;
    initialize_failed_ = false;
}

bool TrailTestSandbox::reload_shaders()
{
    bool         any       = false;
    bool         ok        = true;
    TrailShader* shaders[] = {
        basic_shader_.get(),
        energy_shader_.get(),
        fire_shader_.get(),
        silk_shader_.get(),
    };
    for (TrailShader* shader: shaders) {
        if (shader == nullptr)
            continue;
        any = true;
        if (!shader->reload()) {
            get_logger("Trail Sandbox")->error("Failed to reload shader, keeping previous");
            ok = false;
        }
    }
    return any && ok;
}

void TrailTestSandbox::initialize()
{
    initialized_       = true;
    initialize_failed_ = false;

    const auto logger = get_logger("Trail Sandbox");

    basic_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_basic.frag"
    );
    if (!basic_shader_->load()) {
        logger->error("Failed to load basic debug shader");
        initialize_failed_ = true;
        return;
    }

    energy_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_energy.frag"
    );
    if (!energy_shader_->load()) {
        logger->error("Failed to load energy shader, falling back to basic");
        energy_shader_.reset();
    }

    fire_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_fire.frag"
    );
    if (!fire_shader_->load()) {
        logger->error("Failed to load fire shader, falling back to basic");
        fire_shader_.reset();
    }

    silk_shader_ = std::make_unique<TrailShader>(
        "resources/shaders/trail_common.vert", "resources/shaders/trail_silk.frag"
    );
    if (!silk_shader_->load()) {
        logger->error("Failed to load silk shader, falling back to basic");
        silk_shader_.reset();
    }

    noise_texture_ = std::make_unique<TrailTexture>();
    if (!noise_texture_->load("resources/textures/noise_perlin.png", true)) {
        logger->error("Failed to load noise texture, fire preset disabled");
        noise_texture_.reset();
        fire_shader_.reset();
    }

    start_time_ = std::chrono::steady_clock::now();

    vao_ = std::make_unique<GL::VertexArrayObject>();
    vao_->bind();

    positions_ = std::make_unique<GL::ArrayBuffer<float, 3>>(GL_DYNAMIC_DRAW, position_location);
    for (int i = 0; i < 4; ++i) positions_->append(0.0f, 0.0f, 0.0f);
    positions_->to_gpu();
    positions_->release();

    uvs_ = std::make_unique<GL::ArrayBuffer<float, 2>>(GL_STATIC_DRAW, uv_location);
    uvs_->append(0.0f, 0.0f);
    uvs_->append(1.0f, 0.0f);
    uvs_->append(1.0f, 1.0f);
    uvs_->append(0.0f, 1.0f);
    uvs_->to_gpu();
    uvs_->release();

    lifetimes_ = std::make_unique<GL::ArrayBuffer<float, 1>>(GL_STATIC_DRAW, life_location);
    lifetimes_->append(1.0f);
    lifetimes_->append(0.0f);
    lifetimes_->append(0.0f);
    lifetimes_->append(1.0f);
    lifetimes_->to_gpu();
    lifetimes_->release();

    indices_ = std::make_unique<GL::ElementArrayBuffer<3>>(GL_STATIC_DRAW);
    indices_->append(0u, 1u, 2u);
    indices_->append(0u, 2u, 3u);
    indices_->to_gpu();

    vao_->release();

    logger->info("Test sandbox initialized");
}

void TrailTestSandbox::update_quad_vertices(const Camera& camera)
{
    const Vector3f inv_direction = (camera.position - camera.target).normalized();
    const Vector3f right         = camera.world_up.cross(inv_direction).normalized();
    const Vector3f up            = inv_direction.cross(right);
    const Vector3f forward       = -inv_direction;

    const float    distance = (camera.target - camera.position).norm();
    const Vector3f center   = camera.position + forward * distance;

    const float half_height = distance * std::tan(radians(camera.fov_y_degrees) * 0.5f);
    const float half_width  = half_height * camera.aspect_ratio;
    const float extent      = 0.35f * std::min(half_height, half_width);

    const float corner_x[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    const float corner_y[4] = {-1.0f, -1.0f, 1.0f, 1.0f};

    vao_->bind();
    positions_->data.clear();
    for (int i = 0; i < 4; ++i) {
        const Vector3f p = center + right * (corner_x[i] * extent) + up * (corner_y[i] * extent);
        positions_->append(p.x(), p.y(), p.z());
    }
    positions_->to_gpu();
    positions_->release();
    vao_->release();
}

void TrailTestSandbox::render(const Camera& camera)
{
    const TrailConfig& config = trail_config();
    if (!config.show_test_quad)
        return;

    GLStateGuard state_guard;

    if (!initialized_)
        initialize();
    if (initialize_failed_)
        return;

    update_quad_vertices(camera);

    Camera         cam             = camera;
    const Matrix4f view_projection = cam.projection() * cam.view();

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

    const Matrix4f model = Matrix4f::Identity();

    TrailShader* shader = basic_shader_.get();
    if (config.shader == TrailShaderPreset::Energy && energy_shader_)
        shader = energy_shader_.get();
    else if (config.shader == TrailShaderPreset::Fire && fire_shader_ && noise_texture_)
        shader = fire_shader_.get();
    else if (config.shader == TrailShaderPreset::Silk && silk_shader_)
        shader = silk_shader_.get();

    shader->use();
    shader->set_uniform("model", model);
    shader->set_uniform("view_projection", view_projection);

    const float elapsed = std::fmod(
        std::chrono::duration<float>(std::chrono::steady_clock::now() - start_time_).count(),
        1000.0f
    );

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
        shader->set_uniform("uTrailLength", 2.0f);
        shader->set_uniform("uArcHead", 2.0f);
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

    vao_->bind();
    indices_->bind();
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT, (void*)0
    );
    vao_->release();
}
