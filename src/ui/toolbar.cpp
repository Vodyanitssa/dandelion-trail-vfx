#include "toolbar.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <variant>
#include <optional>
#include <filesystem>
#include <format>
#include <memory>

#include <imgui/imgui.h>
#include <glad/glad.h>
#include <Eigen/Core>
#include <Eigen/Geometry>
#include "../utils/formatter.hpp" // IWYU pragma: keep
#include <spdlog/spdlog.h>
#include <portable-file-dialogs.h>
#include <stb/stb_image_write.h>

#include "settings.h"
#include "../scene/camera.h"
#include "../scene/object.h"
#include "../utils/math.hpp"
#include "../utils/rendering.hpp"
#include "../utils/kinetic_state.h"
#include "../render/render_engine.h"
#include "../simulation/solver.h"
#include "../trail/trail_config.h"
#include "../trail/particle_trail.h"
#include "../trail/ribbon_trail.h"
#include "../trail/trail_test_sandbox.h"

namespace fs = std::filesystem;
using namespace UI;
using Eigen::AngleAxisf;
using Eigen::Matrix4f;
using Eigen::Quaternionf;
using Eigen::Vector3f;
using std::format;
using std::get_if;
using std::holds_alternative;
using std::make_unique;
using std::optional;
using std::size_t;
using std::string;

constexpr float FLOAT_INF                  = std::numeric_limits<float>::max();
constexpr float POSITION_UNIT              = 0.02f;
constexpr float POSITION_CHANGED_THRESHOLD = squ(POSITION_UNIT) - 1e-6f;
constexpr float ANGLE_UNIT                 = 0.2f;
constexpr float SCALING_UNIT               = 0.1f;
constexpr float PHYSICS_UNIT               = 0.01f;

Toolbar::Toolbar(WorkingMode& mode, const SelectableType& selected_element) :
    mode(mode), selected_element(selected_element)
{
    mode = WorkingMode::LAYOUT;
    glGenTextures(1, &gl_rendered_texture);
    glBindTexture(GL_TEXTURE_2D, gl_rendered_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
}

Toolbar::~Toolbar()
{
    glDeleteTextures(1, &(gl_rendered_texture));
}

void Toolbar::render(Scene& scene)
{
    ImGui::SetNextWindowSize(ImVec2(px(300.0f), px(500.0f)), ImGuiCond_Once);
    ImGui::Begin("Tools");
    if (ImGui::BeginTabBar("Mode")) {
        layout_mode(scene);
        model_mode(scene);
        render_mode(scene);
        simulate_mode(scene);
        trail_mode(scene);
        ImGui::EndTabBar(); // Mode
    }
    ImGui::End(); // End Tools
}

void Toolbar::switch_mode(WorkingMode target_mode, Scene& scene)
{
    if (target_mode == mode) [[likely]]
        return;
    switch (mode) {
    case WorkingMode::MODEL:
    {
        if (scene.halfedge_mesh)
            scene.halfedge_mesh.reset();
        break;
    }
    case WorkingMode::RENDER:
    {
        scene.camera_wireframe.clear();
        break;
    }
    case WorkingMode::SIMULATE:
    {
        if (scene.arrows.n_arrows() > 0)
            scene.arrows.clear();
        break;
    }
    default: break;
    }
    switch (target_mode) {
    case WorkingMode::MODEL:
    {
        if (scene.selected_object) {
            scene.halfedge_mesh = make_unique<HalfedgeMesh>(*scene.selected_object);
        }
        break;
    }
    default: break;
    }
    mode = target_mode;
    on_selection_canceled();
}

void Toolbar::scene_hierarchies(Scene& scene)
{
    ImGui::SeparatorText("Scene");
    Object*            clicked_object = nullptr;
    ImGuiTreeNodeFlags group_node_flags =
        ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
    ImGuiTreeNodeFlags object_node_flags = ImGuiTreeNodeFlags_SpanAvailWidth
                                         | ImGuiTreeNodeFlags_Leaf
                                         | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    for (size_t i = 0; i < scene.groups.size(); ++i) {
        const auto&  group       = scene.groups[i];
        const string group_label = std::format("{} (ID: {})", group->name, group->id);
        if (ImGui::TreeNodeEx(group_label.c_str(), group_node_flags)) {
            for (const auto& object: group->objects) {
                ImGuiTreeNodeFlags flags = object_node_flags;
                if (object.get() == scene.selected_object) {
                    flags |= ImGuiTreeNodeFlags_Selected;
                }
                ImGui::TreeNodeEx(object->name.c_str(), flags);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    clicked_object = object.get();
                }
            }
            ImGui::TreePop();
        }
    }
    // Only call on_object_selected with clicked_object when there is an
    // object is selected, because the tree list is not designed to support
    // un-selection.
    if (clicked_object != nullptr) {
        on_element_selected(clicked_object);
    }
}

void Toolbar::xyz_drag(float* x, float* y, float* z, float v_speed, const char* format)
{
    float min_val = -FLOAT_INF;
    float max_val = FLOAT_INF;
    if (v_speed == SCALING_UNIT) {
        min_val = 0.1f;
        max_val = 1000.0f;
    }
    ImGui::PushItemWidth(0.33f * ImGui::CalcItemWidth());
    ImGui::DragFloat("x", x, v_speed, min_val, max_val, format);
    ImGui::SameLine();
    ImGui::DragFloat("y", y, v_speed, min_val, max_val, format);
    ImGui::SameLine();
    ImGui::DragFloat("z", z, v_speed, min_val, max_val, format);
    ImGui::PopItemWidth();
}

