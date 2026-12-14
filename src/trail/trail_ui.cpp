#include "trail_ui.h"

#include <imgui/imgui.h>

#include "../scene/scene.h"
#include "particle_trail.h"
#include "trail_config.h"
#include "trail_interaction.h"

void trail_particle_ui(Scene& scene)
{
    (void)scene;
    TrailConfig& config = trail_config();

    ImGui::SetNextWindowSize(ImVec2(360.0f, 0.0f), ImGuiCond_Once);
    if (!ImGui::Begin("Trail (Particle)", nullptr)) {
        ImGui::End();
        return;
    }

    ImGui::TextWrapped(
        "Layout mode: click an object to select it, then left-drag to move it. "
        "Pick a motion preset to drive the selected object automatically."
    );

    ImGui::Checkbox("Enable trails", &config.enabled);
    ImGui::Checkbox("Show test quad (C sandbox)", &config.show_test_quad);
    ImGui::Checkbox("Wireframe", &config.wireframe);

    int mode_index = 0;
    switch (config.mode) {
    case TrailMode::Off: mode_index = 0; break;
    case TrailMode::Ribbon: mode_index = 1; break;
    case TrailMode::Particle: mode_index = 2; break;
    case TrailMode::Both: mode_index = 3; break;
    }
    if (ImGui::Combo("Mode", &mode_index, "Off\0Ribbon\0Particle\0Both\0")) {
        config.mode = static_cast<TrailMode>(mode_index);
    }

    int motion_index = 0;
    switch (config.motion) {
    case TrailMotionPreset::None: motion_index = 0; break;
    case TrailMotionPreset::Gravity: motion_index = 1; break;
    case TrailMotionPreset::Vortex: motion_index = 2; break;
    case TrailMotionPreset::Orbit: motion_index = 3; break;
    case TrailMotionPreset::Wind: motion_index = 4; break;
    case TrailMotionPreset::Uniform: motion_index = 5; break;
    case TrailMotionPreset::Swing: motion_index = 6; break;
    }
    if (ImGui::Combo(
            "Motion preset", &motion_index,
            "None\0Gravity (parabola)\0Vortex\0Orbit\0Wind\0Uniform (line)\0Swing\0"
        )) {
        config.motion = static_cast<TrailMotionPreset>(motion_index);
    }

    if (ImGui::Button("Restart motion")) {
        trail_interaction().reset();
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear particles")) {
        particle_trail().clear();
    }

    ImGui::SeparatorText("Particles");
    ImGui::SliderFloat("Emission rate", &config.emission_rate, 0.0f, 400.0f, "%.0f / s");
    ImGui::SliderFloat("Particle lifetime", &config.particle_lifetime, 0.05f, 5.0f);
    ImGui::SliderFloat("Particle size", &config.particle_size, 0.01f, 0.5f);
    ImGui::SliderFloat("Initial speed", &config.initial_speed, 0.0f, 10.0f);
    ImGui::SliderFloat("Spread angle", &config.spread_angle, 0.0f, 180.0f);
    ImGui::SliderFloat("Drag", &config.drag, 0.0f, 5.0f);
    ImGui::SliderFloat("Gravity", &config.gravity, 0.0f, 30.0f);
    ImGui::SliderInt("Max particles", &config.max_particles, 16, 4096);
    ImGui::SliderFloat("Global alpha", &config.global_alpha, 0.0f, 2.0f);

    ImGui::SeparatorText("Object motion path");
    ImGui::SliderFloat("Path radius", &config.vortex_radius, 0.2f, 5.0f);
    ImGui::SliderFloat("Wind strength", &config.wind_strength, 0.0f, 10.0f);

    ImGui::End();
}
