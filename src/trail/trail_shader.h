#pragma once

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <Eigen/Core>
#include <spdlog/spdlog.h>

// Owns one compiled GLSL program and provides cached uniform setters.
// load() and reload() only replace the program after a successful build.
class TrailShader
{
public:

    TrailShader(std::string vertex_path, std::string fragment_path);
    ~TrailShader();

    TrailShader(const TrailShader&)            = delete;
    TrailShader& operator=(const TrailShader&) = delete;
    TrailShader(TrailShader&&)                 = delete;
    TrailShader& operator=(TrailShader&&)      = delete;

    bool load();
    bool reload();
    void use() const;

    bool set_uniform(const char* name, bool value) const;
    bool set_uniform(const char* name, int value) const;
    bool set_uniform(const char* name, float value) const;
    bool set_uniform(const char* name, const Eigen::Vector2f& value) const;
    bool set_uniform(const char* name, const Eigen::Vector3f& value) const;
    bool set_uniform(const char* name, const Eigen::Vector4f& value) const;
    bool set_uniform(const char* name, const Eigen::Matrix4f& value) const;

    unsigned int id() const { return program; }

    bool valid() const { return program != 0; }

private:

    bool build_program(unsigned int& out_program);
    bool read_source(const std::string& path, std::string& out_source) const;
    bool compile_stage(
        unsigned int stage, const std::string& source, const std::string& label,
        unsigned int& out_shader
    ) const;
    int  uniform_location(const char* name) const;
    void install_program(unsigned int new_program);

    std::shared_ptr<spdlog::logger>              logger;
    std::string                                  vertex_path;
    std::string                                  fragment_path;
    unsigned int                                 program = 0;
    mutable std::unordered_map<std::string, int> uniform_locations;
    mutable std::unordered_set<std::string>      missing_uniforms;
};
