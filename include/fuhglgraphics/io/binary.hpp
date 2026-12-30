#pragma once

/// @file binary.hpp
/// @brief Minimal little-endian binary blob writer/reader for the versioned engine
/// serialization formats (simulation state 12c, derived mesh packs B4b, weather state).
/// Trivially copyable values are written by value, arrays byte-wise; the reader is
/// bounds-checked (ok() turns false, all further reads yield 0) so corrupt files never
/// read out of range. Pure — unit-testable without GL.

#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace fuhglgraphics::io {

/// @brief FNV-1a over a byte range — the trailing integrity checksum of the engine blobs
/// (covers every serialized byte, not only the fields a state hash happens to mix).
inline std::uint64_t fnv1a(const unsigned char* data, std::size_t n) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= data[i];
        h *= 1099511628211ull;
    }
    return h;
}

/// @brief Builds a byte blob (little-endian by platform; the engine's formats fix
/// little-endian layouts explicitly where it matters cross-platform — the packed
/// formats are consumed on the same machine they were written).
class BlobWriter {
public:
    /// @brief Writes into an internal buffer (take()/bytes()) or appends directly to an
    /// existing vector (e.g. the caller's output blob — no copy at the end).
    explicit BlobWriter(std::vector<unsigned char>* appendTo = nullptr) : target_(appendTo) {}
    template <typename T>
    void write(T v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const auto* p = reinterpret_cast<const unsigned char*>(&v);
        std::vector<unsigned char>& out = target_ ? *target_ : out_;
        out.insert(out.end(), p, p + sizeof(T));
    }
    void writeBytes(const void* src, std::size_t n) {
        if (!n) return;
        const auto* p = reinterpret_cast<const unsigned char*>(src);
        std::vector<unsigned char>& out = target_ ? *target_ : out_;
        out.insert(out.end(), p, p + n);
    }
    void writeF32Array(const std::vector<float>& v) {
        write<std::uint32_t>(static_cast<std::uint32_t>(v.size()));
        writeBytes(v.data(), v.size() * sizeof(float));
    }
    void writeU8Array(const std::vector<unsigned char>& v) {
        write<std::uint32_t>(static_cast<std::uint32_t>(v.size()));
        writeBytes(v.data(), v.size());
    }
    void writeI32Array(const std::vector<int>& v) {
        write<std::uint32_t>(static_cast<std::uint32_t>(v.size()));
        writeBytes(v.data(), v.size() * sizeof(int));
    }
    /// @brief Appends a length-prefixed sub-blob (e.g. the sections of a container).
    void writeBlob(const std::vector<unsigned char>& blob) {
        write<std::uint32_t>(static_cast<std::uint32_t>(blob.size()));
        writeBytes(blob.data(), blob.size());
    }
    const std::vector<unsigned char>& bytes() const { return target_ ? *target_ : out_; }
    std::vector<unsigned char> take() { return target_ ? *target_ : std::move(out_); }

private:
    std::vector<unsigned char> out_;
    std::vector<unsigned char>* target_ = nullptr;
};

/// @brief Bounds-checked reader over a byte blob (ok() turns false at the first overrun;
/// further reads return 0 / do nothing).
class BlobReader {
public:
    explicit BlobReader(const std::vector<unsigned char>& bytes) : bytes_(bytes) {}

    template <typename T>
    T read() {
        static_assert(std::is_trivially_copyable_v<T>);
        if (!ok_ || sizeof(T) > bytes_.size() - pos_) {
            ok_ = false;
            return T{};
        }
        T v;
        std::memcpy(&v, bytes_.data() + pos_, sizeof(T));
        pos_ += sizeof(T);
        return v;
    }
    void readBytes(void* dst, std::size_t n) {
        if (!ok_ || n > bytes_.size() - pos_) {
            ok_ = false;
            return;
        }
        if (n) std::memcpy(dst, bytes_.data() + pos_, n);
        pos_ += n;
    }
    template <typename T>
    void readArray(std::vector<T>& out) {
        const std::uint32_t n = read<std::uint32_t>();
        if (!ok_) return;
        // Divide before multiplying so corrupt counts cannot wrap on 32-bit hosts.
        if (n > (bytes_.size() - pos_) / sizeof(T)) {
            ok_ = false;
            return;
        }
        const std::size_t bytes = static_cast<std::size_t>(n) * sizeof(T);
        out.resize(n);
        readBytes(out.data(), bytes);
    }
    /// @brief Reads a length-prefixed sub-blob into `out` (fails at truncation).
    void readBlob(std::vector<unsigned char>& out) {
        const std::uint32_t n = read<std::uint32_t>();
        if (!ok_) return;
        if (n > bytes_.size() - pos_) {
            ok_ = false;
            return;
        }
        out.assign(bytes_.begin() + pos_, bytes_.begin() + pos_ + n);
        pos_ += n;
    }
    bool ok() const { return ok_; }
    std::size_t pos() const { return pos_; }
    std::size_t remaining() const { return ok_ ? bytes_.size() - pos_ : 0; }

private:
    const std::vector<unsigned char>& bytes_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace fuhglgraphics::io
