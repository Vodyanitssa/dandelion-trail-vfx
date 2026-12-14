#include "trail_interaction.h"

#include <algorithm>
#include <cmath>

#include <imgui/imgui.h>

#include "../scene/camera.h"
#include "../scene/object.h"
#include "../scene/scene.h"
#include "../utils/math.hpp"
#include "../utils/ray.h"

using Eigen::Vector3f;

namespace {

bool object_exists(const Scene& scene, const Object* object)
{
    if (object == nullptr)
        return false;
    for (const auto& group: scene.groups) {
        for (const auto& candidate: group->objects) {
            if (candidate.get() == object)
                return true;
        }
    }
    return false;
}

// Analytic trajectories for the object motion presets. All presets start at
// `start` at elapsed == 0 and loop or oscillate so a demo can run unattended.
Vector3f sample_motion(const TrailConfig& config, const Vector3f& start, float elapsed)
{
    switch (config.motion) {
    case TrailMotionPreset::None: return start;
    case TrailMotionPreset::Uniform:
    case TrailMotionPreset::Wind:
    {
        Vector3f direction = config.wind;
        if (direction.squaredNorm() < 1e-8f)
            direction = Vector3f(1.0f, 0.0f, 0.0f);
        direction.normalize();
        float speed = config.initial_speed > 0.01f ? config.initial_speed : 2.5f;
        if (config.motion == TrailMotionPreset::Wind)
            speed *= 1.0f + std::max(config.wind_strength, 0.0f);

        constexpr float amplitude = 2.5f;
        const float     period    = 2.0f * amplitude;
        float           phase     = std::fmod(speed * elapsed, period);
        if (phase < 0.0f)
            phase += period;
        const float offset = phase < amplitude ? phase : period - phase;
        return start + direction * offset;
    }
    case TrailMotionPreset::Gravity:
    {
        const float    g      = config.gravity > 0.1f ? config.gravity : 9.8f;
        const Vector3f v0(2.5f, 4.5f, 0.0f);
        const float    period = std::max(2.0f * v0.y() / g, 0.05f);
        float          t      = std::fmod(elapsed, period);
        if (t < 0.0f)
            t += period;
        Vector3f offset = v0 * t;
        offset.y() -= 0.5f * g * t * t;
        return start + offset;
    }
    case TrailMotionPreset::Orbit:
    {
        const float radius = std::max(config.vortex_radius, 0.5f);
        const float theta  = elapsed * 1.5f;
        return start
             + Vector3f(
                   radius * (std::cos(theta) - 1.0f), 0.0f, radius * std::sin(theta)
               );
    }
    case TrailMotionPreset::Vortex:
    {
        const float radius = std::max(config.vortex_radius, 0.5f);
        const float theta  = elapsed * 1.5f;
        return start
             + Vector3f(
                   radius * (std::cos(theta) - 1.0f), 0.35f * std::sin(theta * 0.5f),
                   radius * std::sin(theta)
               );
    }
    case TrailMotionPreset::Swing:
    {
        constexpr float radius    = 1.2f;
        const float     max_angle = pi<float>() / 3.0f;
        const float     theta     = max_angle * std::sin(elapsed * 2.5f);
        const Vector3f  pivot     = start + Vector3f(0.0f, -radius, 0.0f);
        return pivot
             + Vector3f(radius * std::sin(theta), radius * std::cos(theta), 0.0f);
    }
    }
    return start;
}

} // namespace

void TrailInteraction::process_input(
    Scene& scene, WorkingMode mode, float window_width, float window_height
)
{
    if (mode != WorkingMode::LAYOUT) {
        end_drag();
        return;
    }

    ImGuiIO&   io         = ImGui::GetIO();
    const bool alt_down   = ImGui::IsKeyDown(ImGuiMod_Alt);
    const bool ctrl_down  = ImGui::IsKeyDown(ImGuiMod_Ctrl);
    const bool left_click = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool left_down  = ImGui::IsMouseDown(ImGuiMouseButton_Left);

    if (!dragging_ && left_click && !alt_down && !ctrl_down && !io.WantCaptureMouse) {
        if (scene.selected_object != nullptr)
            begin_drag(scene, window_width, window_height);
    }

    if (dragging_) {
        if (!left_down || alt_down || ctrl_down)
            end_drag();
        else
            update_drag(scene, window_width, window_height);
    }
}

void TrailInteraction::begin_drag(Scene& scene, float window_width, float window_height)
{
    Object*  object = scene.selected_object;
    Camera&  camera = scene.main_camera;
    ImGuiIO& io     = ImGui::GetIO();
    const Ray ray   = generate_ray(
        static_cast<int>(window_width), static_cast<int>(window_height),
        static_cast<int>(io.MousePos.x), static_cast<int>(io.MousePos.y), camera,
        camera.far_plane
    );

    const Vector3f normal = (camera.target - camera.position).normalized();
    const float    denom  = ray.direction.dot(normal);
    if (std::fabs(denom) < 1e-6f)
        return;

    const float t = (object->center - ray.origin).dot(normal) / denom;
    if (t <= 0.0f)
        return;

    const Vector3f hit = ray.origin + ray.direction * t;

    drag_object_       = object;
    drag_plane_point_  = object->center;
    drag_plane_normal_ = normal;
    drag_offset_       = object->center - hit;
    dragging_          = true;

    // Stop the preset while the user is dragging; it restarts afterwards.
    motion_object_ = nullptr;
    motion_active_ = false;
}

void TrailInteraction::update_drag(Scene& scene, float window_width, float window_height)
{
    if (drag_object_ == nullptr || !object_exists(scene, drag_object_)) {
        end_drag();
        return;
    }

    Camera&  camera = scene.main_camera;
    ImGuiIO& io     = ImGui::GetIO();
    const Ray ray   = generate_ray(
        static_cast<int>(window_width), static_cast<int>(window_height),
        static_cast<int>(io.MousePos.x), static_cast<int>(io.MousePos.y), camera,
        camera.far_plane
    );

    const float denom = ray.direction.dot(drag_plane_normal_);
    if (std::fabs(denom) < 1e-6f)
        return;

    const float t = (drag_plane_point_ - ray.origin).dot(drag_plane_normal_) / denom;
    if (t <= 0.0f)
        return;

    drag_object_->center = ray.origin + ray.direction * t + drag_offset_;
}

void TrailInteraction::end_drag()
{
    dragging_      = false;
    drag_object_   = nullptr;
    motion_object_ = nullptr;
    motion_active_ = false;
}

void TrailInteraction::reset()
{
    end_drag();
}

void TrailInteraction::update(Scene& scene, WorkingMode mode, float dt)
{
    const TrailConfig& config = trail_config();
    dt                        = std::clamp(dt, 0.0f, 0.1f) * std::max(0.0f, config.time_scale);

    Object* object = scene.selected_object;
    const bool should_run =
        object != nullptr && mode == WorkingMode::LAYOUT && !dragging_ && config.enabled
        && config.mode != TrailMode::Off && config.motion != TrailMotionPreset::None
        && object_exists(scene, object);

    if (!should_run) {
        motion_object_ = nullptr;
        motion_active_ = false;
        return;
    }

    if (object != motion_object_ || config.motion != active_motion_) {
        motion_object_ = object;
        active_motion_ = config.motion;
        motion_start_  = object->center;
        motion_time_   = 0.0f;
        motion_active_ = true;
    }

    if (!motion_active_ || dt <= 0.0f)
        return;

    motion_time_ += dt;
    object->center = sample_motion(config, motion_start_, motion_time_);
}
