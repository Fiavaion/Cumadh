#pragma once

// Entry names and manifest helpers of the .cumadh format (v1, v2; project.h, ADR-020), shared by
// the writer and the reader. Internal to cumadh_io.

#include "core/json/json.h"
#include "core/scene/camera.h"
#include "paint/channel_stack.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cumadh::io::project {

inline constexpr std::string_view kFormatName = "cumadh-project";
inline constexpr std::string_view kManifestEntry = "manifest.json";
inline constexpr std::string_view kLightsEntry = "lights.json";

// The largest entry the reader accepts: JSON is small; blobs and images are bounded by
// what one level or image may hold (core Image and 32-bit counts allow about 4 GiB, and
// a 41 M-vertex level's offsets 0.5 GiB).
inline constexpr uint64_t kMaxJsonBytes = uint64_t{64} << 20;
inline constexpr uint64_t kMaxBlobBytes = uint64_t{8} << 30;

std::string objectDir(std::size_t object);
std::string baseEntry(std::size_t object);
std::string freezeEntry(std::size_t object, std::size_t level);
// Format v2: an Auto UV control mask ("protect", "attract", "seams" or "density") over the base's
// vertices.
std::string uvControlEntry(std::size_t object, std::string_view mask);
std::string detailEntry(std::size_t object, std::size_t level);
std::string layerEntry(std::size_t object, std::size_t level, uint32_t layer);
std::string materialEntry(std::size_t object);
std::string guidesEntry(std::size_t object);
std::string paintChannelEntry(std::size_t object, paint::PaintChannel channel);
std::string paintImageEntry(std::size_t object, const paint::ChannelStack& stack, uint32_t layer, int udim);

json::Value cameraToJson(const Camera& camera);
std::optional<Camera> cameraFromJson(const json::Value& value, std::string& error);

// Typed manifest fields; each sets `error` naming `key` when it is missing or wrong.
const json::Value* member(const json::Value& object, std::string_view key, std::string& error);
std::optional<std::string> stringField(const json::Value& object, std::string_view key, std::string& error);
std::optional<bool> boolField(const json::Value& object, std::string_view key, std::string& error);
// A whole number in [0, max].
std::optional<uint64_t> countField(const json::Value& object, std::string_view key, uint64_t max,
                                   std::string& error);
// A number that is a finite float.
std::optional<float> floatField(const json::Value& object, std::string_view key, std::string& error);

} // namespace cumadh::io::project
