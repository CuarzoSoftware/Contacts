// The photos of contacts: read to be shown, and made from a picture file.
#include <App/App.h>
#include <CZ/AK/AKPicture.h>
#include <CZ/Ream/RImage.h>
#include <CZ/skia/core/SkBitmap.h>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkData.h>
#include <CZ/skia/core/SkImage.h>
#include <CZ/skia/core/SkStream.h>
#include <CZ/skia/encode/SkJpegEncoder.h>
#include <algorithm>
#include <map>

using namespace CZ;

namespace CT::App
{

static constexpr int PhotoSize { 512 }; // Of new ones, in pixels

/// @p data decoded, its centered square (upright) @p size pixels wide at most. Empty if it isn't a picture.
static SkBitmap Decode(const std::string &data, int size) noexcept
{
    const SkBitmap full { AKPicture::Decode(SkData::MakeWithoutCopy(data.data(), data.size()),
        [size](SkISize whole){ return AKPicture::Covering(whole, SkISize::Make(size, size)); }) };
    const int side { std::min({ full.width(), full.height(), size }) };
    SkBitmap out;

    if (full.isNull() || !out.tryAllocPixels(full.info().makeWH(side, side)) ||
        !full.readPixels(out.pixmap(), (full.width() - side) / 2, (full.height() - side) / 2))
        return {};

    return out;
}

std::shared_ptr<RImage> PhotoImage(const Contact &c) noexcept
{
    if (!c.photo)
        return {};

    // Shared by what shows the same one
    static std::map<const std::string*, std::pair<std::weak_ptr<const std::string>, std::weak_ptr<RImage>>> images;
    std::erase_if(images, [](const auto &i){ return i.second.first.expired() || i.second.second.expired(); });

    if (const auto it { images.find(c.photo.data.get()) }; it != images.end())
        if (auto image { it->second.second.lock() })
            return image;

    auto image { AKPicture::MakeImage(Decode(*c.photo.data, 256)) };

    if (image)
        images[c.photo.data.get()] = { c.photo.data, image };

    return image;
}

std::string MakePhoto(const std::filesystem::path &path) noexcept
{
    const SkBitmap bitmap { Decode(ReadFile(path), PhotoSize) };

    if (bitmap.isNull())
        return {};

    // JPEGs have no transparency
    SkBitmap opaque;

    if (!opaque.tryAllocPixels(bitmap.info().makeAlphaType(kOpaque_SkAlphaType)))
        return {};

    SkCanvas canvas { opaque };
    canvas.clear(SK_ColorWHITE);
    canvas.drawImage(bitmap.asImage(), 0.f, 0.f);

    SkDynamicMemoryWStream stream;
    SkJpegEncoder::Options options;
    options.fQuality = 85;

    if (!SkJpegEncoder::Encode(&stream, opaque.pixmap(), options))
        return {};

    const auto data { stream.detachAsData() };
    return { static_cast<const char*>(data->data()), data->size() };
}

}
