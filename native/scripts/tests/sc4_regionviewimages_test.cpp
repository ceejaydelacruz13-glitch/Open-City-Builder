// The region view thumbnail's picture steps (sc4/RegionViewImages.h): the 4-point average, the opaque scan and the crop.
#include <cstdio>

#include "sc4/RegionViewImages.h"

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
#define CHECK_PIXEL(v, want) do { const std::uint32_t got_ = (v); if (got_ != (want)) { std::printf("FAIL line %d: %s = %08x, want %08x\n", __LINE__, #v, got_, static_cast<std::uint32_t>(want)); ++failures; } } while (0)

namespace {
struct Graphics final : sc4::IThumbnailBufferSource {
    int made = 0;
    bool CreateBuffer(cIGZBuffer** out) override {
        ++made;
        auto* buffer = new cGZBuffer();
        buffer->AddRef();
        *out = buffer;
        return true;
    }
};

cIGZBuffer* Image(int w, int h, const std::uint32_t* pixels, std::int32_t type = kBufferColorARGB8888) {
    auto* buffer = new cGZBuffer();
    buffer->AddRef();
    buffer->Init(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), cGZBufferColorType{type, type == 2 ? 8u : 32u});
    buffer->Lock(cIGZBuffer::kLockWrite);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) buffer->SetPixel(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), pixels[y * w + x]);
    buffer->Unlock(cIGZBuffer::kLockWrite);
    return buffer;
}

std::uint32_t Pixel(cIGZBuffer* buffer, int x, int y) {
    buffer->Lock(cIGZBuffer::kLockRead);
    const std::uint32_t pixel = buffer->GetPixel(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
    buffer->Unlock(cIGZBuffer::kLockRead);
    return pixel;
}
}  // namespace

int main() {
    Graphics graphics;
    // the average: per color byte (a + b + c + d) / 4, rounded only in the blue byte (+2), alpha always 0
    {
        const std::uint32_t a[2] = {0xff102030, 0x00ffffff}, b[2] = {0xff112131, 0x00ffffff}, c[2] = {0xff122232, 0x00ffffff},
                            d[2] = {0xff132333, 0x00000001};
        cIGZBuffer* images[4] = {Image(2, 1, a), Image(2, 1, b), Image(2, 1, c), Image(2, 1, d)};
        cIGZBuffer* average = sc4::SC4Make4PtAntialiasedImage(graphics, images);
        CHECK(average != nullptr && graphics.made == 1);
        if (average) {
            CHECK(average->GetColorType().type == kBufferColorARGB8888);
            CHECK(average->Width() == 2 && average->Height() == 1);
            CHECK_PIXEL(Pixel(average, 0, 0), 0x00112132);   // 0x46 -> 0x11, 0x86 -> 0x21, (0xc6 + 2) -> 0x32, alpha dropped
            CHECK_PIXEL(Pixel(average, 1, 0), 0x00bfbfc0);   // 3 x 0xff + 0 -> 0xbf; (3 x 0xff + 1 + 2) -> 0xc0
            average->Release();
        }
        for (cIGZBuffer* image : images) image->Release();
    }
    // the opaque scan: a pixel counts when its color bytes OR to more than 3; `top` is the first such row
    {
        const std::uint32_t pixels[3 * 4] = {
            0x00000003, 0x00030300, 0x00020102,   // OR 3, 3, 3: none (their sums are 3, 6, 5)
            0x00000000, 0x00000000, 0x00000000,
            0x00000000, 0x00000004, 0x00000000,   // the first one: row 2
            0x00400000, 0x00000000, 0x12000008,
        };
        cIGZBuffer* image = Image(3, 4, pixels);
        int top = -1;
        CHECK(sc4::SC4MarkRegionViewThumbnailOpaque(image, top));
        CHECK(top == 2);
        CHECK_PIXEL(Pixel(image, 1, 0), 0x00030300);
        CHECK_PIXEL(Pixel(image, 2, 0), 0x00020102);
        CHECK_PIXEL(Pixel(image, 1, 2), 0xff000004);
        CHECK_PIXEL(Pixel(image, 0, 3), 0xff400000);
        CHECK_PIXEL(Pixel(image, 2, 3), 0xff000008);
        image->Release();
        const std::uint32_t empty[4] = {0, 1, 2, 3};
        cIGZBuffer* blank = Image(2, 2, empty);
        top = -1;
        CHECK(sc4::SC4MarkRegionViewThumbnailOpaque(blank, top) && top == 0);
        blank->Release();
    }
    // the crop: a new buffer of the same color type with the rectangle's pixels; the whole area is the image itself
    {
        std::uint32_t pixels[4 * 4];
        for (int i = 0; i < 16; ++i) pixels[i] = 0xff000000u | static_cast<std::uint32_t>(i);
        cIGZBuffer* image = Image(4, 4, pixels);
        graphics.made = 0;
        cIGZBuffer* same = sc4::SC4CropImage(graphics, image, cRZRect{0, 0, 4, 4});
        CHECK(same == image && graphics.made == 0);
        if (same) same->Release();
        cIGZBuffer* cropped = sc4::SC4CropImage(graphics, image, cRZRect{0, 1, 4, 4});
        CHECK(cropped != nullptr && cropped != image && graphics.made == 1);
        if (cropped) {
            CHECK(cropped->Width() == 4 && cropped->Height() == 3);
            CHECK(cropped->GetColorType().type == kBufferColorARGB8888 && cropped->GetColorType().bitsPerPixel == 32);
            CHECK_PIXEL(Pixel(cropped, 0, 0), 0xff000004);
            CHECK_PIXEL(Pixel(cropped, 3, 2), 0xff00000f);
            cropped->Release();
        }
        image->Release();
    }
    if (failures == 0) std::printf("sc4_regionviewimages: all passed\n");
    return failures == 0 ? 0 : 1;
}
