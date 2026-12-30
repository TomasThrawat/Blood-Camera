#include <stdint.h>

// Android's Vulkan renderer owns and synchronizes its image uploads per frame.
// The camera app uses the regular Window.upload_image / replace_image path, not
// external texture leases, so these optional external-texture hooks are inert.
uint64_t blood_ui_gpu_fence(uint64_t host, uint64_t token) {
    (void)host;
    (void)token;
    return 0u;
}

uint64_t blood_ui_upload_external_pixels(
    uint64_t host,
    uint64_t slot,
    const uint8_t *pixels,
    uint64_t pixels_len,
    uint64_t width,
    uint64_t height,
    uint64_t row_bytes,
    uint64_t order) {
    (void)host;
    (void)slot;
    (void)pixels;
    (void)pixels_len;
    (void)width;
    (void)height;
    (void)row_bytes;
    (void)order;
    return 0u;
}

uint64_t blood_ui_clear_external_texture(uint64_t host, uint64_t slot) {
    (void)host;
    (void)slot;
    return 0u;
}