void Toolbar::material_editor(Material& material)
{
    static constexpr ImGuiColorEditFlags flags = ImGuiColorEditFlags_NoInputs;
    if (material.type() != MaterialType::Phong) {
        return;
    }
    PhongMaterial& phong_material = dynamic_cast<PhongMaterial&>(material);
    ImGui::SeparatorText("Material");
    ImGui::ColorEdit3("Ambient", phong_material.ambient.data(), flags);
    ImGui::SameLine();
    ImGui::ColorEdit3("Diffuse", phong_material.diffuse.data(), flags);
    ImGui::SameLine();
    ImGui::ColorEdit3("Specular", phong_material.specular.data(), flags);
    ImGui::SliderFloat(
        "Shininess", &phong_material.shininess, 0.0f, 1e6f, "%.1f",
        ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic
    );
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "Objects whose shininess > %.1f will be treated as mirrors by the "
            "Whitted-Style Ray-Tracer",
            WhittedRenderer::mirror_threshold
        );
    }
}

void Toolbar::layout_mode(Scene& scene)
{
    if (ImGui::BeginTabItem("Layout")) {
        switch_mode(WorkingMode::LAYOUT, scene);

        scene_hierarchies(scene);

        Object* selected_object = scene.selected_object;
        if (selected_object != nullptr) {
            material_editor(*selected_object->material);
            ImGui::SeparatorText("Transform");
            ImGui::Text("Translation");
            ImGui::PushID("Translation##");
            Vector3f& center = selected_object->center;
            xyz_drag(&center.x(), &center.y(), &center.z(), POSITION_UNIT);
            ImGui::PopID();

            ImGui::Text("Scaling");
            ImGui::PushID("Scaling##");
            Vector3f& scaling = selected_object->scaling;
            xyz_drag(&scaling.x(), &scaling.y(), &scaling.z(), SCALING_UNIT);
            ImGui::PopID();

            const Quaternionf& r             = selected_object->rotation;
            auto [x_angle, y_angle, z_angle] = quaternion_to_ZYX_euler(r.w(), r.x(), r.y(), r.z());
            ImGui::Text("Rotation (ZYX Euler)");
            ImGui::PushID("Rotation##");
            ImGui::PushItemWidth(0.3f * ImGui::CalcItemWidth());
            ImGui::DragFloat(
                "pitch", &x_angle, ANGLE_UNIT, -180.0f, 180.0f, "%.1f deg",
                ImGuiSliderFlags_AlwaysClamp
            );
            ImGui::SameLine();
            ImGui::DragFloat(
                "yaw", &y_angle, ANGLE_UNIT, -90.0f, 90.0f, "%.1f deg", ImGuiSliderFlags_AlwaysClamp
            );
            ImGui::SameLine();
            ImGui::DragFloat(
                "roll", &z_angle, ANGLE_UNIT, -180.0f, 180.0f, "%.1f deg",
                ImGuiSliderFlags_AlwaysClamp
            );
            ImGui::PopItemWidth();
            ImGui::PopID();
            selected_object->rotation = AngleAxisf(radians(x_angle), Vector3f::UnitX())
                                      * AngleAxisf(radians(y_angle), Vector3f::UnitY())
                                      * AngleAxisf(radians(z_angle), Vector3f::UnitZ());
        }
        ImGui::EndTabItem();
    }
}

