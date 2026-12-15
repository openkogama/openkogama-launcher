#pragma once

#include <gdk-pixbuf/gdk-pixbuf.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct PixbufDeleter {
    void operator()(GdkPixbuf *p) const {
        if (p) g_object_unref(p);
    }
};
using PixbufPtr = std::unique_ptr<GdkPixbuf, PixbufDeleter>;

inline PixbufPtr refPixbuf(GdkPixbuf *p) {
    if (p) g_object_ref(p);
    return PixbufPtr(p);
}

namespace ImageUtil {

// Validates PNG, JPEG, or WebP magic bytes and rejects dimensions > maxDim.
PixbufPtr decodeValidated(std::string_view bytes, int maxDim = 4096, int downscaleMax = 1024);

// Decodes any image supported by GdkPixbuf without format restriction.
PixbufPtr decodeAny(std::string_view bytes, int targetW = -1, int targetH = -1);

// Load an embedded resource (PNG/SVG) at optional size, optionally tinting dark/light icons.
PixbufPtr fromResource(std::string_view resourcePath, int width = -1, int height = -1, bool tintLight = false);

// Create a GdkPixbuf from tightly packed RGBA8 pixels (rowstride = w * 4).
PixbufPtr fromRgba(const std::vector<uint8_t> &rgba, int width, int height);

// Encode pixbuf to PNG or JPEG bytes.
std::string encodePng(GdkPixbuf *pixbuf);
std::string encodeJpeg(GdkPixbuf *pixbuf, int quality = 80);

// Center-crop scale to exact (width, height) keeping aspect ratio by expanding.
PixbufPtr coverScale(GdkPixbuf *src, int width, int height);

// Backdrop & isometric wireframe cube placeholder (matches TileGrid).
PixbufPtr backdrop(int width, int height, bool dark);
PixbufPtr placeholder(int width, int height, bool dark);

// Composite a transparent foreground (e.g. 3D preview) over the standard tile backdrop.
PixbufPtr compositeOverBackdrop(GdkPixbuf *fg, int width, int height, bool dark);

// Normalize a remote server thumbnail: PNG/JPEG/WebP, <= 2 MiB, <= 4096px, cropped to 400x160 PNG <= 256 KiB.
std::string normalizeServerThumbnail(std::string_view rawBytes);

} // namespace ImageUtil
