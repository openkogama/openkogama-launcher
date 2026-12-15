#include "core/imageutil.h"
#include "core/resources.h"

#include <cairo.h>
#include <gdk/gdk.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

bool isAllowedFormat(std::string_view bytes) {
    if (bytes.size() < 12) return false;
    const auto *b = reinterpret_cast<const uint8_t *>(bytes.data());
    // PNG
    if (b[0] == 0x89 && b[1] == 0x50 && b[2] == 0x4E && b[3] == 0x47 &&
        b[4] == 0x0D && b[5] == 0x0A && b[6] == 0x1A && b[7] == 0x0A) {
        return true;
    }
    // JPEG
    if (b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) {
        return true;
    }
    // WebP (RIFF....WEBP)
    if (b[0] == 'R' && b[1] == 'I' && b[2] == 'F' && b[3] == 'F' &&
        b[8] == 'W' && b[9] == 'E' && b[10] == 'B' && b[11] == 'P') {
        return true;
    }
    return false;
}

struct SizeGuard {
    int maxDim = 4096;
    int downscaleMax = 1024;
    bool rejected = false;
};

void onSizePrepared(GdkPixbufLoader *loader, gint width, gint height, gpointer userData) {
    auto *g = static_cast<SizeGuard *>(userData);
    if (width <= 0 || height <= 0 || width > g->maxDim || height > g->maxDim) {
        g->rejected = true;
        return;
    }
    if (g->downscaleMax > 0 && (width > g->downscaleMax || height > g->downscaleMax)) {
        double scale = std::min(static_cast<double>(g->downscaleMax) / width,
                                static_cast<double>(g->downscaleMax) / height);
        int nw = std::max(1, static_cast<int>(std::lround(width * scale)));
        int nh = std::max(1, static_cast<int>(std::lround(height * scale)));
        gdk_pixbuf_loader_set_size(loader, nw, nh);
    }
}

PixbufPtr surfaceToPixbuf(cairo_surface_t *surface, int width, int height) {
    cairo_surface_flush(surface);
    GdkPixbuf *pb = gdk_pixbuf_get_from_surface(surface, 0, 0, width, height);
    return PixbufPtr(pb);
}

} // namespace

namespace ImageUtil {

PixbufPtr decodeValidated(std::string_view bytes, int maxDim, int downscaleMax) {
    if (!isAllowedFormat(bytes)) return nullptr;
    GdkPixbufLoader *loader = gdk_pixbuf_loader_new();
    SizeGuard guard{maxDim, downscaleMax, false};
    g_signal_connect(loader, "size-prepared", G_CALLBACK(onSizePrepared), &guard);

    GError *err = nullptr;
    gboolean ok = gdk_pixbuf_loader_write(
        loader, reinterpret_cast<const guchar *>(bytes.data()), bytes.size(), &err);
    if (err) { g_error_free(err); err = nullptr; }

    gboolean closed = gdk_pixbuf_loader_close(loader, &err);
    if (err) { g_error_free(err); err = nullptr; }

    PixbufPtr result;
    if (ok && closed && !guard.rejected) {
        if (GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(loader)) {
            result = refPixbuf(pb);
        }
    }
    g_object_unref(loader);
    return result;
}

PixbufPtr decodeAny(std::string_view bytes, int targetW, int targetH) {
    if (bytes.empty()) return nullptr;
    GdkPixbufLoader *loader = gdk_pixbuf_loader_new();
    if (targetW > 0 && targetH > 0) {
        gdk_pixbuf_loader_set_size(loader, targetW, targetH);
    }
    GError *err = nullptr;
    gboolean ok = gdk_pixbuf_loader_write(
        loader, reinterpret_cast<const guchar *>(bytes.data()), bytes.size(), &err);
    if (err) { g_error_free(err); err = nullptr; }
    gboolean closed = gdk_pixbuf_loader_close(loader, &err);
    if (err) { g_error_free(err); err = nullptr; }

    PixbufPtr result;
    if (ok && closed) {
        if (GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(loader)) {
            result = refPixbuf(pb);
        }
    }
    g_object_unref(loader);
    return result;
}

PixbufPtr fromResource(std::string_view resourcePath, int width, int height, bool tintLight) {
    auto data = Resources::get(resourcePath);
    if (!data) return nullptr;
    std::string_view sv(reinterpret_cast<const char *>(data->data()), data->size());
    PixbufPtr pb = decodeAny(sv, width, height);
    if (!pb) return nullptr;

    if (width > 0 && height > 0 &&
        (gdk_pixbuf_get_width(pb.get()) != width || gdk_pixbuf_get_height(pb.get()) != height)) {
        pb.reset(gdk_pixbuf_scale_simple(pb.get(), width, height, GDK_INTERP_BILINEAR));
    }

    if (tintLight && pb) {
        PixbufPtr rgba(gdk_pixbuf_add_alpha(pb.get(), FALSE, 0, 0, 0));
        int w = gdk_pixbuf_get_width(rgba.get());
        int h = gdk_pixbuf_get_height(rgba.get());
        int stride = gdk_pixbuf_get_rowstride(rgba.get());
        guchar *pixels = gdk_pixbuf_get_pixels(rgba.get());
        for (int y = 0; y < h; ++y) {
            guchar *row = pixels + y * stride;
            for (int x = 0; x < w; ++x) {
                row[x * 4 + 0] = 0x3C;
                row[x * 4 + 1] = 0x3C;
                row[x * 4 + 2] = 0x3C;
            }
        }
        pb = std::move(rgba);
    }
    return pb;
}

PixbufPtr fromRgba(const std::vector<uint8_t> &rgba, int width, int height) {
    if (width <= 0 || height <= 0 || rgba.size() < static_cast<size_t>(width) * height * 4) {
        return nullptr;
    }
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, width, height);
    if (!pb) return nullptr;
    int stride = gdk_pixbuf_get_rowstride(pb);
    guchar *dst = gdk_pixbuf_get_pixels(pb);
    for (int y = 0; y < height; ++y) {
        std::memcpy(dst + y * stride, rgba.data() + static_cast<size_t>(y) * width * 4,
                    static_cast<size_t>(width) * 4);
    }
    return PixbufPtr(pb);
}

