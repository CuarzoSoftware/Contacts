// The photos of contacts: read to be shown, and made from a picture file.
#include <App/App.h>
#include <CZ/Ream/RCore.h>
#include <CZ/Ream/RDevice.h>
#include <CZ/Ream/RImage.h>
#include <CZ/skia/codec/SkCodec.h>
#include <CZ/skia/codec/SkEncodedOrigin.h>
#include <CZ/skia/core/SkBitmap.h>
#include <CZ/skia/core/SkCanvas.h>
#include <CZ/skia/core/SkData.h>
#include <CZ/skia/core/SkImage.h>
#include <CZ/skia/core/SkStream.h>
#include <CZ/skia/encode/SkJpegEncoder.h>
#include <drm_fourcc.h>
#include <algorithm>
#include <map>

using namespace CZ;

namespace CT::App
{

static constexpr int PhotoSize { 512 }; // Of new ones, in pixels

/// @p data decoded, its centered square (upright) @p size pixels wide at most. Empty if it isn't a picture.
static SkBitmap Decode(const std::string &data, int size) noexcept
{
    SkBitmap out;
    auto codec { SkCodec::MakeFromData(SkData::MakeWithoutCopy(data.data(), data.size())) };

    if (!codec)
        return out;

    // JPEGs can be decoded smaller than they are (a photo of a camera is huge)
    const SkISize whole { codec->dimensions() };

    if (whole.isEmpty() || int64_t(whole.width()) * whole.height() > 200'000'000)
        return out;

    const float wanted { std::min(1.f, float(size) / float(std::min(whole.width(), whole.height()))) };
    SkISize scaled { codec->getScaledDimensions(wanted) };

    if (std::min(scaled.width(), scaled.height()) < std::min(size, std::min(whole.width(), whole.height())))
        scaled = whole;

    SkBitmap full;

    if (!full.tryAllocPixels(SkImageInfo::Make(scaled, kRGBA_8888_SkColorType, kPremul_SkAlphaType)))
        return out;

    const auto result { codec->getPixels(full.info(), full.getPixels(), full.rowBytes()) };

    if (result != SkCodec::kSuccess && result != SkCodec::kIncompleteInput && result != SkCodec::kErrorInInput)
        return out;

    full.setImmutable();
    const SkEncodedOrigin origin { codec->getOrigin() };
    const bool turned { SkEncodedOriginSwapsWidthHeight(origin) };
    const SkISize upright { turned ? SkISize::Make(scaled.height(), scaled.width()) : scaled };
    const int side { std::min(upright.width(), upright.height()) }, to { std::min(side, size) };

    if (!out.tryAllocPixels(SkImageInfo::Make(to, to, kRGBA_8888_SkColorType, kPremul_SkAlphaType)))
        return {};

    SkCanvas canvas { out };
    canvas.clear(SK_ColorTRANSPARENT);
    canvas.scale(float(to) / float(side), float(to) / float(side));
    canvas.translate(float(side - upright.width()) / 2.f, float(side - upright.height()) / 2.f);
    canvas.concat(SkEncodedOriginToMatrix(origin, upright.width(), upright.height()));
    canvas.drawImage(full.asImage(), 0.f, 0.f, SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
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

    auto ream { RCore::Get() };

    if (!ream || !ream->mainDevice())
        return {};

    const auto &formats { ream->mainDevice()->textureFormats().formats() };
    const auto format { formats.find(DRM_FORMAT_ABGR8888) }; // RGBA in memory
    const SkBitmap bitmap { format == formats.end() ? SkBitmap {} : Decode(*c.photo.data, 256) };

    if (bitmap.isNull())
        return {};

    RPixelBufferInfo info {};
    info.pixels = static_cast<UInt8*>(bitmap.getPixels());
    info.stride = UInt32(bitmap.rowBytes());
    info.format = format->format();
    info.size = bitmap.dimensions();
    auto image { RImage::MakeFromPixels(info, *format) };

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
