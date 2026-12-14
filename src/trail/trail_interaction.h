#pragma once

#include <Eigen/Core>

#include "../utils/rendering.hpp"
#include "trail_config.h"

class Object;
class Scene;

// Mouse object dragging (screen ray -> camera-parallel plane) and the
// object motion presets (uniform line, parabola, orbit, swing, vortex, wind).
class TrailInteraction
{
public:

    // Handle mouse press / drag / release. Call after Controller::on_picking()
    // so that the newly selected object can immediately be dragged.
    void process_input(
        Scene& scene, WorkingMode mode, float window_width, float window_height
    );

    // Advance the active motion preset for the selected object.
    void update(Scene& scene, WorkingMode mode, float dt);

    // Forget any drag state and restart the motion preset from the current
    // object position.
    void reset();

    bool is_dragging() const { return dragging_; }

private:

    void begin_drag(Scene& scene, float window_width, float window_height);
    void update_drag(Scene& scene, float window_width, float window_height);
    void end_drag();

    bool     dragging_          = false;
    Object*  drag_object_       = nullptr;
    Eigen::Vector3f drag_plane_point_  = Eigen::Vector3f::Zero();
    Eigen::Vector3f drag_plane_normal_ = Eigen::Vector3f(0.0f, 0.0f, -1.0f);
    Eigen::Vector3f drag_offset_       = Eigen::Vector3f::Zero();

    Object*            motion_object_ = nullptr;
    TrailMotionPreset  active_motion_ = TrailMotionPreset::None;
    Eigen::Vector3f    motion_start_  = Eigen::Vector3f::Zero();
    float              motion_time_   = 0.0f;
    bool               motion_active_ = false;
};

inline TrailInteraction& trail_interaction()
{
    static TrailInteraction interaction;
    return interaction;
}