std::string encodePng(GdkPixbuf *pixbuf) {
    if (!pixbuf) return {};
    gchar *buf = nullptr;
    gsize len = 0;
    GError *err = nullptr;
    gboolean ok = gdk_pixbuf_save_to_buffer(pixbuf, &buf, &len, "png", &err, nullptr);
    if (err) g_error_free(err);
    std::string out;
    if (ok && buf) out.assign(buf, len);
    g_free(buf);
    return out;
}

std::string encodeJpeg(GdkPixbuf *pixbuf, int quality) {
    if (!pixbuf) return {};
    // JPEG does not support alpha; flatten onto black if needed
    PixbufPtr rgb;
    GdkPixbuf *src = pixbuf;
    if (gdk_pixbuf_get_has_alpha(pixbuf)) {
        int w = gdk_pixbuf_get_width(pixbuf);
        int h = gdk_pixbuf_get_height(pixbuf);
        rgb.reset(gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, w, h));
        gdk_pixbuf_fill(rgb.get(), 0x000000FF);
        gdk_pixbuf_composite(pixbuf, rgb.get(), 0, 0, w, h, 0, 0, 1.0, 1.0, GDK_INTERP_NEAREST, 255);
        src = rgb.get();
    }
    std::string q = std::to_string(std::clamp(quality, 1, 100));
    gchar *buf = nullptr;
    gsize len = 0;
    GError *err = nullptr;
    gboolean ok = gdk_pixbuf_save_to_buffer(src, &buf, &len, "jpeg", &err, "quality", q.c_str(), nullptr);
    if (err) g_error_free(err);
    std::string out;
    if (ok && buf) out.assign(buf, len);
    g_free(buf);
    return out;
}

PixbufPtr coverScale(GdkPixbuf *src, int width, int height) {
    if (!src || width <= 0 || height <= 0) return nullptr;
    int sw = gdk_pixbuf_get_width(src);
    int sh = gdk_pixbuf_get_height(src);
    if (sw <= 0 || sh <= 0) return nullptr;

    double scale = std::max(static_cast<double>(width) / sw, static_cast<double>(height) / sh);
    int nw = std::max(width, static_cast<int>(std::lround(sw * scale)));
    int nh = std::max(height, static_cast<int>(std::lround(sh * scale)));
    PixbufPtr scaled(gdk_pixbuf_scale_simple(src, nw, nh, GDK_INTERP_BILINEAR));
    if (!scaled) return nullptr;

    int ox = std::max(0, (nw - width) / 2);
    int oy = std::max(0, (nh - height) / 2);
    GdkPixbuf *sub = gdk_pixbuf_new_subpixbuf(scaled.get(), ox, oy, width, height);
    PixbufPtr copy(gdk_pixbuf_copy(sub));
    g_object_unref(sub);
    return copy;
}

