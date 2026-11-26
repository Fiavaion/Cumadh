#pragma once

// A zip container for the .cumadh project format (ARCHITECTURE §8 "Zip container (store,
// not deflate, for large blobs)"; ADR-020). A thin wrapper over minizip-ng's low-level
// zip API, which stays inside zip_archive.cpp: no cumadh_io header names it, and nothing
// outside cumadh_io may include or link it (a ctest scans the sources).
//
// Writing appends entries one at a time, each stored or deflated as the caller asks,
// with zip64 used automatically for entries and archives past 4 GiB. Reading looks
// entries up by name and returns their whole contents, checking each against the size
// and CRC-32 the archive records, so a damaged or truncated file is refused rather than
// read wrong. Names are UTF-8 with forward slashes; they are only ever looked up, never
// turned into paths on disk, so a hostile name cannot escape anywhere.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cumadh::io {

enum class ZipMethod { Store, Deflate };

class ZipWriter {
  public:
    ZipWriter() = default;
    ~ZipWriter(); // abandons an archive not closed (the file stays, incomplete)
    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    // Creates (or truncates) the file. Returns an error message, empty on success.
    std::string open(const std::filesystem::path& path);
    // Appends an entry. `name` must be unique in the archive (not checked here).
    std::string add(std::string_view name, std::span<const uint8_t> bytes, ZipMethod method);
    // Writes the central directory and closes the file.
    std::string close();

  private:
    void release();

    void* m_stream = nullptr;
    void* m_zip = nullptr;
    std::string m_path; // for messages
};

class ZipReader {
  public:
    ZipReader() = default;
    ~ZipReader();
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    // Opens the file and reads its central directory. An error (not a zip, truncated,
    // unreadable) is returned as a message, empty on success.
    std::string open(const std::filesystem::path& path);
    bool contains(std::string_view name) const;
    // The entry's uncompressed size as the directory records it.
    std::optional<uint64_t> size(std::string_view name) const;
    // The entry's whole contents. Fails (with `error`) if it is missing, larger than
    // `maxBytes`, or does not match its recorded size and CRC-32.
    std::optional<std::vector<uint8_t>> read(std::string_view name, uint64_t maxBytes,
                                             std::string& error) const;
    // The same for an entry whose size the caller knows from elsewhere (the manifest's
    // counts, a blob's own header): fails before allocating anything if the archive
    // records another size, so an archive cannot make the reader allocate more than the
    // project's contents call for (M4 review F1).
    std::optional<std::vector<uint8_t>> readExact(std::string_view name, uint64_t bytes,
                                                  std::string& error) const;
    // The first `bytes` bytes of the entry (fewer if it is shorter), for reading a blob's
    // header before its size is trusted. Not checked against the CRC-32 (read() is, later).
    std::optional<std::vector<uint8_t>> readPrefix(std::string_view name, std::size_t bytes,
                                                   std::string& error) const;
    // Every entry name, in directory order.
    const std::vector<std::string>& names() const { return m_names; }

  private:
    void release();

    void* m_stream = nullptr;
    void* m_zip = nullptr;
    std::string m_path;
    std::vector<std::string> m_names;
};

} // namespace cumadh::io
