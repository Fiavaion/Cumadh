#pragma once

// Paint layers to and from images and JSON (PRD M4 "Paint layers survive .cumadh save/load
// bit-exactly"; ARCHITECTURE §8 objects/<id>/paint/<channel>/<layer>.exr; ADR-019).
// This is the engine half: the io layer writes the images to files (ADR-015) and the
// .cumadh container (M6) stores them with the metadata; neither is in this slice.
//
// Images. A layer becomes one cumadh::Image per UDIM tile it has paint in: `side` x
// `side`, the stack's channels and sample type, tagged with its colour space, its
// unallocated tiles all zero. Reading an image back allocates exactly the tiles holding
// a sample whose bits are not zero, so the round trip gives the same content bit for bit
// (a float -0.0 is kept; ADR-015 says which files keep which bits: 8/16-bit PNG and
// float EXR do).
//
// Metadata (channelToJson), version 1:
//   { "format": "cumadh-paint-channel", "version": 1,
//     "channel": "diffuse", "size": 4096,
//     "pixel": "uint8" | "uint16" | "float32", "channels": 4, "colorSpace": "srgb" | "linear",
//     "nextLayerId": 3,
//     "layers": [ { "id": 1, "name": "Paint 1", "opacity": 1, "visible": true,
//                   "locked": false, "blend": "normal", "udims": [1001, 1002] }, ... ] }
// Layers bottom first; "udims" lists the images the layer has. Opacity is written as the
// shortest decimal that reads back as the same float.
//
// File names (paintLayerFile): paint/<channel>/layer<id>.<UDIM>.png for 8- and 16-bit
// stacks, .exr (32-bit float) for float ones: the formats that keep every bit.

#include "core/image/image.h"
#include "core/json/json.h"
#include "paint/channel_stack.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh::paint {

struct UdimImage {
    int udim = kFirstUdim;
    Image image;
};

// The layer's images, ascending by UDIM (none for an empty layer). Fails (with `error`)
// only if an image cannot be allocated.
std::optional<std::vector<UdimImage>> layerToImages(const ChannelStack& stack, const PaintLayer& layer,
                                                    std::string& error);
// Replaces `texels`' content by `images`. Fails, leaving `texels` unchanged, unless each
// image is side x side with the texture's channels and sample type and a valid, unique
// UDIM.
bool layerFromImages(TiledTexture& texels, std::span<const UdimImage> images, std::string& error);

json::Value channelToJson(const ChannelStack& stack);
// The stack the metadata describes, with its layers empty (their images are read next).
std::optional<ChannelStack> channelFromJson(const json::Value& document, std::string& error);
// The UDIM tiles the metadata lists for layer `id` (empty if none or unknown).
std::vector<int> layerUdims(const json::Value& document, uint32_t id);

// "paint/<channel>/layer<id>.<udim>.<png|exr>".
std::string paintLayerFile(const ChannelStack& stack, uint32_t layerId, int udim);

} // namespace cumadh::paint
