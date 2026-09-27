#pragma once

// Teaches Catch2 how to print Cré types, so a failed CHECK shows the values
// ("{1, 0.5}") instead of "{?}".

#include "core/math/vec.h"

#include <catch2/catch_tostring.hpp>

#include <string>

template <>
struct Catch::StringMaker<cre::Vec2> {
    static std::string convert(const cre::Vec2& v) {
        return "{" + StringMaker<float>::convert(v.x) + ", " + StringMaker<float>::convert(v.y) + "}";
    }
};

template <>
struct Catch::StringMaker<cre::Vec3> {
    static std::string convert(const cre::Vec3& v) {
        return "{" + StringMaker<float>::convert(v.x) + ", " + StringMaker<float>::convert(v.y) + ", " +
               StringMaker<float>::convert(v.z) + "}";
    }
};