void Toolbar::model_mode(Scene& scene)
{
    if (ImGui::BeginTabItem("Model")) {
        switch_mode(WorkingMode::MODEL, scene);

        bool no_halfedge_mesh = !scene.halfedge_mesh;
        bool halfedge_mesh_failed =
            scene.halfedge_mesh && scene.halfedge_mesh->error_info.has_value();
        if (no_halfedge_mesh || halfedge_mesh_failed) {
            if (no_halfedge_mesh) {
                ImGui::TextWrapped("No halfedge mesh has been built yet");
            }
            if (halfedge_mesh_failed) {
                ImGui::TextWrapped(
                    "Failed to build a halfedge mesh for the current"
                    "object, or the halfedge mesh was broken by some invalid operation"
                );
            }
            ImGui::Text("No operation available");
            ImGui::EndTabItem();
            return;
        }

        ImGui::SeparatorText("Local Operations");
        if (holds_alternative<const Halfedge*>(selected_element)) {
            const Halfedge* h = std::get<const Halfedge*>(selected_element);
            ImGui::Text("Halfedge (ID: %zu)", h->id);
            if (ImGui::Button("Inverse")) {
                const Halfedge* t = h->inv;
                if (!(t->is_boundary())) {
                    on_element_selected(t);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Next")) {
                on_element_selected(h->next);
            }
            ImGui::SameLine();
            if (ImGui::Button("Previous")) {
                on_element_selected(h->prev);
            }
            if (ImGui::Button("From")) {
                on_element_selected(h->from);
            }
            ImGui::SameLine();
            if (ImGui::Button("Edge")) {
                on_element_selected(h->edge);
            }
            ImGui::SameLine();
            if (ImGui::Button("Face")) {
                on_element_selected(h->face);
            }
        } else if (holds_alternative<Vertex*>(selected_element)) {
            Vertex* v = std::get<Vertex*>(selected_element);
            ImGui::Text("Vertex (ID: %zu)", v->id);
            Vector3f& position = v->pos;
            if (ImGui::Button("Halfedge")) {
                on_element_selected(v->halfedge);
            }
            ImGui::Text("Position");
            ImGui::PushID("Selected Vertex##");
            const Vector3f position_snapshot = position;
            xyz_drag(&position.x(), &position.y(), &position.z(), POSITION_UNIT);
            if ((position - position_snapshot).squaredNorm() > POSITION_CHANGED_THRESHOLD) {
                scene.highlighted_element.clear();
                scene.highlighted_element.positions.push_back(position);
                scene.halfedge_mesh->modified = true;
            }
            ImGui::PopID();
        } else if (holds_alternative<Edge*>(selected_element)) {
            Edge* e = std::get<Edge*>(selected_element);
            ImGui::Text("Edge (ID: %zu)", e->id);
            Vector3f center = e->center();
            if (ImGui::Button("Halfedge")) {
                on_element_selected(e->halfedge);
            }
            if (ImGui::Button("Flip")) {
                optional<Edge*> result = scene.halfedge_mesh->flip_edge(e);
                if (result.has_value()) {
                    scene.halfedge_mesh->modified = true;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Split")) {
                on_selection_canceled();
                optional<Vertex*> result = scene.halfedge_mesh->split_edge(e);
                if (result.has_value()) {
                    scene.halfedge_mesh->modified = true;
                    on_element_selected(result.value());
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Collapse")) {
                on_selection_canceled();
                optional<Vertex*> result = scene.halfedge_mesh->collapse_edge(e);
                if (result.has_value()) {
                    scene.halfedge_mesh->modified = true;
                    on_element_selected(result.value());
                }
            }
            ImGui::Text("Position");
            ImGui::PushID("Selected Edge##");
            const Vector3f center_snapshot = center;
            xyz_drag(&center.x(), &center.y(), &center.z(), POSITION_UNIT);
            ImGui::PopID();
            // Only sync the positions of endpoints if no local operation has been performed.
            // Because an local operation makes the halfedge mesh and the mesh inconsistent,
            // and no modification should take place at the inconsistent state.
            if (!scene.halfedge_mesh->modified
                && (center - center_snapshot).squaredNorm() > POSITION_CHANGED_THRESHOLD) {
                Vector3f delta = center - e->center();
                Vertex*  v1    = e->halfedge->from;
                Vertex*  v2    = e->halfedge->inv->from;
                v1->pos += delta;
                v2->pos += delta;
                for (Vector3f& p: scene.highlighted_element.positions) p += delta;
                scene.highlighted_element.modified = true;
                scene.halfedge_mesh->modified      = true;
            }
        } else if (holds_alternative<Face*>(selected_element)) {
            Face* f = std::get<Face*>(selected_element);
            ImGui::Text("Face (ID: %zu)", f->id);
            Vector3f center = f->center();
            if (ImGui::Button("Halfedge")) {
                on_element_selected(f->halfedge);
            }
            ImGui::Text("Position");
            ImGui::PushID("Selected Face##");
            xyz_drag(&center.x(), &center.y(), &center.z(), POSITION_UNIT);
            ImGui::PopID();
            Vector3f delta = center - f->center();
            if (delta.squaredNorm() > POSITION_CHANGED_THRESHOLD) {
                Halfedge* h = f->halfedge;
                do {
                    h->from->pos += delta;
                    h = h->next;
                } while (h != f->halfedge);
                for (Vector3f& p: scene.highlighted_element.positions) p += delta;
                scene.highlighted_element.modified = true;
                scene.halfedge_mesh->modified      = true;
            }
        }

        ImGui::SeparatorText("Global Operations");
        if (ImGui::Button("Loop Subdivide")) {
            scene.halfedge_mesh->loop_subdivide();
        }
        ImGui::SameLine();
        if (ImGui::Button("Simplify")) {
            scene.halfedge_mesh->simplify();
        }
        ImGui::SameLine();
        if (ImGui::Button("Isotropic Remesh")) {
            scene.halfedge_mesh->isotropic_remesh();
        }

        ImGui::EndTabItem();
    }
}

const char* renderer_names[] = {"Rasterizer Renderer", "Whitted-Style Ray-Tracer"};

void update_camera_wireframe(Scene& scene)
{
    const Camera& camera          = scene.camera;
    LineSet&      wireframe       = scene.camera_wireframe;
    const float   far_plane       = camera.far_plane;
    const float   tan_half_fov_y  = std::tan(0.5f * radians(camera.fov_y_degrees));
    const float   half_height     = camera.far_plane * tan_half_fov_y;
    const float   half_width      = half_height * camera.aspect_ratio;
    const float   target_distance = (camera.target - camera.position).norm();
    wireframe.clear();
    wireframe.positions.emplace_back(0.0f, 0.0f, 0.0f);
    wireframe.positions.emplace_back(-half_width, half_height, -far_plane);
    wireframe.positions.emplace_back(half_width, half_height, -far_plane);
    wireframe.positions.emplace_back(half_width, -half_height, -far_plane);
    wireframe.positions.emplace_back(-half_width, -half_height, -far_plane);
    wireframe.positions.emplace_back(0.0f, 0.0f, -target_distance);
    wireframe.lines.push_back({0u, 1u});
    wireframe.lines.push_back({0u, 2u});
    wireframe.lines.push_back({0u, 3u});
    wireframe.lines.push_back({0u, 4u});
    wireframe.lines.push_back({0u, 5u});
    wireframe.lines.push_back({1u, 2u});
    wireframe.lines.push_back({2u, 3u});
    wireframe.lines.push_back({3u, 4u});
    wireframe.lines.push_back({4u, 1u});
    wireframe.modified = true;
}

void Toolbar::render_mode(Scene& scene)
{
    if (ImGui::BeginTabItem("Render")) {
        switch_mode(WorkingMode::RENDER, scene);
        bool open_rendered_image = false;
        bool always_true         = true;

        static RenderEngine render_engine;
        static bool         rendering_ready  = false;
        static int          renderer_index   = 0;
        static RendererType current_renderer = RendererType::RASTERIZER;

        ImGui::Combo("Renderer", &renderer_index, renderer_names, 2);
        switch (renderer_index) {
        case 0: current_renderer = RendererType::RASTERIZER; break;
        case 1: current_renderer = RendererType::WHITTED_STYLE; break;
        default: break;
        }
        if (current_renderer == RendererType::RASTERIZER) {
            ImGui::SetNextItemWidth(0.5f * ImGui::CalcItemWidth());
            ImGui::InputInt("Number of Threads", &render_engine.n_threads);
        }
        if (current_renderer == RendererType::WHITTED_STYLE) {
            ImGui::Checkbox("Use BVH for Acceleration", &render_engine.whitted_render->use_bvh);
        }
        ImGui::ColorEdit3(
            "Background Color", RenderEngine::background_color.data(), ImGuiColorEditFlags_NoInputs
        );
        ImGui::SameLine();
        if (ImGui::Button("Render to Image")) {
            open_rendered_image = true;
            rendering_ready     = false;
        }

        ImGui::SeparatorText("Lights");
        Light* const* result         = get_if<Light*>(&selected_element);
        Light*        selected_light = result != nullptr ? *result : nullptr;
        size_t        index          = 1;
        for (auto& light: scene.lights) {
            const string light_name = format("Light {}", index);
            bool         selected   = &light == selected_light;
            if (ImGui::Selectable(light_name.c_str(), selected)) {
                selected_light = &light;
                on_element_selected(selected_light);
            }
            ++index;
        }
        if (ImGui::Button("Add a Light")) {
            scene.lights.emplace_back(Vector3f(0.0f, 5.0f, 0.0f), 10.0f);
        }
        if (selected_light != nullptr) {
            ImGui::PushID("Selected Light##");
            Vector3f& position = selected_light->position;
            xyz_drag(&position.x(), &position.y(), &position.z(), POSITION_UNIT);
            ImGui::DragFloat(
                "intensity", &(selected_light->intensity), 0.2f, 1.0f, FLOAT_INF, "%.1f",
                ImGuiSliderFlags_AlwaysClamp
            );
            ImGui::PopID();
        }

        ImGui::SeparatorText("Camera");
        ImGui::Text("Position");
        ImGui::PushID("Position##");
        Vector3f& position = scene.camera.position;
        xyz_drag(&position.x(), &position.y(), &position.z(), POSITION_UNIT);
        ImGui::PopID();

        ImGui::Text("Look At");
        ImGui::PushID("Look At##");
        Vector3f& target = scene.camera.target;
        xyz_drag(&target.x(), &target.y(), &target.z(), POSITION_UNIT);
        ImGui::PopID();

        ImGui::PushItemWidth(0.5f * ImGui::CalcItemWidth());
        ImGui::AlignTextToFramePadding();
        ImGui::BeginGroup();
        ImGui::Text("Aspect Ratio (W/H)");
        ImGui::SliderFloat(
            "ratio", &(scene.camera.aspect_ratio), 1.0f, 3.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp
        );
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Text("FOV Y");
        ImGui::SliderFloat(
            "fov", &(scene.camera.fov_y_degrees), 30.0f, 60.0f, "%.1f deg",
            ImGuiSliderFlags_AlwaysClamp
        );
        ImGui::EndGroup();
        ImGui::AlignTextToFramePadding();
        ImGui::BeginGroup();
        ImGui::Text("Near Plane");
        ImGui::SliderFloat(
            "near", &(scene.camera.near_plane), 0.0001f, scene.camera.far_plane, "%.4f",
            ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic
        );
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::Text("Far Plane");
        ImGui::SliderFloat(
            "far", &(scene.camera.far_plane), scene.camera.near_plane, 1000.0f, "%.1f",
            ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic
        );
        ImGui::EndGroup();
        ImGui::PopItemWidth();
        update_camera_wireframe(scene);

        if (open_rendered_image) {
            ImGui::OpenPopup("Rendered Image");
        }
        constexpr ImGuiWindowFlags image_window_flags =
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar;
        if (ImGui::BeginPopupModal("Rendered Image", &always_true, image_window_flags)) {
            constexpr float image_width = 480.0f;
            const ImVec2    image_size(image_width, image_width / scene.camera.aspect_ratio);
            render_engine.width  = std::floor(image_size.x);
            render_engine.height = std::floor(image_size.y);
            if (!rendering_ready) {
                render_engine.render(scene, current_renderer);
                glBindTexture(GL_TEXTURE_2D, gl_rendered_texture);
                glTexImage2D(
                    GL_TEXTURE_2D, 0, GL_RGB, GLsizei(image_size.x), GLsizei(image_size.y), 0,
                    GL_RGB, GL_UNSIGNED_BYTE, render_engine.rendering_res.data()
                );
                glBindTexture(GL_TEXTURE_2D, 0);
                rendering_ready = true;
            }

            // The "Rendered Image" window has a default size, but it can also be resized.
            const float  margin_x = ImGui::GetWindowContentRegionMin().x;
            const ImVec2 default_window_size(
                px(image_size.x) + 2.0f * margin_x, px(image_size.y) + px(70.0f)
            );
            ImGui::SetWindowSize(default_window_size, ImGuiCond_Once);
            // The displayed image will be resized together.
            const ImVec2 current_window_size = ImGui::GetWindowSize();
            ImVec2       displayed_size(current_window_size.x - 2.0f * margin_x, 0.0f);
            displayed_size.y = displayed_size.x / scene.camera.aspect_ratio;
            ImGui::Image((void*)(intptr_t)gl_rendered_texture, displayed_size);
            if (ImGui::Button("Save Image")) {
                string target_file =
                    pfd::save_file("Save Rendered Image", ".", {"PNG Image", "*.png"}).result();
                fs::path   target_file_path(target_file);
                const bool folder_exists = fs::exists(target_file_path.parent_path());
                if (folder_exists) {
                    stbi_write_png(
                        target_file.c_str(), static_cast<int>(render_engine.width),
                        static_cast<int>(render_engine.height), 3,
                        render_engine.rendering_res.data(),
                        static_cast<int>(render_engine.width) * 3
                    );
                    spdlog::info("rendered image saved to {}", target_file);
                }
            }
            ImGui::EndPopup();
        }

        ImGui::EndTabItem();
    }
}

const char* solver_names[] = {
    "Forward Euler", "4-th Runge-Kutta", "Backward Euler", "Symplectic Euler"
};

void Toolbar::simulate_mode(Scene& scene)
{
    if (ImGui::BeginTabItem("Simulate")) {
        switch_mode(WorkingMode::SIMULATE, scene);

        static int current_solver_index = 0;
        ImGui::Combo("Kinetic Solver", &current_solver_index, solver_names, 4);
        switch (current_solver_index) {
        case 0: Object::step = forward_euler_step; break;
        case 1: Object::step = runge_kutta_step; break;
        case 2: Object::step = backward_euler_step; break;
        case 3: Object::step = symplectic_euler_step; break;
        default: Object::step = forward_euler_step; break;
        }
        float fps = 1.0f / time_step;
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth() * 0.8f);
        ImGui::SliderFloat(
            "Simulation FPS", &fps, 5.0f, 60.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp
        );
        time_step = 1.0f / fps;
        ImGui::Checkbox("Use BVH to accelerate collision", &Object::BVH_for_collision);
        if (ImGui::Button("Start")) {
            scene.start_simulation();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) {
            scene.stop_simulation();
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset")) {
            scene.reset_simulation();
        }

        scene_hierarchies(scene);
        Object* selected_object = scene.selected_object;
        if (scene.arrows.n_arrows() > 0)
            scene.arrows.clear();
        if (!scene.check_during_simulation() && selected_object != nullptr) {
            ImGui::SeparatorText("Physical Properties");
            ImGui::Text("Mass");
            ImGui::DragFloat(
                "mass", &(selected_object->mass), PHYSICS_UNIT, -FLOAT_INF, FLOAT_INF, "%.2f kg"
            );

            ImGui::Text("Velocity");
            ImGui::PushID("Velocity##");
            Vector3f& velocity = selected_object->velocity;
            xyz_drag(&velocity.x(), &velocity.y(), &velocity.z(), PHYSICS_UNIT, "%.2f m/s");
            ImGui::PopID();

            ImGui::Text("Force");
            ImGui::PushID("Force##");
            Vector3f& force = selected_object->force;
            xyz_drag(&force.x(), &force.y(), &force.z(), PHYSICS_UNIT, "%.2f N");
            ImGui::PopID();
        }
        if (selected_object) {
            scene.arrows.add_arrow(
                selected_object->center, selected_object->center + selected_object->velocity
            );
        }
        ImGui::EndTabItem();
    }
}

namespace {
void apply_columbina_style(TrailConfig& config)
{
    config.enabled                 = true;
    config.mode                    = TrailMode::Both;
    config.shader                  = TrailShaderPreset::Silk;
    config.blend                   = TrailBlendMode::Premultiplied;
    config.time_scale              = 1.0f;
    config.lifetime                = 1.2f;
    config.max_segments            = 96;
    config.width_head              = 0.44f;
    config.width_tail              = 0.10f;
    config.color_head              = Vector3f(0.92f, 0.98f, 1.00f);
    config.color_mid               = Vector3f(0.46f, 0.76f, 1.00f);
    config.color_tail              = Vector3f(0.24f, 0.38f, 0.90f);
    config.flow_speed              = 0.55f;
    config.uv_tiling               = 1.0f;
    config.noise_scale             = 2.0f;
    config.noise_strength          = 0.20f;
    config.dissolve                = 0.0f;
    config.glow_intensity          = 1.25f;
    config.global_alpha            = 0.88f;
    config.breath_speed            = 0.28f;
    config.life_power              = 1.6f;
    config.core_power              = 1.8f;
    config.edge_softness           = 0.65f;
    config.silk_strands            = 3;
    config.silk_wave               = 0.28f;
    config.spawn_radius            = 0.12f;
    config.particle_lifetime       = 0.40f;
    config.max_particles           = 512;
    config.emission_rate           = 18.0f;
    config.particle_size           = 0.015f;
    config.particle_size_end_scale = 0.20f;
    config.motion                  = TrailMotionPreset::None;
    config.drag                    = 1.6f;
    config.initial_speed           = 1.6f;
    config.spread_angle            = 6.0f;
    config.gravity                 = 9.8f;
    config.wind                    = Vector3f(1.0f, 0.0f, 0.0f);
    config.wind_strength           = 0.0f;
    config.vortex_strength         = 0.0f;
    config.vortex_radius           = 1.0f;
    config.smoke_enabled           = false;
    config.sparks_enabled          = false;
    config.moon_enabled            = true;
    config.spark_stretch           = 0.50f;
    config.spark_color_start       = Vector3f(0.92f, 0.98f, 1.00f);
    config.spark_color_end         = Vector3f(0.42f, 0.68f, 1.00f);
    config.moon_phase_anim         = true;
    config.moon_spacing            = 0.38f;
    config.moon_emission_rate      = 10.0f;
    config.moon_lifetime           = 1.15f;
    config.moon_size               = 0.12f;
    config.moon_size_end_scale     = 0.55f;
    config.moon_spawn_radius       = 0.06f;
    config.moon_initial_speed      = 0.08f;
    config.moon_drag               = 2.00f;
    config.moon_rise               = 0.04f;
    config.moon_spin               = 0.00f;
    config.moon_inner_offset       = 0.36f;
    config.moon_inner_radius       = 0.32f;
    config.moon_color_start        = Vector3f(0.95f, 0.99f, 1.00f);
    config.moon_color_end          = Vector3f(0.34f, 0.56f, 0.98f);
    config.burst_enabled           = false;
    config.burst_threshold         = 2.2f;
    config.burst_cooldown          = 0.75f;
    config.burst_count             = 12;
    config.burst_speed             = 2.4f;
    config.burst_size_mult         = 1.45f;
    config.burst_lifetime          = 0.38f;
    config.stencil_dedupe          = true;
    config.dark_background         = true;
}

void apply_fire_style(TrailConfig& config)
{
    config.mode                    = TrailMode::Both;
    config.shader                  = TrailShaderPreset::Fire;
    config.blend                   = TrailBlendMode::Additive;
    config.lifetime                = 1.0f;
    config.max_segments            = 64;
    config.width_head              = 0.25f;
    config.width_tail              = 0.02f;
    config.color_head              = Vector3f(0.30f, 0.80f, 1.00f);
    config.color_mid               = Vector3f(0.55f, 0.95f, 1.00f);
    config.color_tail              = Vector3f(0.10f, 0.15f, 0.60f);
    config.flow_speed              = 1.0f;
    config.uv_tiling               = 1.0f;
    config.noise_scale             = 2.0f;
    config.noise_strength          = 0.15f;
    config.dissolve                = 0.0f;
    config.glow_intensity          = 1.0f;
    config.global_alpha            = 1.0f;
    config.breath_speed            = 1.0f;
    config.life_power              = 2.0f;
    config.core_power              = 3.0f;
    config.edge_softness           = 0.35f;
    config.particle_lifetime       = 1.0f;
    config.emission_rate           = 60.0f;
    config.particle_size           = 0.08f;
    config.particle_size_end_scale = 0.25f;
    config.initial_speed           = 0.0f;
    config.spread_angle            = 30.0f;
    config.drag                    = 0.0f;
    config.spawn_radius            = 0.10f;
    config.motion                  = TrailMotionPreset::None;
    config.smoke_enabled           = true;
    config.sparks_enabled          = true;
    config.moon_enabled            = false;
    config.smoke_emission_rate     = 30.0f;
    config.smoke_lifetime          = 1.8f;
    config.smoke_size_start        = 0.15f;
    config.smoke_size_end          = 0.60f;
    config.smoke_rise              = 0.90f;
    config.smoke_drag              = 1.50f;
    config.smoke_spin              = 0.60f;
    config.smoke_color_start       = Vector3f(0.16f, 0.15f, 0.14f);
    config.smoke_color_end         = Vector3f(0.28f, 0.10f, 0.06f);
    config.spark_stretch           = 0.08f;
    config.spark_color_start       = Vector3f(1.00f, 0.85f, 0.35f);
    config.spark_color_end         = Vector3f(0.90f, 0.25f, 0.05f);
    config.burst_enabled           = false;
    config.stencil_dedupe          = true;
}

void apply_blade_style(TrailConfig& config)
{
    config.mode               = TrailMode::Ribbon;
    config.shader             = TrailShaderPreset::Blade;
    config.blend              = TrailBlendMode::Additive;
    config.lifetime           = 1.0f;
    config.max_segments       = 64;
    config.width_head         = 0.25f;
    config.width_tail         = 0.02f;
    config.color_head         = Vector3f(0.30f, 0.80f, 1.00f);
    config.color_mid          = Vector3f(0.55f, 0.95f, 1.00f);
    config.color_tail         = Vector3f(0.10f, 0.15f, 0.60f);
    config.flow_speed         = 1.0f;
    config.uv_tiling          = 1.0f;
    config.noise_scale        = 2.0f;
    config.noise_strength     = 0.15f;
    config.glow_intensity     = 1.0f;
    config.global_alpha       = 1.0f;
    config.breath_speed       = 1.0f;
    config.core_power         = 3.0f;
    config.edge_softness      = 0.35f;
    config.smoke_enabled      = false;
    config.sparks_enabled     = false;
    config.moon_enabled       = false;
    config.burst_enabled      = false;
    config.stencil_dedupe     = true;
}
} // namespace

void Toolbar::trail_mode(Scene& scene)
{
    (void)scene;
    if (!ImGui::BeginTabItem("Trail")) {
        return;
    }

    ImGui::PushID("Trail");
    TrailConfig& config = trail_config();

    ImGui::SeparatorText("Global");
    if (ImGui::Button("Columbina Style")) {
        apply_columbina_style(config);
    }
    ImGui::SameLine();
    if (ImGui::Button("Fire Style")) {
        apply_fire_style(config);
    }
    ImGui::SameLine();
    if (ImGui::Button("Blade Style")) {
        apply_blade_style(config);
    }
    ImGui::Checkbox("Enable", &config.enabled);
    int mode_index = static_cast<int>(config.mode);
    if (ImGui::Combo("Mode", &mode_index, "Off\0Ribbon\0Particle\0Both\0")) {
        config.mode = static_cast<TrailMode>(mode_index);
    }
    int shader_index = static_cast<int>(config.shader);
    if (ImGui::Combo(
            "Shader Preset", &shader_index, "Basic\0Energy\0Fire\0ParticleGlow\0Blade\0Silk\0"
        )) {
        config.shader = static_cast<TrailShaderPreset>(shader_index);
    }
    int blend_index = static_cast<int>(config.blend);
    if (ImGui::Combo("Blend", &blend_index, "Alpha\0Additive\0Premultiplied\0")) {
        config.blend = static_cast<TrailBlendMode>(blend_index);
    }
    ImGui::SliderFloat("Time Scale", &config.time_scale, 0.0f, 2.0f);
    ImGui::SliderFloat("Global Alpha", &config.global_alpha, 0.0f, 2.0f);

    ImGui::SeparatorText("Ribbon");
    ImGui::SliderFloat("Lifetime", &config.lifetime, 0.1f, 5.0f);
    ImGui::SliderFloat("Width Head", &config.width_head, 0.005f, 1.0f);
    ImGui::SliderFloat("Width Tail", &config.width_tail, 0.0f, 1.0f);
    ImGui::SliderInt("Max Segments", &config.max_segments, 4, 256);
    ImGui::SliderFloat("Flow Speed", &config.flow_speed, 0.0f, 5.0f);
    ImGui::ColorEdit3("Head Color", config.color_head.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Mid Color", config.color_mid.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Tail Color", config.color_tail.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::SliderFloat("Breath Speed", &config.breath_speed, 0.0f, 5.0f);
    ImGui::SliderFloat("Spark Glow", &config.glow_intensity, 0.0f, 3.0f);
    ImGui::SliderFloat("Stripe Tiling", &config.uv_tiling, 0.0f, 8.0f);
    ImGui::SliderInt("Silk Strands", &config.silk_strands, 1, 8);
    ImGui::SliderFloat("Silk Wave", &config.silk_wave, 0.0f, 1.0f);
    ImGui::Checkbox("Stencil Dedupe", &config.stencil_dedupe);

    ImGui::SeparatorText("Sparks (Additive)");
    ImGui::Checkbox("Enable Sparks", &config.sparks_enabled);
    ImGui::SliderFloat("Spawn Radius (shared)", &config.spawn_radius, 0.0f, 0.5f);
    ImGui::SliderFloat("Spark Lifetime", &config.particle_lifetime, 0.05f, 5.0f);
    ImGui::SliderInt("Max Particles", &config.max_particles, 16, 4'096);
    ImGui::SliderFloat("Spark Emission Rate", &config.emission_rate, 0.0f, 400.0f, "%.0f / s");
    ImGui::SliderFloat("Spark Size", &config.particle_size, 0.005f, 0.5f);
    ImGui::SliderFloat("Size End Scale", &config.particle_size_end_scale, 0.0f, 1.0f);
    ImGui::SliderFloat("Spark Stretch", &config.spark_stretch, 0.0f, 1.0f);
    ImGui::SliderFloat("Initial Speed", &config.initial_speed, 0.0f, 10.0f);
    ImGui::SliderFloat("Spread Angle", &config.spread_angle, 0.0f, 180.0f);
    ImGui::ColorEdit3("Spark Start", config.spark_color_start.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Spark End", config.spark_color_end.data(), ImGuiColorEditFlags_NoInputs);

    ImGui::SeparatorText("Smoke (Alpha)");
    ImGui::Checkbox("Enable Smoke", &config.smoke_enabled);
    ImGui::SliderFloat("Smoke Lifetime", &config.smoke_lifetime, 0.1f, 6.0f);
    ImGui::SliderFloat("Smoke Rate", &config.smoke_emission_rate, 0.0f, 200.0f, "%.0f / s");
    ImGui::SliderFloat("Smoke Size Start", &config.smoke_size_start, 0.01f, 1.0f);
    ImGui::SliderFloat("Smoke Size End", &config.smoke_size_end, 0.01f, 2.0f);
    ImGui::SliderFloat("Smoke Rise", &config.smoke_rise, 0.0f, 5.0f);
    ImGui::SliderFloat("Smoke Drag", &config.smoke_drag, 0.0f, 5.0f);
    ImGui::SliderFloat("Smoke Spin", &config.smoke_spin, 0.0f, 5.0f);
    ImGui::ColorEdit3("Smoke Start", config.smoke_color_start.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Smoke End", config.smoke_color_end.data(), ImGuiColorEditFlags_NoInputs);

    ImGui::SliderFloat("Life Power", &config.life_power, 0.5f, 6.0f);
    ImGui::SliderFloat("Drag", &config.drag, 0.0f, 5.0f);

    ImGui::SeparatorText("Crescent Moons (Additive)");
    ImGui::Checkbox("Enable Moons", &config.moon_enabled);
    ImGui::Checkbox("Moon Phase Anim", &config.moon_phase_anim);
    ImGui::SliderFloat("Moon Spacing", &config.moon_spacing, 0.08f, 1.5f);
    ImGui::SliderFloat("Moon Rate", &config.moon_emission_rate, 0.0f, 200.0f, "%.0f / s");
    ImGui::SliderFloat("Moon Lifetime", &config.moon_lifetime, 0.1f, 4.0f);
    ImGui::SliderFloat("Moon Size", &config.moon_size, 0.01f, 0.5f);
    ImGui::SliderFloat("Moon End Scale", &config.moon_size_end_scale, 0.0f, 1.0f);
    ImGui::SliderFloat("Moon Spawn Radius", &config.moon_spawn_radius, 0.0f, 1.0f);
    ImGui::SliderFloat("Moon Initial Speed", &config.moon_initial_speed, 0.0f, 5.0f);
    ImGui::SliderFloat("Moon Drag", &config.moon_drag, 0.0f, 5.0f);
    ImGui::SliderFloat("Moon Rise", &config.moon_rise, 0.0f, 2.0f);
    ImGui::SliderFloat("Moon Spin", &config.moon_spin, 0.0f, 5.0f);
    ImGui::SliderFloat("Moon Cut Offset", &config.moon_inner_offset, 0.05f, 0.6f);
    ImGui::SliderFloat("Moon Cut Radius", &config.moon_inner_radius, 0.05f, 0.6f);
    ImGui::ColorEdit3("Moon Start", config.moon_color_start.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Moon End", config.moon_color_end.data(), ImGuiColorEditFlags_NoInputs);

    ImGui::SeparatorText("Dash Burst");
    ImGui::Checkbox("Enable Burst", &config.burst_enabled);
    ImGui::SliderFloat("Burst Threshold", &config.burst_threshold, 0.1f, 10.0f);
    ImGui::SliderFloat("Burst Cooldown", &config.burst_cooldown, 0.05f, 3.0f);
    ImGui::SliderInt("Burst Count", &config.burst_count, 1, 64);
    ImGui::SliderFloat("Burst Speed", &config.burst_speed, 0.0f, 6.0f);
    ImGui::SliderFloat("Burst Size Mult", &config.burst_size_mult, 0.5f, 6.0f);
    ImGui::SliderFloat("Burst Lifetime", &config.burst_lifetime, 0.05f, 2.0f);

    ImGui::SeparatorText("Motion");
    int motion_index = static_cast<int>(config.motion);
    if (ImGui::Combo(
            "Motion Preset", &motion_index, "None\0Gravity\0Vortex\0Orbit\0Wind\0Uniform\0Swing\0"
        )) {
        config.motion = static_cast<TrailMotionPreset>(motion_index);
    }
    ImGui::SliderFloat("Gravity", &config.gravity, 0.0f, 30.0f);
    ImGui::DragFloat3("Wind", config.wind.data(), 0.05f, -1.0f, 1.0f);
    ImGui::SliderFloat("Wind Strength", &config.wind_strength, 0.0f, 10.0f);
    ImGui::SliderFloat("Vortex Strength", &config.vortex_strength, 0.0f, 10.0f);
    ImGui::SliderFloat("Vortex Radius", &config.vortex_radius, 0.05f, 5.0f);

    ImGui::SeparatorText("Shader / Debug");
    ImGui::SliderFloat("Dissolve", &config.dissolve, 0.0f, 1.0f);
    ImGui::SliderFloat("Noise Scale", &config.noise_scale, 0.1f, 10.0f);
    ImGui::SliderFloat("Noise Strength", &config.noise_strength, 0.0f, 1.0f);
    ImGui::ColorEdit3("Burn Color", config.burn_color.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::SliderFloat("Core Power", &config.core_power, 0.5f, 8.0f);
    ImGui::SliderFloat("Edge Softness", &config.edge_softness, 0.0f, 1.0f);
    ImGui::Checkbox("Test Quad", &config.show_test_quad);
    ImGui::SameLine();
    ImGui::Checkbox("Wireframe", &config.wireframe);
    ImGui::Checkbox("Dark Background", &config.dark_background);

    if (ImGui::Button("Reload Shaders")) {
        const bool ribbon_ok   = ribbon_trail().reload_shaders();
        const bool particle_ok = particle_trail().reload_shaders();
        const bool sandbox_ok  = trail_test_sandbox().reload_shaders();
        spdlog::info(
            "Trail shaders reloaded: ribbon={}, particle={}, sandbox={}", ribbon_ok, particle_ok,
            sandbox_ok
        );
    }

    ImGui::PopID();
    ImGui::EndTabItem();
}