PixbufPtr backdrop(int width, int height, bool dark) {
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t *cr = cairo_create(surface);
    if (dark) {
        cairo_set_source_rgb(cr, 0x3C / 255.0, 0x3C / 255.0, 0x3C / 255.0);
    } else {
        cairo_set_source_rgb(cr, 0xF3 / 255.0, 0xF3 / 255.0, 0xF3 / 255.0);
    }
    cairo_paint(cr);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, dark ? (46.0 / 255.0) : (15.0 / 255.0));
    cairo_paint(cr);
    cairo_destroy(cr);
    PixbufPtr out = surfaceToPixbuf(surface, width, height);
    cairo_surface_destroy(surface);
    return out;
}

PixbufPtr placeholder(int width, int height, bool dark) {
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t *cr = cairo_create(surface);
    if (dark) {
        cairo_set_source_rgb(cr, 0x3C / 255.0, 0x3C / 255.0, 0x3C / 255.0);
    } else {
        cairo_set_source_rgb(cr, 0xF3 / 255.0, 0xF3 / 255.0, 0xF3 / 255.0);
    }
    cairo_paint(cr);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, dark ? (46.0 / 255.0) : (15.0 / 255.0));
    cairo_paint(cr);

    double scale = std::min(width, height) * 0.4 / 24.0;
    cairo_translate(cr, (width - 24.0 * scale) / 2.0, (height - 24.0 * scale) / 2.0);
    cairo_scale(cr, scale, scale);

    if (dark) {
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 77.0 / 255.0);
    } else {
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 64.0 / 255.0);
    }
    cairo_set_line_width(cr, 1.6);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);

    cairo_move_to(cr, 12, 3);
    cairo_line_to(cr, 3, 7.5);
    cairo_line_to(cr, 3, 16.5);
    cairo_line_to(cr, 12, 21);
    cairo_line_to(cr, 21, 16.5);
    cairo_line_to(cr, 21, 7.5);
    cairo_close_path(cr);
    cairo_move_to(cr, 3, 7.5);
    cairo_line_to(cr, 12, 12);
    cairo_line_to(cr, 21, 7.5);
    cairo_move_to(cr, 12, 12);
    cairo_line_to(cr, 12, 21);
    cairo_stroke(cr);

    cairo_destroy(cr);
    PixbufPtr out = surfaceToPixbuf(surface, width, height);
    cairo_surface_destroy(surface);
    return out;
}

PixbufPtr compositeOverBackdrop(GdkPixbuf *fg, int width, int height, bool dark) {
    PixbufPtr bg = backdrop(width, height, dark);
    if (!fg || !bg) return bg;
    int fw = gdk_pixbuf_get_width(fg);
    int fh = gdk_pixbuf_get_height(fg);
    double scale = std::min(static_cast<double>(width) / fw, static_cast<double>(height) / fh);
    int dw = std::max(1, static_cast<int>(std::lround(fw * scale)));
    int dh = std::max(1, static_cast<int>(std::lround(fh * scale)));
    int ox = (width - dw) / 2;
    int oy = (height - dh) / 2;
    gdk_pixbuf_composite(fg, bg.get(), ox, oy, dw, dh, ox, oy, scale, scale, GDK_INTERP_BILINEAR, 255);
    return bg;
}

std::string normalizeServerThumbnail(std::string_view rawBytes) {
    constexpr size_t DownloadLimit = 2 * 1024 * 1024;
    constexpr size_t ThumbnailLimit = 256 * 1024;
    if (rawBytes.empty() || rawBytes.size() > DownloadLimit) return {};
    PixbufPtr decoded = decodeValidated(rawBytes, 4096, 1024);
    if (!decoded) return {};
    PixbufPtr cropped = coverScale(decoded.get(), 400, 160);
    if (!cropped) return {};
    std::string png = encodePng(cropped.get());
    if (png.empty() || png.size() > ThumbnailLimit) return {};
    return png;
}

} // namespace ImageUtil
