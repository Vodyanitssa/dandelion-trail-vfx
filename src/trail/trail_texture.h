#pragma once

#include <string>

// Owns one 2D texture loaded from disk with RGBA8 storage and mipmaps.
class TrailTexture
{
public:

    TrailTexture() = default;
    ~TrailTexture();

    TrailTexture(const TrailTexture&)            = delete;
    TrailTexture& operator=(const TrailTexture&) = delete;
    TrailTexture(TrailTexture&&)                 = delete;
    TrailTexture& operator=(TrailTexture&&)      = delete;

    bool load(const std::string& path, bool repeat = false);
    void bind(int unit) const;

    unsigned int id() const { return texture; }

    bool valid() const { return texture != 0; }

private:

    unsigned int texture = 0;
};
