#pragma once

#include "core/imageutil.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace ModelPreview {

struct ImageBuffer {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba; // tightly packed RGBA8
    bool empty() const { return width <= 0 || height <= 0 || rgba.empty(); }
};

int cubeCount(std::string_view file);
bool hasScale(std::string_view file);
float scale(std::string_view file);

ImageBuffer renderRgba(std::string_view file, int width, int height);
ImageBuffer renderAvatarRgba(std::string_view avatarJson, int width, int height);

PixbufPtr render(std::string_view file, int width, int height);
PixbufPtr renderAvatar(std::string_view avatarJson, int width, int height);

} // namespace ModelPreview
