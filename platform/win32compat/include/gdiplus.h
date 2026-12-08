// ConcordRTS Win32 compatibility layer: the GDI+ subset the engine uses, which is
// only "wrap a 32bpp RGB buffer and save it as PNG" for diagnostic pictures.
// PNG encoding uses the system zlib.
#pragma once
#include "windows.h"
#include <zlib.h>
#include <cstdio>
#include <string>
#include <vector>

#define PixelFormat32bppRGB 0x00022009
#define PixelFormat32bppARGB 0x0026200A
using PixelFormat = INT;

namespace Gdiplus {
enum Status { Ok = 0, GenericError = 1, InvalidParameter = 2, OutOfMemory = 3, Win32Error = 7, UnknownImageFormat = 13 };

struct GdiplusStartupInput {
    UINT32 GdiplusVersion = 1;
    void* DebugEventCallback = nullptr;
    BOOL SuppressBackgroundThread = FALSE;
    BOOL SuppressExternalCodecs = FALSE;
};
struct EncoderParameters;

struct ImageCodecInfo {
    CLSID Clsid; GUID FormatID; const WCHAR* CodecName; const WCHAR* DllName; const WCHAR* FormatDescription;
    const WCHAR* FilenameExtension; const WCHAR* MimeType; DWORD Flags; DWORD Version; DWORD SigCount;
    DWORD SigSize; const BYTE* SigPattern; const BYTE* SigMask;
};

inline constexpr CLSID pngEncoderClsid{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};

inline Status GdiplusStartup(ULONG_PTR* token, const GdiplusStartupInput*, void*) {
    if (token) *token = 1;
    return Ok;
}
inline void GdiplusShutdown(ULONG_PTR) {}
inline Status GetImageEncodersSize(UINT* count, UINT* size) {
    if (count) *count = 1;
    if (size) *size = sizeof(ImageCodecInfo);
    return Ok;
}
inline Status GetImageEncoders(UINT count, UINT size, ImageCodecInfo* codecs) {
    if (count < 1 || size < sizeof(ImageCodecInfo) || !codecs) return InvalidParameter;
    *codecs = ImageCodecInfo{pngEncoderClsid, {}, L"PNG", L"", L"PNG", L"*.PNG", L"image/png", 0, 1, 0, 0, nullptr, nullptr};
    return Ok;
}

namespace detail {
inline void appendBigEndian(std::vector<unsigned char>& out, std::uint32_t value) {
    out.push_back(static_cast<unsigned char>(value >> 24)); out.push_back(static_cast<unsigned char>(value >> 16));
    out.push_back(static_cast<unsigned char>(value >> 8)); out.push_back(static_cast<unsigned char>(value));
}
inline void appendChunk(std::vector<unsigned char>& out, const char* type, const std::vector<unsigned char>& data) {
    appendBigEndian(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    const uLong crc = crc32(0L, out.data() + start, static_cast<uInt>(out.size() - start));
    appendBigEndian(out, static_cast<std::uint32_t>(crc));
}
inline std::string narrowPath(const wchar_t* path) {
    std::string result;
    for (; path && *path; ++path) {
        const char32_t c = static_cast<char32_t>(*path);
        if (c < 0x80) result.push_back(static_cast<char>(c));
        else if (c < 0x800) { result.push_back(static_cast<char>(0xC0 | (c >> 6))); result.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else if (c < 0x10000) { result.push_back(static_cast<char>(0xE0 | (c >> 12))); result.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); result.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
        else { result.push_back(static_cast<char>(0xF0 | (c >> 18))); result.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F))); result.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F))); result.push_back(static_cast<char>(0x80 | (c & 0x3F))); }
    }
    return result;
}
} // namespace detail

class Bitmap {
public:
    Bitmap(INT width, INT height, INT stride, PixelFormat format, BYTE* scan0)
        : width_(width), height_(height), stride_(stride), format_(format), scan0_(scan0) {}
    Status GetLastStatus() const { return (width_ > 0 && height_ > 0 && scan0_) ? Ok : InvalidParameter; }
    Status Save(const char* utf8Path, const CLSID* encoder, const EncoderParameters*) const {
        if (!encoder || !IsEqualGUID(*encoder, pngEncoderClsid)) return UnknownImageFormat;
        if (GetLastStatus() != Ok || !utf8Path) return InvalidParameter;
        const bool alpha = format_ == PixelFormat32bppARGB;
        const int channels = alpha ? 4 : 3;
        std::vector<unsigned char> raw;
        raw.reserve(static_cast<std::size_t>(height_) * (1 + width_ * channels));
        for (INT y = 0; y < height_; ++y) {
            raw.push_back(0);
            const BYTE* row = scan0_ + static_cast<std::ptrdiff_t>(y) * stride_;
            for (INT x = 0; x < width_; ++x) {
                const BYTE* p = row + x * 4; // BGRA in memory
                raw.push_back(p[2]); raw.push_back(p[1]); raw.push_back(p[0]);
                if (alpha) raw.push_back(p[3]);
            }
        }
        uLongf compressedSize = compressBound(static_cast<uLong>(raw.size()));
        std::vector<unsigned char> compressed(compressedSize);
        if (compress2(compressed.data(), &compressedSize, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK)
            return GenericError;
        compressed.resize(compressedSize);
        std::vector<unsigned char> png{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        std::vector<unsigned char> header;
        detail::appendBigEndian(header, static_cast<std::uint32_t>(width_));
        detail::appendBigEndian(header, static_cast<std::uint32_t>(height_));
        header.push_back(8); header.push_back(alpha ? 6 : 2); header.push_back(0); header.push_back(0); header.push_back(0);
        detail::appendChunk(png, "IHDR", header);
        detail::appendChunk(png, "IDAT", compressed);
        detail::appendChunk(png, "IEND", {});
        std::FILE* file = std::fopen(utf8Path, "wb");
        if (!file) return Win32Error;
        const bool written = std::fwrite(png.data(), 1, png.size(), file) == png.size();
        return (std::fclose(file) == 0 && written) ? Ok : Win32Error;
    }
    Status Save(const wchar_t* path, const CLSID* encoder, const EncoderParameters* parameters) const {
        return Save(detail::narrowPath(path).c_str(), encoder, parameters);
    }
private:
    INT width_, height_, stride_;
    PixelFormat format_;
    BYTE* scan0_;
};
} // namespace Gdiplus
