#include "io/project/zip_archive.h"

#include "io/file_util.h"

#include <mz.h>
#include <mz_strm.h>
#include <mz_strm_os.h>
#include <mz_zip.h>

#include <algorithm>
#include <ctime>
#include <limits>

namespace cumadh::io {

namespace {

// minizip-ng takes UTF-8 paths and converts them for the OS itself.
std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::string describe(int32_t code) {
    switch (code) {
    case MZ_CRC_ERROR: return "a checksum does not match (the file is damaged)";
    case MZ_FORMAT_ERROR: return "it is not a valid zip archive";
    case MZ_OPEN_ERROR: return "it cannot be opened";
    case MZ_READ_ERROR: return "it cannot be read";
    case MZ_WRITE_ERROR: return "it cannot be written";
    case MZ_END_OF_STREAM: return "it ends early (the file is truncated)";
    case MZ_MEM_ERROR: return "out of memory";
    default: return "zip error " + std::to_string(code);
    }
}

// Chunks passed to minizip-ng, whose read and write sizes are 32-bit.
constexpr std::size_t kChunk = std::size_t{1} << 26;

} // namespace

// ---- ZipWriter ----

ZipWriter::~ZipWriter() { release(); }

void ZipWriter::release() {
    if (m_zip != nullptr) {
        mz_zip_close(m_zip);
        mz_zip_delete(&m_zip);
    }
    if (m_stream != nullptr) {
        mz_stream_os_close(m_stream);
        mz_stream_os_delete(&m_stream);
    }
}

std::string ZipWriter::open(const std::filesystem::path& path) {
    release();
    m_path = detail::displayPath(path);
    m_stream = mz_stream_os_create();
    if (m_stream == nullptr) {
        return "cannot write " + m_path + ": out of memory";
    }
    if (const int32_t err =
            mz_stream_os_open(m_stream, utf8(path).c_str(), MZ_OPEN_MODE_WRITE | MZ_OPEN_MODE_CREATE);
        err != MZ_OK) {
        release();
        return "cannot write " + m_path + ": " + describe(err);
    }
    m_zip = mz_zip_create();
    if (const int32_t err = mz_zip_open(m_zip, m_stream, MZ_OPEN_MODE_WRITE); err != MZ_OK) {
        release();
        return "cannot write " + m_path + ": " + describe(err);
    }
    return {};
}

std::string ZipWriter::add(std::string_view name, std::span<const uint8_t> bytes, ZipMethod method) {
    if (m_zip == nullptr) {
        return "cannot write " + m_path + ": the archive is not open";
    }
    const std::string entryName(name);
    mz_zip_file info{};
    info.filename = entryName.c_str();
    info.modified_date = std::time(nullptr);
    info.flag = MZ_ZIP_FLAG_UTF8;
    info.compression_method =
        method == ZipMethod::Store ? MZ_COMPRESS_METHOD_STORE : MZ_COMPRESS_METHOD_DEFLATE;
    info.uncompressed_size = static_cast<int64_t>(bytes.size()); // lets zip64 be chosen up front
    info.zip64 = MZ_ZIP64_AUTO;
    int32_t err = mz_zip_entry_write_open(m_zip, &info, MZ_COMPRESS_LEVEL_DEFAULT, 0, nullptr);
    for (std::size_t offset = 0; err == MZ_OK && offset < bytes.size();) {
        const std::size_t length = std::min(kChunk, bytes.size() - offset);
        const int32_t written =
            mz_zip_entry_write(m_zip, bytes.data() + offset, static_cast<int32_t>(length));
        if (written < 0 || static_cast<std::size_t>(written) != length) {
            err = written < 0 ? written : MZ_WRITE_ERROR;
        }
        offset += length;
    }
    const int32_t closed = mz_zip_entry_close(m_zip);
    if (err == MZ_OK) {
        err = closed;
    }
    if (err != MZ_OK) {
        return "cannot write " + entryName + " into " + m_path + ": " + describe(err);
    }
    return {};
}

std::string ZipWriter::close() {
    if (m_zip == nullptr) {
        return "cannot write " + m_path + ": the archive is not open";
    }
    int32_t err = mz_zip_close(m_zip);
    mz_zip_delete(&m_zip);
    const int32_t closed = mz_stream_os_close(m_stream);
    mz_stream_os_delete(&m_stream);
    if (err == MZ_OK) {
        err = closed;
    }
    return err == MZ_OK ? std::string{} : "cannot write " + m_path + ": " + describe(err);
}

// ---- ZipReader ----

ZipReader::~ZipReader() { release(); }

void ZipReader::release() {
    if (m_zip != nullptr) {
        mz_zip_close(m_zip);
        mz_zip_delete(&m_zip);
    }
    if (m_stream != nullptr) {
        mz_stream_os_close(m_stream);
        mz_stream_os_delete(&m_stream);
    }
    m_names.clear();
}

std::string ZipReader::open(const std::filesystem::path& path) {
    release();
    m_path = detail::displayPath(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        return "cannot open " + m_path + ": no such file";
    }
    m_stream = mz_stream_os_create();
    if (m_stream == nullptr) {
        return "cannot open " + m_path + ": out of memory";
    }
    if (const int32_t err = mz_stream_os_open(m_stream, utf8(path).c_str(), MZ_OPEN_MODE_READ);
        err != MZ_OK) {
        release();
        return "cannot open " + m_path + ": " + describe(err);
    }
    m_zip = mz_zip_create();
    if (const int32_t err = mz_zip_open(m_zip, m_stream, MZ_OPEN_MODE_READ); err != MZ_OK) {
        release();
        return "cannot open " + m_path + ": " + describe(err);
    }
    for (int32_t err = mz_zip_goto_first_entry(m_zip); err == MZ_OK; err = mz_zip_goto_next_entry(m_zip)) {
        mz_zip_file* info = nullptr;
        if (mz_zip_entry_get_info(m_zip, &info) == MZ_OK && info != nullptr && info->filename != nullptr) {
            m_names.emplace_back(info->filename);
        }
    }
    return {};
}

bool ZipReader::contains(std::string_view name) const {
    return std::find(m_names.begin(), m_names.end(), name) != m_names.end();
}

std::optional<uint64_t> ZipReader::size(std::string_view name) const {
    if (m_zip == nullptr || !contains(name)) {
        return std::nullopt;
    }
    const std::string entryName(name);
    mz_zip_file* info = nullptr;
    if (mz_zip_locate_entry(m_zip, entryName.c_str(), 0) != MZ_OK ||
        mz_zip_entry_get_info(m_zip, &info) != MZ_OK || info == nullptr || info->uncompressed_size < 0) {
        return std::nullopt;
    }
    return static_cast<uint64_t>(info->uncompressed_size);
}

std::optional<std::vector<uint8_t>> ZipReader::readExact(std::string_view name, uint64_t bytes,
                                                         std::string& error) const {
    const std::optional<uint64_t> recorded = size(name);
    if (recorded && *recorded != bytes) {
        error = std::string(name) + " in " + m_path + " is recorded as " + std::to_string(*recorded) +
                " bytes where its contents call for " + std::to_string(bytes) + " (the file is damaged)";
        return std::nullopt;
    }
    return read(name, bytes, error);
}

std::optional<std::vector<uint8_t>> ZipReader::readPrefix(std::string_view name, std::size_t bytes,
                                                          std::string& error) const {
    const std::string entryName(name);
    const std::optional<uint64_t> recorded = size(name); // also locates the entry
    if (!recorded) {
        error = m_path + " has no " + entryName;
        return std::nullopt;
    }
    if (const int32_t err = mz_zip_entry_read_open(m_zip, 0, nullptr); err != MZ_OK) {
        error = "cannot read " + entryName + " in " + m_path + ": " + describe(err);
        return std::nullopt;
    }
    std::vector<uint8_t> prefix(static_cast<std::size_t>(std::min<uint64_t>(bytes, *recorded)));
    std::size_t offset = 0;
    int32_t err = MZ_OK;
    while (offset < prefix.size()) {
        const int32_t got =
            mz_zip_entry_read(m_zip, prefix.data() + offset, static_cast<int32_t>(prefix.size() - offset));
        if (got <= 0) {
            err = got < 0 ? got : MZ_END_OF_STREAM;
            break;
        }
        offset += static_cast<std::size_t>(got);
    }
    mz_zip_entry_close(m_zip); // closed early: the CRC-32 is checked by the full read
    if (err != MZ_OK) {
        error = "cannot read " + entryName + " in " + m_path + ": " + describe(err);
        return std::nullopt;
    }
    return prefix;
}

std::optional<std::vector<uint8_t>> ZipReader::read(std::string_view name, uint64_t maxBytes,
                                                    std::string& error) const {
    const std::string entryName(name);
    const std::optional<uint64_t> expected = size(name);
    if (!expected) {
        error = m_path + " has no " + entryName;
        return std::nullopt;
    }
    if (*expected > maxBytes || *expected > std::numeric_limits<std::size_t>::max()) {
        error = entryName + " in " + m_path + " is " + std::to_string(*expected) +
                " bytes, more than such an entry can hold (the file is damaged)";
        return std::nullopt;
    }
    // size() located the entry, so it is the current one.
    if (const int32_t err = mz_zip_entry_read_open(m_zip, 0, nullptr); err != MZ_OK) {
        error = "cannot read " + entryName + " in " + m_path + ": " + describe(err);
        return std::nullopt;
    }
    std::vector<uint8_t> bytes;
    int32_t err = MZ_OK;
    try {
        bytes.resize(static_cast<std::size_t>(*expected));
    } catch (const std::bad_alloc&) {
        err = MZ_MEM_ERROR;
    }
    std::size_t offset = 0;
    while (err == MZ_OK && offset < bytes.size()) {
        const std::size_t length = std::min(kChunk, bytes.size() - offset);
        const int32_t got = mz_zip_entry_read(m_zip, bytes.data() + offset, static_cast<int32_t>(length));
        if (got <= 0) {
            err = got < 0 ? got : MZ_END_OF_STREAM;
            break;
        }
        offset += static_cast<std::size_t>(got);
    }
    if (err == MZ_OK) {
        // Nothing may follow the recorded size.
        uint8_t extra = 0;
        if (mz_zip_entry_read(m_zip, &extra, 1) > 0) {
            err = MZ_FORMAT_ERROR;
        }
    }
    const int32_t closed = mz_zip_entry_close(m_zip); // checks the CRC-32 once all was read
    if (err == MZ_OK) {
        err = closed;
    }
    if (err != MZ_OK) {
        error = "cannot read " + entryName + " in " + m_path + ": " + describe(err);
        return std::nullopt;
    }
    return bytes;
}

} // namespace cumadh::io
