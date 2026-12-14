#include "trail_texture.h"

#include "../platform/gl.hpp"
#include <stb/stb_image.h>

#include "../utils/logger.h"

TrailTexture::~TrailTexture()
{
    if (texture != 0)
        glDeleteTextures(1, &texture);
}

bool TrailTexture::load(const std::string& path, bool repeat)
{
    const auto logger = get_logger("Trail Texture");

    int width           = 0;
    int height          = 0;
    int source_channels = 0;

    stbi_set_flip_vertically_on_load(true);
    unsigned char* pixels = stbi_load(path.c_str(), &width, &height, &source_channels, 4);
    stbi_set_flip_vertically_on_load(false);

    if (pixels == nullptr) {
        logger->error("Failed to load trail texture '{}': {}", path, stbi_failure_reason());
        return false;
    }

    if (texture == 0)
        glGenTextures(1, &texture);

    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);

    stbi_image_free(pixels);

    logger->info(
        "Loaded trail texture '{}' ({}x{}, source channels: {})", path, width, height,
        source_channels
    );
    return true;
}

void TrailTexture::bind(int unit) const
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
}
