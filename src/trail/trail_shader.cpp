#include "trail_shader.h"

#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <glad/glad.h>

#include "../utils/logger.h"

namespace {
std::string shader_log(unsigned int shader)
{
    int length = 0;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    if (length <= 0)
        return {};
    std::string log(static_cast<std::size_t>(length), '\0');
    glGetShaderInfoLog(shader, length, nullptr, log.data());
    while (!log.empty() && (log.back() == '\0' || log.back() == '\n')) log.pop_back();
    return log;
}

std::string program_log(unsigned int program)
{
    int length = 0;
    glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    if (length <= 0)
        return {};
    std::string log(static_cast<std::size_t>(length), '\0');
    glGetProgramInfoLog(program, length, nullptr, log.data());
    while (!log.empty() && (log.back() == '\0' || log.back() == '\n')) log.pop_back();
    return log;
}
} // namespace

TrailShader::TrailShader(std::string vertex_path, std::string fragment_path) :
    logger(get_logger("Trail Shader")), vertex_path(std::move(vertex_path)),
    fragment_path(std::move(fragment_path))
{
}

TrailShader::~TrailShader()
{
    if (program != 0)
        glDeleteProgram(program);
}

bool TrailShader::load()
{
    unsigned int new_program = 0;
    if (!build_program(new_program)) {
        logger->error("Failed to load trail shader: {} + {}", vertex_path, fragment_path);
        return false;
    }

    install_program(new_program);
    logger->info("Loaded trail shader: {} + {} (program {})", vertex_path, fragment_path, program);
    return true;
}

bool TrailShader::reload()
{
    unsigned int new_program = 0;
    if (!build_program(new_program)) {
        logger->error(
            "Trail shader reload failed, keeping previous program {}: {} + {}", program,
            vertex_path, fragment_path
        );
        return false;
    }

    const unsigned int old_program = program;
    install_program(new_program);
    logger->info(
        "Reloaded trail shader: {} + {} (program {} -> {})", vertex_path, fragment_path,
        old_program, program
    );
    return true;
}

void TrailShader::use() const
{
    if (program != 0)
        glUseProgram(program);
}

bool TrailShader::set_uniform(const char* name, bool value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniform1i(location, value ? 1 : 0);
    return true;
}

bool TrailShader::set_uniform(const char* name, int value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniform1i(location, value);
    return true;
}

bool TrailShader::set_uniform(const char* name, float value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniform1f(location, value);
    return true;
}

bool TrailShader::set_uniform(const char* name, const Eigen::Vector2f& value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniform2f(location, value.x(), value.y());
    return true;
}

bool TrailShader::set_uniform(const char* name, const Eigen::Vector3f& value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniform3f(location, value.x(), value.y(), value.z());
    return true;
}

bool TrailShader::set_uniform(const char* name, const Eigen::Vector4f& value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniform4f(location, value.x(), value.y(), value.z(), value.w());
    return true;
}

bool TrailShader::set_uniform(const char* name, const Eigen::Matrix4f& value) const
{
    const int location = uniform_location(name);
    if (location == -1)
        return false;
    glUniformMatrix4fv(location, 1, GL_FALSE, value.data());
    return true;
}

bool TrailShader::build_program(unsigned int& out_program)
{
    out_program = 0;

    std::string vertex_source;
    std::string fragment_source;
    if (!read_source(vertex_path, vertex_source) || !read_source(fragment_path, fragment_source))
        return false;

    unsigned int vertex_shader = 0;
    if (!compile_stage(GL_VERTEX_SHADER, vertex_source, vertex_path, vertex_shader))
        return false;

    unsigned int fragment_shader = 0;
    if (!compile_stage(GL_FRAGMENT_SHADER, fragment_source, fragment_path, fragment_shader)) {
        glDeleteShader(vertex_shader);
        return false;
    }

    unsigned int program_id = glCreateProgram();
    glAttachShader(program_id, vertex_shader);
    glAttachShader(program_id, fragment_shader);
    glLinkProgram(program_id);

    int success = GL_FALSE;
    glGetProgramiv(program_id, GL_LINK_STATUS, &success);
    if (!success) {
        logger->error(
            "Trail shader link failed: {} + {}\n{}", vertex_path, fragment_path,
            program_log(program_id)
        );
        glDeleteProgram(program_id);
        glDeleteShader(vertex_shader);
        glDeleteShader(fragment_shader);
        return false;
    }

    glDetachShader(program_id, vertex_shader);
    glDetachShader(program_id, fragment_shader);
    glDeleteShader(vertex_shader);
    glDeleteShader(fragment_shader);

    out_program = program_id;
    return true;
}

bool TrailShader::read_source(const std::string& path, std::string& out_source) const
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        logger->error("Trail shader file could not be opened: {}", path);
        return false;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    out_source = buffer.str();
    if (out_source.empty()) {
        logger->error("Trail shader file is empty: {}", path);
        return false;
    }

    return true;
}

bool TrailShader::compile_stage(
    unsigned int stage, const std::string& source, const std::string& label,
    unsigned int& out_shader
) const
{
    out_shader = glCreateShader(stage);
    if (out_shader == 0) {
        logger->error("Trail shader object could not be created: {}", label);
        return false;
    }

    const char* source_code = source.c_str();
    glShaderSource(out_shader, 1, &source_code, nullptr);
    glCompileShader(out_shader);

    int success = GL_FALSE;
    glGetShaderiv(out_shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        logger->error("Trail shader compilation failed: {}\n{}", label, shader_log(out_shader));
        glDeleteShader(out_shader);
        out_shader = 0;
        return false;
    }

    return true;
}

int TrailShader::uniform_location(const char* name) const
{
    if (program == 0)
        return -1;

    const auto cached = uniform_locations.find(name);
    if (cached != uniform_locations.end())
        return cached->second;

    const int location = glGetUniformLocation(program, name);
    uniform_locations.emplace(name, location);
    if (location == -1 && missing_uniforms.insert(name).second) {
        logger->debug("Trail shader uniform not found: '{}' (program {})", name, program);
    }
    return location;
}

void TrailShader::install_program(unsigned int new_program)
{
    if (program != 0)
        glDeleteProgram(program);
    program = new_program;
    uniform_locations.clear();
    missing_uniforms.clear();
}
