// The material textures' image cache (core/image/image_cache.h; M4 review F6): least
// recently used images go first once the budget is passed, and never one that something
// still holds.

#include "core/image/image_cache.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

using namespace cumadh;

namespace {

std::shared_ptr<const Image> image(int side) {
    std::string error;
    return std::make_shared<const Image>(*Image::create(side, side, 4, PixelType::UInt8, error));
}

} // namespace

TEST_CASE("The image cache evicts the least recently used images past its budget", "[image][cache]") {
    const uint64_t one = ImageCache::imageBytes(*image(64)); // 16 KB
    ImageCache cache(3 * one);
    cache.insert("a", image(64));
    cache.insert("b", image(64));
    cache.insert("c", image(64));
    CHECK(cache.bytes() == 3 * one);
    CHECK(cache.find("a") != nullptr); // a is now newer than b
    cache.insert("d", image(64));
    CHECK(cache.size() == 3);
    CHECK_FALSE(cache.contains("b")); // the least recently used
    CHECK(cache.contains("a"));
    CHECK(cache.bytes() == 3 * one);
    cache.insert("d", image(32)); // replacing an entry counts its new size
    CHECK(cache.bytes() == 2 * one + one / 4);
    cache.clear();
    CHECK(cache.bytes() == 0);
    CHECK(cache.find("a") == nullptr);
}

TEST_CASE("The image cache keeps images something still holds whatever the budget", "[image][cache]") {
    const uint64_t one = ImageCache::imageBytes(*image(64));
    ImageCache cache(one);
    cache.insert("shown", image(64));
    const std::shared_ptr<const Image> held = cache.find("shown"); // a material binding holds it
    cache.insert("other", image(64));
    CHECK(cache.contains("shown"));
    CHECK_FALSE(cache.contains("other")); // the only one nobody holds
    cache.insert("big", image(128));
    CHECK(cache.contains("shown"));
    CHECK(cache.bytes() == one); // "big" went at once: over budget and held by nothing else
    cache.trim();
    CHECK(cache.contains("shown"));
}
