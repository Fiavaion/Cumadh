#include "core/mesh/tangents.h"

#include <mutex>
#include <utility>

namespace cumadh {
namespace {

std::mutex g_generatorMutex;
std::shared_ptr<const TangentGenerator> g_generator;

} // namespace

std::shared_ptr<const TangentGenerator> tangentGenerator() {
    const std::lock_guard lock(g_generatorMutex);
    return g_generator;
}

void setTangentGenerator(std::shared_ptr<const TangentGenerator> generator) {
    const std::lock_guard lock(g_generatorMutex);
    g_generator = std::move(generator);
}

} // namespace cumadh
