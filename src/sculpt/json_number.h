#pragma once

// Writing float parameters to JSON readably.
//
// json::Value numbers are doubles, and the double of a float such as 0.9045f is
// 0.904500007629..., which the writer would print in full. shortestDecimal() returns the
// double nearest to the shortest decimal that reads back as the same float, so brush
// files say 0.9045. Reading it back and narrowing to float gives the original float;
// the round-trip tests check that for every preset.

namespace cumadh::sculpt {

double shortestDecimal(float value);

} // namespace cumadh::sculpt
