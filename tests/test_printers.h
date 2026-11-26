#pragma once

// Teaches Catch2 how to print Cumadh types, so a failed CHECK shows the values
// ("{1, 0.5}") instead of "{?}".

#include "core/math/vec.h"

#include <catch2/catch_tostring.hpp>

#include <string>

template <>
struct Catch::StringMaker<cumadh::Vec2> {
    static std::string convert(const cumadh::Vec2& v) {
        return "{" + StringMaker<float>::convert(v.x) + ", " + StringMaker<float>::convert(v.y) + "}";
    }
};

template <>
struct Catch::StringMaker<cumadh::Vec3> {
    static std::string convert(const cumadh::Vec3& v) {
        return "{" + StringMaker<float>::convert(v.x) + ", " + StringMaker<float>::convert(v.y) + ", " +
               StringMaker<float>::convert(v.z) + "}";
    }
};
