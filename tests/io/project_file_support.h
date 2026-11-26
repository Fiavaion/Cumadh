#pragma once

// Helpers for tests that write, damage and reopen .cumadh files (io/project, ADR-020):
// reading and writing raw bytes, rewriting an archive with some entries replaced or left
// out, the manifest as JSON, a saved test project, and checking a refusal's message.

#include "io/project/project.h"
#include "io/project/zip_archive.h"
#include "io/project_test_support.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cumadh::project_test {

using test::TempFile;

inline std::string textOf(const std::vector<uint8_t>& bytes) {
    return std::string(bytes.begin(), bytes.end());
}
inline std::vector<uint8_t> bytesOf(const std::string& text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

inline std::vector<uint8_t> fileBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

inline void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    REQUIRE(
        test::writeFile(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())));
}

// Copies the archive at `from` to `to`, replacing the entries named in `changes` (or
// leaving them out where the change is empty).
inline void rewrite(const std::filesystem::path& from, const std::filesystem::path& to,
                    const std::map<std::string, std::optional<std::vector<uint8_t>>>& changes) {
    io::ZipReader reader;
    REQUIRE(reader.open(from).empty());
    io::ZipWriter writer;
    REQUIRE(writer.open(to).empty());
    for (const std::string& name : reader.names()) {
        std::string error;
        std::optional<std::vector<uint8_t>> bytes = reader.read(name, uint64_t{1} << 32, error);
        REQUIRE(bytes);
        if (const auto change = changes.find(name); change != changes.end()) {
            if (!change->second) {
                continue;
            }
            bytes = change->second;
        }
        REQUIRE(writer.add(name, *bytes, io::ZipMethod::Store).empty());
    }
    REQUIRE(writer.close().empty());
}

inline json::Value manifestOf(const std::filesystem::path& path) {
    io::ZipReader reader;
    REQUIRE(reader.open(path).empty());
    std::string error;
    std::optional<std::vector<uint8_t>> bytes = reader.read("manifest.json", 1 << 20, error);
    REQUIRE(bytes);
    std::optional<json::Value> manifest = json::parse(textOf(*bytes), error);
    REQUIRE(manifest);
    return *manifest;
}

inline json::Value& memberOf(json::Value& object, std::string_view key) {
    auto& members = object.asObject();
    const auto found =
        std::find_if(members.begin(), members.end(), [&](const json::Member& m) { return m.first == key; });
    REQUIRE(found != members.end());
    return found->second;
}

struct Saved {
    Scene scene = makeScene();
    io::ProjectSettings settings = makeSettings();
    std::unique_ptr<paint::PaintDocument> paint = makePaint();
    TempFile file{"cumadh_project", ".cumadh"};

    Saved() {
        io::ProjectSave save{&scene, settings, {paint.get(), nullptr}};
        const io::ProjectSaveResult result = io::saveProject(file.path(), save);
        REQUIRE(result.ok());
    }
};

// A refusal: no project, and a message naming the file and saying `what`.
inline void requireRefused(const std::filesystem::path& path, const std::string& what,
                           const io::ProjectControl& control = {}) {
    const io::ProjectReadResult result = io::loadProject(path, control);
    INFO(result.error);
    REQUIRE_FALSE(result.ok());
    CHECK_FALSE(result.cancelled);
    CHECK(result.error.find(what) != std::string::npos);
}

} // namespace cumadh::project_test
