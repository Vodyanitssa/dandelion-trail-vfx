#include "trail_test_sandbox.h"

#include <algorithm>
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
    shader_.reset();
    indices_.reset();
    lifetimes_.reset();
    uvs_.reset();
    positions_.reset();
    vao_.reset();
    initialized_       = false;
    initialize_failed_ = false;
}

void TrailTestSandbox::initialize()
{
    initialized_       = true;
    initialize_failed_ = false;

    const auto logger = get_logger("Trail Sandbox");

    shader_ = std::make_unique<TrailShader>(
        "resources/shaders/primitive.vert", "resources/shaders/copy-color.frag"
    );
    if (!shader_->load()) {
        logger->error("Failed to load test sandbox shader");
        initialize_failed_ = true;
        return;
    }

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

    if (!initialized_)
        initialize();
    if (initialize_failed_)
        return;

    GLStateGuard state_guard;

    update_quad_vertices(camera);

    Camera         cam             = camera;
    const Matrix4f view_projection = cam.projection() * cam.view();

    glEnable(GL_BLEND);
    if (config.blend == TrailBlendMode::Additive)
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    else
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    if (config.wireframe)
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    const Matrix4f model = Matrix4f::Identity();

    shader_->use();
    shader_->set_uniform("model", model);
    shader_->set_uniform("view_projection", view_projection);
    shader_->set_uniform("color", Vector3f(0.30f, 0.80f, 1.00f));

    vao_->bind();
    indices_->bind();
    glDrawElements(
        GL_TRIANGLES, static_cast<GLsizei>(indices_->data.size()), GL_UNSIGNED_INT, (void*)0
    );
    vao_->release();
}
