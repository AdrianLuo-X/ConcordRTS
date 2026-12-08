// ConcordRTS Win32 compatibility layer: software GDI (DCs, objects, raster ops).
#include "internal.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>

namespace w32 {

// ------------------------------------------------------------------ stock objects
namespace {
struct StockTable {
    std::vector<Header*> objects = std::vector<Header*>(20, nullptr);
    Bitmap* defaultBitmap = nullptr;
    StockTable() {
        const auto brush = [&](int index, int style, COLORREF color, bool dc = false) {
            auto* b = new Brush; b->style = style; b->color = color; b->stock = true; b->dcBrush = dc;
            registerHandle(b); objects[index] = b;
        };
        const auto pen = [&](int index, int style, COLORREF color, bool dc = false) {
            auto* p = new Pen; p->style = style; p->color = color; p->stock = true; p->dcPen = dc;
            registerHandle(p); objects[index] = p;
        };
        brush(WHITE_BRUSH, BS_SOLID, RGB(255, 255, 255));
        brush(LTGRAY_BRUSH, BS_SOLID, RGB(192, 192, 192));
        brush(GRAY_BRUSH, BS_SOLID, RGB(128, 128, 128));
        brush(DKGRAY_BRUSH, BS_SOLID, RGB(64, 64, 64));
        brush(BLACK_BRUSH, BS_SOLID, RGB(0, 0, 0));
        brush(NULL_BRUSH, BS_NULL, 0);
        brush(DC_BRUSH, BS_SOLID, RGB(255, 255, 255), true);
        pen(WHITE_PEN, PS_SOLID, RGB(255, 255, 255));
        pen(BLACK_PEN, PS_SOLID, RGB(0, 0, 0));
        pen(NULL_PEN, PS_NULL, 0);
        pen(DC_PEN, PS_SOLID, RGB(0, 0, 0), true);
        for (int index : {OEM_FIXED_FONT, ANSI_FIXED_FONT, ANSI_VAR_FONT, SYSTEM_FONT, DEVICE_DEFAULT_FONT, SYSTEM_FIXED_FONT, DEFAULT_GUI_FONT}) {
            auto* f = new Font; f->stock = true;
            f->log.lfHeight = (index == SYSTEM_FONT || index == DEVICE_DEFAULT_FONT) ? 16 : -12;
            f->log.lfWeight = index == SYSTEM_FONT ? FW_BOLD : FW_NORMAL;
            const wchar_t* face = (index == OEM_FIXED_FONT || index == ANSI_FIXED_FONT || index == SYSTEM_FIXED_FONT)
                ? L"Courier New" : L"Tahoma";
            std::wcsncpy(f->log.lfFaceName, face, LF_FACESIZE - 1);
            registerHandle(f); objects[index] = f;
        }
        defaultBitmap = new Bitmap; defaultBitmap->stock = true;
        defaultBitmap->storage.assign(1, 0);
        defaultBitmap->surface = {reinterpret_cast<std::uint8_t*>(defaultBitmap->storage.data()), 1, 1, 4, false};
        registerHandle(defaultBitmap);
    }
};
StockTable& stock() { static StockTable* table = new StockTable; return *table; }
} // namespace

HGDIOBJ stockObject(int index) {
    if (index < 0 || index >= static_cast<int>(stock().objects.size())) return nullptr;
    return stock().objects[index];
}

Dc* dcFrom(HDC dc) { return lookup<Dc>(dc, Kind::Dc); }

std::uint32_t* pixelAt(const Surface& s, int x, int y) {
    if (!s.valid() || x < 0 || y < 0 || x >= s.width || y >= s.height) return nullptr;
    return s.row(y) + x;
}

Brush* resolveBrush(Dc&, HGDIOBJ brush) { return lookup<Brush>(brush, Kind::Brush); }
COLORREF brushColor(Dc& dc, Brush* brush) {
    if (!brush) return 0;
    if (brush->dcBrush) return dc.state.dcBrushColor;
    return brush->color;
}

// ------------------------------------------------------------------ DC geometry
Surface Dc::surface() const {
    switch (dcKind) {
    case DcKind::Window: {
        Window* top = window ? topLevelOf(window) : nullptr;
        if (!top) return {};
        ensureBacking(top);
        return backingSurface(top);
    }
    case DcKind::Screen:
        return screenBitmap ? screenBitmap->surface : Surface{};
    case DcKind::Memory: {
        auto* bitmap = lookup<Bitmap>(state.bitmap, Kind::Bitmap);
        return bitmap ? bitmap->surface : Surface{};
    }
    }
    return {};
}
POINT Dc::deviceOrigin() const {
    if (dcKind == DcKind::Window && window) return clientOriginInTop(window);
    return {0, 0};
}
Region Dc::effectiveClip() const {
    const Surface s = surface();
    if (!s.valid()) return {};
    if (!clipDirty && clipKeyBits == s.bits && clipKeyWidth == s.width && clipKeyHeight == s.height) return clipCache;
    Region device = dcKind == DcKind::Window ? visible : Region::fromRect(0, 0, s.width, s.height);
    if (state.clip) device = Region::combine(device, *state.clip, RGN_AND);
    const POINT origin = deviceOrigin();
    device.offset(origin.x, origin.y);
    device = Region::combine(device, Region::fromRect(0, 0, s.width, s.height), RGN_AND);
    clipCache = device;
    clipKeyBits = s.bits; clipKeyWidth = s.width; clipKeyHeight = s.height;
    clipDirty = false;
    return clipCache;
}
POINT Dc::toDevice(int x, int y) const {
    if (state.mapMode == MM_TEXT || state.windowExt.cx == 0 || state.windowExt.cy == 0)
        return {x - state.windowOrg.x + state.viewportOrg.x, y - state.windowOrg.y + state.viewportOrg.y};
    const double sx = static_cast<double>(state.viewportExt.cx) / state.windowExt.cx;
    const double sy = static_cast<double>(state.viewportExt.cy) / state.windowExt.cy;
    return {static_cast<LONG>(std::lround((x - state.windowOrg.x) * sx)) + state.viewportOrg.x,
            static_cast<LONG>(std::lround((y - state.windowOrg.y) * sy)) + state.viewportOrg.y};
}
int Dc::scaleX(int length) const {
    if (state.mapMode == MM_TEXT || state.windowExt.cx == 0) return length;
    return static_cast<int>(std::lround(static_cast<double>(length) * state.viewportExt.cx / state.windowExt.cx));
}
int Dc::scaleY(int length) const {
    if (state.mapMode == MM_TEXT || state.windowExt.cy == 0) return length;
    return static_cast<int>(std::lround(static_cast<double>(length) * state.viewportExt.cy / state.windowExt.cy));
}
POINT Dc::toLogical(int x, int y) const {
    if (state.mapMode == MM_TEXT || state.viewportExt.cx == 0 || state.viewportExt.cy == 0)
        return {x - state.viewportOrg.x + state.windowOrg.x, y - state.viewportOrg.y + state.windowOrg.y};
    const double sx = static_cast<double>(state.windowExt.cx) / state.viewportExt.cx;
    const double sy = static_cast<double>(state.windowExt.cy) / state.viewportExt.cy;
    return {static_cast<LONG>(std::lround((x - state.viewportOrg.x) * sx)) + state.windowOrg.x,
            static_cast<LONG>(std::lround((y - state.viewportOrg.y) * sy)) + state.windowOrg.y};
}

// ------------------------------------------------------------------ raster primitives
namespace {
inline std::uint32_t rop3(std::uint32_t code, std::uint32_t P, std::uint32_t S, std::uint32_t D) {
    switch (code) {
    case 0x00: return 0;
    case 0xFF: return 0x00FFFFFFu;
    case 0xCC: return S;
    case 0xF0: return P;
    case 0x88: return S & D;
    case 0xEE: return S | D;
    case 0x66: return S ^ D;
    case 0x55: return ~D & 0x00FFFFFFu;
    case 0x5A: return (P ^ D) & 0x00FFFFFFu;
    case 0x33: return ~S & 0x00FFFFFFu;
    case 0xAA: return D;
    default: break;
    }
    std::uint32_t result = 0;
    for (int i = 0; i < 8; ++i) {
        if (!(code & (1u << i))) continue;
        result |= ((i & 4) ? P : ~P) & ((i & 2) ? S : ~S) & ((i & 1) ? D : ~D);
    }
    return result & 0x00FFFFFFu;
}
inline std::uint32_t rop2(int mode, std::uint32_t P, std::uint32_t D) {
    switch (mode) {
    case R2_COPYPEN: return P;
    case R2_NOP: return D;
    case R2_XORPEN: return (P ^ D) & 0x00FFFFFFu;
    case R2_NOT: return ~D & 0x00FFFFFFu;
    case R2_BLACK: return 0;
    case R2_WHITE: return 0x00FFFFFFu;
    default: break;
    }
    const unsigned code = static_cast<unsigned>(std::clamp(mode, 1, 16) - 1);
    std::uint32_t result = 0;
    if (code & 1) result |= ~P & ~D;
    if (code & 2) result |= ~P & D;
    if (code & 4) result |= P & ~D;
    if (code & 8) result |= P & D;
    return result & 0x00FFFFFFu;
}
RECT intersect(RECT a, RECT b) {
    RECT r{std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right), std::min(a.bottom, b.bottom)};
    if (r.right <= r.left || r.bottom <= r.top) return {0, 0, 0, 0};
    return r;
}
bool emptyRect(const RECT& r) { return r.right <= r.left || r.bottom <= r.top; }
RECT normalized(RECT r) {
    if (r.left > r.right) std::swap(r.left, r.right);
    if (r.top > r.bottom) std::swap(r.top, r.bottom);
    return r;
}
// Surface-space rect of a device-space rect.
RECT toSurface(const Dc& dc, RECT device) {
    const POINT o = dc.deviceOrigin();
    return {device.left + o.x, device.top + o.y, device.right + o.x, device.bottom + o.y};
}
RECT logicalToDeviceRect(const Dc& dc, int l, int t, int r, int b) {
    const POINT a = dc.toDevice(l, t), c = dc.toDevice(r, b);
    return normalized({a.x, a.y, c.x, c.y});
}

// Pen plotting with clip in surface space.
struct Plotter {
    Surface surface;
    Region clip;
    RECT clipBox{};
    bool simple = false;
    std::uint32_t color = 0;
    int mode = R2_COPYPEN;
    Plotter(Dc& dc, COLORREF c, int rop) : surface(dc.surface()), clip(dc.effectiveClip()), color(pixelFromColor(c)), mode(rop) {
        clipBox = clip.bounds();
        simple = clip.complexity() == SIMPLEREGION;
    }
    bool inside(int x, int y) const {
        if (x < clipBox.left || y < clipBox.top || x >= clipBox.right || y >= clipBox.bottom) return false;
        return simple || clip.contains(x, y);
    }
    void plot(int x, int y) {
        if (!inside(x, y)) return;
        std::uint32_t* p = surface.row(y) + x;
        *p = rop2(mode, color, *p & 0x00FFFFFFu);
    }
    void span(int y, int x0, int x1) { // [x0,x1)
        if (y < clipBox.top || y >= clipBox.bottom) return;
        for (const Band& band : clip.bands) {
            if (y < band.top) break;
            if (y >= band.bottom) continue;
            for (std::size_t i = 0; i + 1 < band.xs.size(); i += 2) {
                const int a = std::max(x0, band.xs[i]), b = std::min(x1, band.xs[i + 1]);
                if (a >= b) continue;
                std::uint32_t* p = surface.row(y);
                if (mode == R2_COPYPEN) std::fill(p + a, p + b, color);
                else for (int x = a; x < b; ++x) p[x] = rop2(mode, color, p[x] & 0x00FFFFFFu);
            }
            break;
        }
    }
};

bool dashOn(int style, int step) {
    switch (style) {
    case PS_DASH: return (step % 24) < 18;
    case PS_DOT: return (step % 6) < 3;
    case PS_DASHDOT: { const int s = step % 30; return s < 18 || (s >= 24 && s < 27); }
    case PS_DASHDOTDOT: { const int s = step % 36; return s < 18 || (s >= 24 && s < 27) || (s >= 30 && s < 33); }
    default: return true;
    }
}

// Bresenham excluding the final point, in surface coordinates.
void drawLineSurface(Plotter& plot, int x0, int y0, int x1, int y1, int width, int style) {
    const int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0);
    const int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;
    int step = 0;
    const int radius = width > 1 ? width / 2 : 0;
    while (!(x0 == x1 && y0 == y1)) {
        if (dashOn(width > 1 ? PS_SOLID : style, step)) {
            if (radius == 0) plot.plot(x0, y0);
            else for (int yy = -radius; yy <= radius; ++yy) for (int xx = -radius; xx <= radius; ++xx)
                if (xx * xx + yy * yy <= radius * radius + radius) plot.plot(x0 + xx, y0 + yy);
        }
        ++step;
        const int e2 = 2 * error;
        if (e2 >= dy) { error += dy; x0 += sx; }
        if (e2 <= dx) { error += dx; y0 += sy; }
    }
}
Pen* currentPen(Dc& dc) { return lookup<Pen>(dc.state.pen, Kind::Pen); }
COLORREF penColor(Dc& dc, Pen* pen) { return pen->dcPen ? dc.state.dcPenColor : pen->color; }
int penDeviceWidth(Dc& dc, Pen* pen) { return std::max(1, std::abs(dc.scaleX(pen->width))); }

void strokeLogicalLine(Dc& dc, POINT a, POINT b) {
    Pen* pen = currentPen(dc);
    if (!pen || pen->style == PS_NULL) return;
    Plotter plot(dc, penColor(dc, pen), dc.state.rop2);
    if (!plot.surface.valid()) return;
    const POINT o = dc.deviceOrigin();
    const POINT da = dc.toDevice(a), db = dc.toDevice(b);
    drawLineSurface(plot, da.x + o.x, da.y + o.y, db.x + o.x, db.y + o.y, penDeviceWidth(dc, pen), pen->style);
}

void fillRegionWith(Dc& dc, const Region& surfaceRegion, COLORREF color, int mode) {
    Plotter plot(dc, color, mode);
    if (!plot.surface.valid()) return;
    const Region clipped = Region::combine(surfaceRegion, plot.clip, RGN_AND);
    const std::uint32_t pixel = pixelFromColor(color);
    clipped.forEachRect([&](int l, int t, int r, int b) {
        for (int y = t; y < b; ++y) {
            std::uint32_t* row = plot.surface.row(y);
            if (mode == R2_COPYPEN) std::fill(row + l, row + r, pixel);
            else for (int x = l; x < r; ++x) row[x] = rop2(mode, pixel, row[x] & 0x00FFFFFFu);
        }
    });
}
} // namespace

void fillRectDevice(Dc& dc, RECT deviceRect, COLORREF color, int mode) {
    deviceRect = normalized(deviceRect);
    if (emptyRect(deviceRect)) return;
    const RECT s = toSurface(dc, deviceRect);
    fillRegionWith(dc, Region::fromRect(s.left, s.top, s.right, s.bottom), color, mode);
}
void fillRegionSolid(Dc& dc, const Region& deviceRegion, COLORREF color) {
    Region r = deviceRegion;
    const POINT o = dc.deviceOrigin();
    r.offset(o.x, o.y);
    fillRegionWith(dc, r, color, R2_COPYPEN);
}

// ------------------------------------------------------------------ blit core
namespace {
struct SourceView {
    Surface surface;
    bool valid() const { return surface.valid(); }
};
SourceView viewOf(Dc* dc) {
    SourceView view;
    if (!dc) return view;
    view.surface = dc->surface();
    return view;
}

// Copies/stretches a device-space source rectangle of `src` onto the device-space
// destination rectangle with a raster operation, honoring the destination clip.
void stretchCore(Dc& dst, int xDst, int yDst, int wDst, int hDst, const Surface* src, int srcOriginX, int srcOriginY,
    int xSrc, int ySrc, int wSrc, int hSrc, DWORD rop, int stretchMode) {
    if (wDst == 0 || hDst == 0) return;
    const Surface target = dst.surface();
    if (!target.valid()) return;
    const std::uint32_t code = (rop >> 16) & 0xFF;
    const bool usesSource = ((code >> 2) & 0x33) != (code & 0x33);
    const bool usesPattern = ((code >> 4) & 0x0F) != (code & 0x0F);
    if (usesSource && (!src || !src->valid())) return;
    std::uint32_t pattern = 0;
    if (usesPattern) {
        Brush* brush = resolveBrush(dst, dst.state.brush);
        if (!brush || brush->style == BS_NULL) { if (code != 0xF0 && code != 0x5A) pattern = 0; else return; }
        else pattern = pixelFromColor(brushColor(dst, brush));
    }
    // Mirror handling.
    bool flipX = false, flipY = false;
    if (wDst < 0) { xDst += wDst; wDst = -wDst; flipX = !flipX; }
    if (hDst < 0) { yDst += hDst; hDst = -hDst; flipY = !flipY; }
    if (wSrc < 0) { xSrc += wSrc; wSrc = -wSrc; flipX = !flipX; }
    if (hSrc < 0) { ySrc += hSrc; hSrc = -hSrc; flipY = !flipY; }
    if (usesSource && (wSrc == 0 || hSrc == 0)) return;
    const POINT o = dst.deviceOrigin();
    const RECT destSurface{xDst + o.x, yDst + o.y, xDst + o.x + wDst, yDst + o.y + hDst};
    const Region clip = dst.effectiveClip();
    const bool identity = wSrc == wDst && hSrc == hDst;
    const bool smooth = stretchMode == HALFTONE && !identity && usesSource;
    clip.forEachRect([&](int cl, int ct, int cr, int cb) {
        const RECT area = intersect(destSurface, {cl, ct, cr, cb});
        if (emptyRect(area)) return;
        for (int y = area.top; y < area.bottom; ++y) {
            std::uint32_t* out = target.row(y);
            const int localY = y - destSurface.top;
            int sy = 0;
            const std::uint32_t* srcRow = nullptr;
            double fy = 0;
            if (usesSource) {
                const int ly = flipY ? (hDst - 1 - localY) : localY;
                if (identity) sy = ySrc + ly;
                else {
                    fy = (ly + 0.5) * hSrc / hDst - 0.5;
                    sy = ySrc + static_cast<int>(std::floor((ly + 0.5) * hSrc / hDst));
                }
                const int syAbs = sy + srcOriginY;
                if (!smooth && (syAbs < 0 || syAbs >= src->height)) continue;
                if (!smooth) srcRow = src->row(syAbs);
            }
            for (int x = area.left; x < area.right; ++x) {
                std::uint32_t S = 0;
                if (usesSource) {
                    const int localX = x - destSurface.left;
                    const int lx = flipX ? (wDst - 1 - localX) : localX;
                    if (smooth) {
                        // Box filter when shrinking, bilinear when enlarging.
                        const double x0 = static_cast<double>(lx) * wSrc / wDst, x1 = static_cast<double>(lx + 1) * wSrc / wDst;
                        const double ly = flipY ? (hDst - 1 - localY) : localY;
                        const double y0 = ly * hSrc / hDst, y1 = (ly + 1) * hSrc / hDst;
                        if (wSrc > wDst || hSrc > hDst) {
                            const int ix0 = static_cast<int>(std::floor(x0)), ix1 = std::max(ix0 + 1, static_cast<int>(std::ceil(x1)));
                            const int iy0 = static_cast<int>(std::floor(y0)), iy1 = std::max(iy0 + 1, static_cast<int>(std::ceil(y1)));
                            unsigned long long sum[3] = {0, 0, 0}; unsigned long long n = 0;
                            for (int yy = iy0; yy < iy1; ++yy) {
                                const int syAbs = ySrc + yy + srcOriginY;
                                if (syAbs < 0 || syAbs >= src->height) continue;
                                const std::uint32_t* r = src->row(syAbs);
                                for (int xx = ix0; xx < ix1; ++xx) {
                                    const int sxAbs = xSrc + xx + srcOriginX;
                                    if (sxAbs < 0 || sxAbs >= src->width) continue;
                                    const std::uint32_t p = r[sxAbs];
                                    sum[0] += p & 0xFF; sum[1] += (p >> 8) & 0xFF; sum[2] += (p >> 16) & 0xFF; ++n;
                                }
                            }
                            if (n == 0) continue;
                            S = static_cast<std::uint32_t>(sum[0] / n) | (static_cast<std::uint32_t>(sum[1] / n) << 8)
                                | (static_cast<std::uint32_t>(sum[2] / n) << 16);
                        } else {
                            const double fx = (lx + 0.5) * wSrc / wDst - 0.5;
                            const double fyy = (ly + 0.5) * hSrc / hDst - 0.5;
                            int ax = static_cast<int>(std::floor(fx)), ay = static_cast<int>(std::floor(fyy));
                            const double tx = fx - ax, ty = fyy - ay;
                            const auto sample = [&](int sx, int syy) -> std::uint32_t {
                                sx = std::clamp(sx, 0, wSrc - 1); syy = std::clamp(syy, 0, hSrc - 1);
                                const int ax2 = xSrc + sx + srcOriginX, ay2 = ySrc + syy + srcOriginY;
                                if (ax2 < 0 || ay2 < 0 || ax2 >= src->width || ay2 >= src->height) return 0;
                                return src->row(ay2)[ax2];
                            };
                            const std::uint32_t p00 = sample(ax, ay), p10 = sample(ax + 1, ay), p01 = sample(ax, ay + 1), p11 = sample(ax + 1, ay + 1);
                            std::uint32_t result = 0;
                            for (int shift = 0; shift < 24; shift += 8) {
                                const double c00 = (p00 >> shift) & 0xFF, c10 = (p10 >> shift) & 0xFF, c01 = (p01 >> shift) & 0xFF, c11 = (p11 >> shift) & 0xFF;
                                const double top = c00 + (c10 - c00) * tx, bottom = c01 + (c11 - c01) * tx;
                                result |= static_cast<std::uint32_t>(std::lround(top + (bottom - top) * ty)) << shift;
                            }
                            S = result;
                        }
                        (void)fy;
                    } else {
                        const int sx = identity ? xSrc + lx : xSrc + static_cast<int>(std::floor((lx + 0.5) * wSrc / wDst));
                        const int sxAbs = sx + srcOriginX;
                        if (sxAbs < 0 || sxAbs >= src->width) continue;
                        S = srcRow[sxAbs];
                    }
                }
                std::uint32_t& D = out[x];
                D = code == 0xCC ? S : rop3(code, pattern, S, D);
            }
        }
    });
}

int dibStride(int width, int bitCount) { return ((width * bitCount + 31) / 32) * 4; }

// Wraps or converts packed DIB bits into a 32-bit surface view.
bool surfaceFromDib(const BITMAPINFO* info, const void* bits, Surface& view, std::vector<std::uint32_t>& scratch, int rowsAvailable = -1) {
    if (!info || !bits) return false;
    const BITMAPINFOHEADER& h = info->bmiHeader;
    const int width = h.biWidth;
    const int height = std::abs(h.biHeight);
    if (width <= 0 || height <= 0) return false;
    const bool bottomUp = h.biHeight > 0;
    const int rows = rowsAvailable < 0 ? height : std::min(rowsAvailable, height);
    if (h.biBitCount == 32 && (h.biCompression == BI_RGB || h.biCompression == BI_BITFIELDS)) {
        view = {static_cast<std::uint8_t*>(const_cast<void*>(bits)), width, rows, width * 4, bottomUp};
        return true;
    }
    const int stride = dibStride(width, h.biBitCount);
    scratch.assign(static_cast<std::size_t>(width) * rows, 0);
    const auto* palette = reinterpret_cast<const RGBQUAD*>(reinterpret_cast<const std::uint8_t*>(info) + h.biSize);
    for (int r = 0; r < rows; ++r) {
        const auto* in = static_cast<const std::uint8_t*>(bits) + static_cast<std::ptrdiff_t>(r) * stride;
        const int visualRow = bottomUp ? (rows - 1 - r) : r;
        std::uint32_t* out = scratch.data() + static_cast<std::size_t>(visualRow) * width;
        for (int x = 0; x < width; ++x) {
            std::uint32_t p = 0;
            switch (h.biBitCount) {
            case 24: p = in[x * 3] | (in[x * 3 + 1] << 8) | (in[x * 3 + 2] << 16); break;
            case 16: { const unsigned v = in[x * 2] | (in[x * 2 + 1] << 8);
                const unsigned r5 = (v >> 10) & 31, g5 = (v >> 5) & 31, b5 = v & 31;
                p = ((b5 << 3) | (b5 >> 2)) | (((g5 << 3) | (g5 >> 2)) << 8) | (((r5 << 3) | (r5 >> 2)) << 16); break; }
            case 8: { const RGBQUAD& q = palette[in[x]]; p = q.rgbBlue | (q.rgbGreen << 8) | (q.rgbRed << 16); break; }
            case 4: { const int idx = (x & 1) ? (in[x / 2] & 0xF) : (in[x / 2] >> 4); const RGBQUAD& q = palette[idx];
                p = q.rgbBlue | (q.rgbGreen << 8) | (q.rgbRed << 16); break; }
            case 1: { const int idx = (in[x / 8] >> (7 - (x & 7))) & 1; const RGBQUAD& q = palette[idx];
                p = q.rgbBlue | (q.rgbGreen << 8) | (q.rgbRed << 16); break; }
            default: return false;
            }
            out[x] = p;
        }
    }
    view = {reinterpret_cast<std::uint8_t*>(scratch.data()), width, rows, width * 4, false};
    return true;
}

Bitmap* newBitmap(int width, int height, bool topDown = true) {
    auto* bitmap = new Bitmap;
    bitmap->storage.assign(static_cast<std::size_t>(std::max(1, width)) * std::max(1, height), 0);
    bitmap->surface = {reinterpret_cast<std::uint8_t*>(bitmap->storage.data()), std::max(1, width), std::max(1, height),
        std::max(1, width) * 4, !topDown};
    bitmap->dib.biSize = sizeof(BITMAPINFOHEADER);
    bitmap->dib.biWidth = std::max(1, width);
    bitmap->dib.biHeight = topDown ? -std::max(1, height) : std::max(1, height);
    bitmap->dib.biPlanes = 1;
    bitmap->dib.biBitCount = 32;
    registerHandle(bitmap);
    return bitmap;
}
} // namespace
} // namespace w32

using namespace w32;

// ------------------------------------------------------------------ DC lifetime
namespace w32 {
Dc* newDc(DcKind kind) {
    auto* dc = new Dc;
    dc->dcKind = kind;
    dc->state.pen = stockObject(BLACK_PEN);
    dc->state.brush = stockObject(WHITE_BRUSH);
    dc->state.font = stockObject(SYSTEM_FONT);
    dc->state.bitmap = stock().defaultBitmap;
    registerHandle(dc);
    return dc;
}
void deleteDcObject(Dc* dc) {
    if (!dc) return;
    if (auto* bitmap = lookup<Bitmap>(dc->state.bitmap, Kind::Bitmap); bitmap && bitmap->selectedInto == dc) bitmap->selectedInto = nullptr;
    if (dc->screenBitmap) { unregisterHandle(dc->screenBitmap); delete dc->screenBitmap; }
    unregisterHandle(dc);
    delete dc;
}
HDC createWindowDc(Window* window, const Region& visibleClient) {
    Dc* dc = newDc(DcKind::Window);
    dc->window = window;
    dc->visible = visibleClient;
    if (window && window->cls && window->cls->builtin && window->font) dc->state.font = window->font;
    return reinterpret_cast<HDC>(dc);
}
HDC createScreenDc() {
    Dc* dc = newDc(DcKind::Screen);
    dc->screenBitmap = new Bitmap;
    dc->screenBitmap->storage.assign(1, 0);
    dc->screenBitmap->surface = {reinterpret_cast<std::uint8_t*>(dc->screenBitmap->storage.data()), 1, 1, 4, false};
    registerHandle(dc->screenBitmap);
    return reinterpret_cast<HDC>(dc);
}
} // namespace w32

HDC CreateCompatibleDC(HDC) { return reinterpret_cast<HDC>(newDc(DcKind::Memory)); }
BOOL DeleteDC(HDC handle) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    deleteDcObject(dc);
    return TRUE;
}
int SaveDC(HDC handle) {
    Dc* dc = dcFrom(handle);
    if (!dc) return 0;
    dc->saved.push_back(dc->state);
    return static_cast<int>(dc->saved.size());
}
BOOL RestoreDC(HDC handle, int saved) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    const int depth = static_cast<int>(dc->saved.size());
    const int target = saved < 0 ? depth + saved + 1 : saved;
    if (target < 1 || target > depth) return FALSE;
    const HGDIOBJ previousBitmap = dc->state.bitmap;
    dc->state = dc->saved[target - 1];
    dc->saved.resize(target - 1);
    if (dc->dcKind == DcKind::Memory && previousBitmap != dc->state.bitmap) {
        if (auto* b = lookup<Bitmap>(previousBitmap, Kind::Bitmap); b && b->selectedInto == dc) b->selectedInto = nullptr;
        if (auto* b = lookup<Bitmap>(dc->state.bitmap, Kind::Bitmap)) b->selectedInto = dc;
    }
    dc->invalidateClip();
    return TRUE;
}
HWND WindowFromDC(HDC handle) {
    Dc* dc = dcFrom(handle);
    return dc && dc->dcKind == DcKind::Window ? handleOf(dc->window) : nullptr;
}
BOOL GdiFlush() { return TRUE; }
DWORD GdiSetBatchLimit(DWORD) { return 1; }

// ------------------------------------------------------------------ objects
HGDIOBJ SelectObject(HDC handle, HGDIOBJ object) {
    Dc* dc = dcFrom(handle);
    if (!dc || !object || !isLive(object)) return nullptr;
    auto* header = static_cast<Header*>(object);
    HGDIOBJ previous = nullptr;
    switch (header->kind) {
    case Kind::Pen: previous = dc->state.pen; dc->state.pen = object; break;
    case Kind::Brush: previous = dc->state.brush; dc->state.brush = object; break;
    case Kind::Font: previous = dc->state.font; dc->state.font = object; break;
    case Kind::Bitmap: {
        if (dc->dcKind != DcKind::Memory) return nullptr;
        auto* bitmap = static_cast<Bitmap*>(header);
        if (bitmap->selectedInto && bitmap->selectedInto != dc && !bitmap->stock) return nullptr;
        previous = dc->state.bitmap;
        if (auto* old = lookup<Bitmap>(previous, Kind::Bitmap); old && old->selectedInto == dc) old->selectedInto = nullptr;
        if (!bitmap->stock) bitmap->selectedInto = dc;
        dc->state.bitmap = object;
        dc->invalidateClip();
        break;
    }
    case Kind::Region: {
        auto* region = static_cast<RegionObject*>(header);
        dc->state.clip = region->region;
        dc->invalidateClip();
        return reinterpret_cast<HGDIOBJ>(static_cast<std::intptr_t>(region->region.complexity()));
    }
    default: return nullptr;
    }
    return previous;
}
BOOL DeleteObject(HGDIOBJ object) {
    if (!object || !isLive(object)) return FALSE;
    auto* header = static_cast<Header*>(object);
    switch (header->kind) {
    case Kind::Pen: if (static_cast<Pen*>(header)->stock) return TRUE; break;
    case Kind::Brush: if (static_cast<Brush*>(header)->stock || static_cast<Brush*>(header)->sysColor >= 0) return TRUE; break;
    case Kind::Font: if (static_cast<Font*>(header)->stock) return TRUE; break;
    case Kind::Bitmap: {
        auto* bitmap = static_cast<Bitmap*>(header);
        if (bitmap->stock) return TRUE;
        if (bitmap->selectedInto) return FALSE;
        break;
    }
    case Kind::Region: break;
    default: return FALSE;
    }
    unregisterHandle(header);
    delete header;
    return TRUE;
}
HGDIOBJ GetStockObject(int index) { return stockObject(index); }
HGDIOBJ GetCurrentObject(HDC handle, UINT type) {
    Dc* dc = dcFrom(handle);
    if (!dc) return nullptr;
    switch (type) {
    case OBJ_PEN: return dc->state.pen;
    case OBJ_BRUSH: return dc->state.brush;
    case OBJ_FONT: return dc->state.font;
    case OBJ_BITMAP: return dc->state.bitmap;
    default: return nullptr;
    }
}
DWORD GetObjectType(HGDIOBJ object) {
    if (!object || !isLive(object)) return 0;
    switch (static_cast<Header*>(object)->kind) {
    case Kind::Pen: return OBJ_PEN;
    case Kind::Brush: return OBJ_BRUSH;
    case Kind::Font: return OBJ_FONT;
    case Kind::Bitmap: return OBJ_BITMAP;
    case Kind::Region: return OBJ_REGION;
    case Kind::Dc: return static_cast<Dc*>(object)->dcKind == DcKind::Memory ? OBJ_MEMDC : OBJ_DC;
    default: return 0;
    }
}
int GetObjectW(HGDIOBJ object, int size, LPVOID out) {
    if (!object || !isLive(object)) return 0;
    auto* header = static_cast<Header*>(object);
    switch (header->kind) {
    case Kind::Bitmap: {
        auto* bitmap = static_cast<Bitmap*>(header);
        BITMAP facts{};
        facts.bmWidth = bitmap->surface.width; facts.bmHeight = bitmap->surface.height;
        facts.bmWidthBytes = bitmap->surface.width * 4; facts.bmPlanes = 1; facts.bmBitsPixel = 32;
        facts.bmBits = bitmap->isDib ? bitmap->surface.bits : nullptr;
        if (!out) return size >= static_cast<int>(sizeof(DIBSECTION)) && bitmap->isDib ? sizeof(DIBSECTION) : sizeof(BITMAP);
        if (size >= static_cast<int>(sizeof(DIBSECTION)) && bitmap->isDib) {
            DIBSECTION section{};
            section.dsBm = facts; section.dsBmih = bitmap->dib;
            std::memcpy(out, &section, sizeof(section));
            return sizeof(DIBSECTION);
        }
        if (size < static_cast<int>(sizeof(BITMAP))) return 0;
        std::memcpy(out, &facts, sizeof(facts));
        return sizeof(BITMAP);
    }
    case Kind::Pen: {
        auto* pen = static_cast<Pen*>(header);
        if (!out) return sizeof(LOGPEN);
        if (size < static_cast<int>(sizeof(LOGPEN))) return 0;
        LOGPEN log{static_cast<UINT>(pen->style), {pen->width, 0}, pen->color};
        std::memcpy(out, &log, sizeof(log));
        return sizeof(LOGPEN);
    }
    case Kind::Brush: {
        auto* brush = static_cast<Brush*>(header);
        if (!out) return sizeof(LOGBRUSH);
        if (size < static_cast<int>(sizeof(LOGBRUSH))) return 0;
        LOGBRUSH log{static_cast<UINT>(brush->style), brush->color, 0};
        std::memcpy(out, &log, sizeof(log));
        return sizeof(LOGBRUSH);
    }
    case Kind::Font: {
        auto* font = static_cast<Font*>(header);
        if (!out) return sizeof(LOGFONTW);
        const int copy = std::min<int>(size, sizeof(LOGFONTW));
        std::memcpy(out, &font->log, static_cast<std::size_t>(copy));
        return copy;
    }
    default: return 0;
    }
}

HBITMAP CreateCompatibleBitmap(HDC, int width, int height) {
    if (width <= 0 || height <= 0) return nullptr;
    return reinterpret_cast<HBITMAP>(newBitmap(width, height));
}
HBITMAP CreateBitmap(int width, int height, UINT, UINT bitCount, const void* bits) {
    if (width <= 0 || height <= 0) return nullptr;
    Bitmap* bitmap = newBitmap(width, height);
    if (bits && bitCount == 32) std::memcpy(bitmap->storage.data(), bits, bitmap->storage.size() * 4);
    return reinterpret_cast<HBITMAP>(bitmap);
}
HBITMAP CreateDIBSection(HDC, const BITMAPINFO* info, UINT, void** bits, HANDLE, DWORD) {
    if (bits) *bits = nullptr;
    if (!info) return nullptr;
    const BITMAPINFOHEADER& h = info->bmiHeader;
    if (h.biWidth <= 0 || h.biHeight == 0 || h.biBitCount != 32) { SetLastError(ERROR_INVALID_PARAMETER); return nullptr; }
    const int width = h.biWidth, height = std::abs(h.biHeight);
    if (static_cast<long long>(width) * height > (1LL << 28)) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
    Bitmap* bitmap = newBitmap(width, height, h.biHeight < 0);
    bitmap->isDib = true;
    bitmap->dib = h;
    bitmap->dib.biSizeImage = static_cast<DWORD>(width * 4 * height);
    if (bits) *bits = bitmap->storage.data();
    return reinterpret_cast<HBITMAP>(bitmap);
}
int GetDIBits(HDC, HBITMAP handle, UINT start, UINT lines, LPVOID bits, LPBITMAPINFO info, UINT) {
    auto* bitmap = lookup<Bitmap>(handle, Kind::Bitmap);
    if (!bitmap || !info) return 0;
    BITMAPINFOHEADER& h = info->bmiHeader;
    if (!bits) {
        h.biWidth = bitmap->surface.width;
        h.biHeight = bitmap->surface.height;
        h.biPlanes = 1; h.biBitCount = 32; h.biCompression = BI_RGB;
        h.biSizeImage = static_cast<DWORD>(bitmap->surface.width * 4 * bitmap->surface.height);
        return 1;
    }
    if (h.biBitCount != 32 || h.biWidth != bitmap->surface.width) return 0;
    const int height = bitmap->surface.height;
    const bool topDown = h.biHeight < 0;
    int copied = 0;
    for (UINT i = 0; i < lines; ++i) {
        const int dibRow = static_cast<int>(start + i); // DIB scan index (bottom-up numbering unless top-down)
        if (dibRow >= height) break;
        const int visual = topDown ? dibRow : (height - 1 - dibRow);
        std::memcpy(static_cast<std::uint8_t*>(bits) + static_cast<std::size_t>(i) * h.biWidth * 4,
            bitmap->surface.row(visual), static_cast<std::size_t>(h.biWidth) * 4);
        ++copied;
    }
    return copied;
}
int SetDIBits(HDC, HBITMAP handle, UINT start, UINT lines, const void* bits, const BITMAPINFO* info, UINT) {
    auto* bitmap = lookup<Bitmap>(handle, Kind::Bitmap);
    if (!bitmap || !info || !bits) return 0;
    Surface view; std::vector<std::uint32_t> scratch;
    BITMAPINFO header = *info;
    if (!surfaceFromDib(info, bits, view, scratch)) return 0;
    (void)header;
    const int height = bitmap->surface.height;
    const bool topDown = info->bmiHeader.biHeight < 0;
    int copied = 0;
    for (UINT i = 0; i < lines; ++i) {
        const int dibRow = static_cast<int>(start + i);
        if (dibRow >= height || dibRow >= view.height) break;
        const int visual = topDown ? dibRow : (height - 1 - dibRow);
        const int sourceVisual = topDown ? dibRow : (view.height - 1 - dibRow);
        std::memcpy(bitmap->surface.row(visual), view.row(sourceVisual),
            static_cast<std::size_t>(std::min(view.width, bitmap->surface.width)) * 4);
        ++copied;
    }
    return copied;
}

HBRUSH CreateSolidBrush(COLORREF color) {
    auto* brush = new Brush; brush->color = color & 0x00FFFFFFu;
    registerHandle(brush);
    return reinterpret_cast<HBRUSH>(brush);
}
HBRUSH CreateBrushIndirect(const LOGBRUSH* log) {
    if (!log) return nullptr;
    auto* brush = new Brush; brush->style = log->lbStyle == BS_NULL ? BS_NULL : BS_SOLID; brush->color = log->lbColor & 0x00FFFFFFu;
    registerHandle(brush);
    return reinterpret_cast<HBRUSH>(brush);
}
HPEN CreatePen(int style, int width, COLORREF color) {
    auto* pen = new Pen; pen->style = style & 0x0F; pen->width = std::max(0, width); pen->color = color & 0x00FFFFFFu;
    registerHandle(pen);
    return reinterpret_cast<HPEN>(pen);
}
COLORREF SetDCBrushColor(HDC handle, COLORREF color) {
    Dc* dc = dcFrom(handle); if (!dc) return CLR_INVALID;
    const COLORREF previous = dc->state.dcBrushColor; dc->state.dcBrushColor = color & 0x00FFFFFFu; return previous;
}
COLORREF GetDCBrushColor(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.dcBrushColor : CLR_INVALID; }
COLORREF SetDCPenColor(HDC handle, COLORREF color) {
    Dc* dc = dcFrom(handle); if (!dc) return CLR_INVALID;
    const COLORREF previous = dc->state.dcPenColor; dc->state.dcPenColor = color & 0x00FFFFFFu; return previous;
}
COLORREF GetDCPenColor(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.dcPenColor : CLR_INVALID; }

// ------------------------------------------------------------------ clipping
int SelectClipRgn(HDC handle, HRGN region) { return ExtSelectClipRgn(handle, region, RGN_COPY); }
int ExtSelectClipRgn(HDC handle, HRGN regionHandle, int mode) {
    Dc* dc = dcFrom(handle);
    if (!dc) return ERROR;
    auto* region = lookup<RegionObject>(regionHandle, Kind::Region);
    if (!region) {
        if (mode != RGN_COPY) return ERROR;
        dc->state.clip.reset();
    } else if (mode == RGN_COPY || !dc->state.clip) {
        if (mode == RGN_COPY || mode == RGN_AND || mode == RGN_OR) dc->state.clip = region->region;
        else if (mode == RGN_DIFF) {
            const Surface s = dc->surface();
            dc->state.clip = Region::combine(Region::fromRect(-32768, -32768, 32767, 32767), region->region, RGN_DIFF);
            (void)s;
        } else dc->state.clip = region->region;
    } else {
        dc->state.clip = Region::combine(*dc->state.clip, region->region, mode);
    }
    dc->invalidateClip();
    const Region clip = dc->effectiveClip();
    return clip.complexity();
}
int IntersectClipRect(HDC handle, int left, int top, int right, int bottom) {
    Dc* dc = dcFrom(handle);
    if (!dc) return ERROR;
    const RECT device = logicalToDeviceRect(*dc, left, top, right, bottom);
    const Region rect = Region::fromRect(device.left, device.top, device.right, device.bottom);
    dc->state.clip = dc->state.clip ? Region::combine(*dc->state.clip, rect, RGN_AND) : rect;
    dc->invalidateClip();
    return dc->effectiveClip().complexity();
}
int ExcludeClipRect(HDC handle, int left, int top, int right, int bottom) {
    Dc* dc = dcFrom(handle);
    if (!dc) return ERROR;
    const RECT device = logicalToDeviceRect(*dc, left, top, right, bottom);
    const Region rect = Region::fromRect(device.left, device.top, device.right, device.bottom);
    const Region base = dc->state.clip ? *dc->state.clip : Region::fromRect(-32768, -32768, 32767, 32767);
    dc->state.clip = Region::combine(base, rect, RGN_DIFF);
    dc->invalidateClip();
    return dc->effectiveClip().complexity();
}
int GetClipBox(HDC handle, LPRECT rect) {
    Dc* dc = dcFrom(handle);
    if (!dc || !rect) return ERROR;
    Region clip = dc->effectiveClip();
    const POINT o = dc->deviceOrigin();
    clip.offset(-o.x, -o.y);
    const RECT box = clip.bounds();
    const POINT a = dc->toLogical(box.left, box.top), b = dc->toLogical(box.right, box.bottom);
    *rect = normalized({a.x, a.y, b.x, b.y});
    return clip.complexity();
}
BOOL PtVisible(HDC handle, int x, int y) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    const POINT device = dc->toDevice(x, y), o = dc->deviceOrigin();
    return dc->effectiveClip().contains(device.x + o.x, device.y + o.y) ? TRUE : FALSE;
}
int GetClipRgn(HDC handle, HRGN regionHandle) {
    Dc* dc = dcFrom(handle);
    auto* region = lookup<RegionObject>(regionHandle, Kind::Region);
    if (!dc || !region) return -1;
    if (!dc->state.clip) return 0;
    region->region = *dc->state.clip;
    return 1;
}
BOOL FillRgn(HDC handle, HRGN regionHandle, HBRUSH brushHandle) {
    Dc* dc = dcFrom(handle);
    auto* region = lookup<RegionObject>(regionHandle, Kind::Region);
    Brush* brush = lookup<Brush>(brushHandle, Kind::Brush);
    if (!dc || !region || !brush) return FALSE;
    if (brush->style == BS_NULL) return TRUE;
    Region device = region->region;
    if (dc->state.mapMode == MM_TEXT) device.offset(dc->state.viewportOrg.x - dc->state.windowOrg.x, dc->state.viewportOrg.y - dc->state.windowOrg.y);
    fillRegionSolid(*dc, device, brushColor(*dc, brush));
    return TRUE;
}

// ------------------------------------------------------------------ state
#define W32_STATE_PAIR(Setter, Getter, Type, field, invalid) \
    Type Setter(HDC handle, Type value) { Dc* dc = dcFrom(handle); if (!dc) return invalid; const Type old = dc->state.field; dc->state.field = value; return old; } \
    Type Getter(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.field : invalid; }
COLORREF SetBkColor(HDC handle, COLORREF value) { Dc* dc = dcFrom(handle); if (!dc) return CLR_INVALID; const COLORREF old = dc->state.bkColor; dc->state.bkColor = value & 0x00FFFFFFu; return old; }
COLORREF GetBkColor(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.bkColor : CLR_INVALID; }
COLORREF SetTextColor(HDC handle, COLORREF value) { Dc* dc = dcFrom(handle); if (!dc) return CLR_INVALID; const COLORREF old = dc->state.textColor; dc->state.textColor = value & 0x00FFFFFFu; return old; }
COLORREF GetTextColor(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.textColor : CLR_INVALID; }
W32_STATE_PAIR(SetBkMode, GetBkMode, int, bkMode, 0)
W32_STATE_PAIR(SetTextAlign, GetTextAlign, UINT, textAlign, GDI_ERROR)
W32_STATE_PAIR(SetROP2, GetROP2, int, rop2, 0)
W32_STATE_PAIR(SetStretchBltMode, GetStretchBltMode, int, stretchMode, 0)
W32_STATE_PAIR(SetGraphicsMode, GetGraphicsMode, int, graphicsMode, 0)
W32_STATE_PAIR(SetLayout, GetLayout, DWORD, layout, GDI_ERROR)
W32_STATE_PAIR(SetArcDirection, GetArcDirection, int, arcDirection, 0)
int SetPolyFillMode(HDC handle, int value) { Dc* dc = dcFrom(handle); if (!dc) return 0; const int old = dc->state.polyFillMode; dc->state.polyFillMode = value; return old; }
int GetPolyFillMode(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.polyFillMode : 0; }
int SetICMMode(HDC handle, int mode) {
    Dc* dc = dcFrom(handle); if (!dc) return 0;
    if (mode == ICM_QUERY) return dc->state.icmMode;
    const int old = dc->state.icmMode; dc->state.icmMode = mode; return old ? old : ICM_OFF;
}
int SetMapMode(HDC handle, int mode) {
    Dc* dc = dcFrom(handle); if (!dc) return 0;
    const int old = dc->state.mapMode;
    dc->state.mapMode = mode;
    if (mode == MM_TEXT) { dc->state.windowExt = {1, 1}; dc->state.viewportExt = {1, 1}; }
    return old;
}
int GetMapMode(HDC handle) { Dc* dc = dcFrom(handle); return dc ? dc->state.mapMode : 0; }
static BOOL setPoint(HDC handle, POINT DcState::*field, int x, int y, LPPOINT previous) {
    Dc* dc = dcFrom(handle); if (!dc) return FALSE;
    if (previous) *previous = dc->state.*field;
    dc->state.*field = {x, y};
    return TRUE;
}
static BOOL getPoint(HDC handle, POINT DcState::*field, LPPOINT out) {
    Dc* dc = dcFrom(handle); if (!dc || !out) return FALSE;
    *out = dc->state.*field;
    return TRUE;
}
BOOL SetBrushOrgEx(HDC dc, int x, int y, LPPOINT previous) { return setPoint(dc, &DcState::brushOrg, x, y, previous); }
BOOL SetViewportOrgEx(HDC dc, int x, int y, LPPOINT previous) { return setPoint(dc, &DcState::viewportOrg, x, y, previous); }
BOOL GetViewportOrgEx(HDC dc, LPPOINT point) { return getPoint(dc, &DcState::viewportOrg, point); }
BOOL SetWindowOrgEx(HDC dc, int x, int y, LPPOINT previous) { return setPoint(dc, &DcState::windowOrg, x, y, previous); }
BOOL GetWindowOrgEx(HDC dc, LPPOINT point) { return getPoint(dc, &DcState::windowOrg, point); }
BOOL OffsetViewportOrgEx(HDC handle, int x, int y, LPPOINT previous) {
    Dc* dc = dcFrom(handle); if (!dc) return FALSE;
    if (previous) *previous = dc->state.viewportOrg;
    dc->state.viewportOrg.x += x; dc->state.viewportOrg.y += y;
    return TRUE;
}
BOOL SetViewportExtEx(HDC handle, int x, int y, LPSIZE previous) {
    Dc* dc = dcFrom(handle); if (!dc) return FALSE;
    if (previous) *previous = dc->state.viewportExt;
    if (dc->state.mapMode == MM_TEXT) return TRUE;
    if (x == 0 || y == 0) return FALSE;
    dc->state.viewportExt = {x, y};
    return TRUE;
}
BOOL SetWindowExtEx(HDC handle, int x, int y, LPSIZE previous) {
    Dc* dc = dcFrom(handle); if (!dc) return FALSE;
    if (previous) *previous = dc->state.windowExt;
    if (dc->state.mapMode == MM_TEXT) return TRUE;
    if (x == 0 || y == 0) return FALSE;
    dc->state.windowExt = {x, y};
    return TRUE;
}
BOOL GetViewportExtEx(HDC handle, LPSIZE size) { Dc* dc = dcFrom(handle); if (!dc || !size) return FALSE; *size = dc->state.viewportExt; return TRUE; }
BOOL GetWindowExtEx(HDC handle, LPSIZE size) { Dc* dc = dcFrom(handle); if (!dc || !size) return FALSE; *size = dc->state.windowExt; return TRUE; }
BOOL SetWorldTransform(HDC, const XFORM*) { return FALSE; }
BOOL GetWorldTransform(HDC, XFORM* transform) { if (!transform) return FALSE; *transform = {1, 0, 0, 1, 0, 0}; return TRUE; }
BOOL ModifyWorldTransform(HDC, const XFORM*, DWORD mode) { return mode == MWT_IDENTITY; }
BOOL GetCurrentPositionEx(HDC dc, LPPOINT point) { return getPoint(dc, &DcState::current, point); }
int GetDeviceCaps(HDC handle, int index) {
    Dc* dc = dcFrom(handle);
    const Surface s = dc ? dc->surface() : Surface{};
    switch (index) {
    case HORZRES: return dc && dc->dcKind != DcKind::Screen ? s.width : GetSystemMetrics(SM_CXSCREEN);
    case VERTRES: return dc && dc->dcKind != DcKind::Screen ? s.height : GetSystemMetrics(SM_CYSCREEN);
    case HORZSIZE: return GetSystemMetrics(SM_CXSCREEN) * 254 / 960;
    case VERTSIZE: return GetSystemMetrics(SM_CYSCREEN) * 254 / 960;
    case BITSPIXEL: return 32;
    case PLANES: return 1;
    case LOGPIXELSX: case LOGPIXELSY: return 96;
    case RASTERCAPS: return 0x0001 | 0x0008 | 0x0800; // RC_BITBLT | RC_BITMAP64 | RC_STRETCHBLT
    default: return 0;
    }
}

// ------------------------------------------------------------------ blits
BOOL BitBlt(HDC dstHandle, int x, int y, int cx, int cy, HDC srcHandle, int x1, int y1, DWORD rop) {
    Dc* dst = dcFrom(dstHandle);
    if (!dst) return FALSE;
    Dc* src = dcFrom(srcHandle);
    const RECT d = logicalToDeviceRect(*dst, x, y, x + cx, y + cy);
    Surface view;
    POINT sOrigin{0, 0};
    int sx = x1, sy = y1, sw = cx, sh = cy;
    if (src) {
        view = src->surface();
        sOrigin = src->deviceOrigin();
        const RECT s = logicalToDeviceRect(*src, x1, y1, x1 + cx, y1 + cy);
        sx = s.left; sy = s.top; sw = s.right - s.left; sh = s.bottom - s.top;
    }
    stretchCore(*dst, d.left, d.top, d.right - d.left, d.bottom - d.top, src ? &view : nullptr, sOrigin.x, sOrigin.y,
        sx, sy, sw, sh, rop, COLORONCOLOR);
    return TRUE;
}
BOOL StretchBlt(HDC dstHandle, int xDest, int yDest, int wDest, int hDest, HDC srcHandle, int xSrc, int ySrc, int wSrc, int hSrc, DWORD rop) {
    Dc* dst = dcFrom(dstHandle);
    if (!dst) return FALSE;
    Dc* src = dcFrom(srcHandle);
    const POINT a = dst->toDevice(xDest, yDest), b = dst->toDevice(xDest + wDest, yDest + hDest);
    Surface view; POINT sOrigin{0, 0};
    POINT sa{xSrc, ySrc}, sb{xSrc + wSrc, ySrc + hSrc};
    if (src) { view = src->surface(); sOrigin = src->deviceOrigin(); sa = src->toDevice(xSrc, ySrc); sb = src->toDevice(xSrc + wSrc, ySrc + hSrc); }
    stretchCore(*dst, a.x, a.y, b.x - a.x, b.y - a.y, src ? &view : nullptr, sOrigin.x, sOrigin.y,
        sa.x, sa.y, sb.x - sa.x, sb.y - sa.y, rop, dst->state.stretchMode);
    return TRUE;
}
BOOL PatBlt(HDC handle, int x, int y, int width, int height, DWORD rop) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    const POINT a = dc->toDevice(x, y), b = dc->toDevice(x + width, y + height);
    stretchCore(*dc, a.x, a.y, b.x - a.x, b.y - a.y, nullptr, 0, 0, 0, 0, 0, 0, rop, COLORONCOLOR);
    return TRUE;
}
int StretchDIBits(HDC handle, int xDest, int yDest, int destWidth, int destHeight, int xSrc, int ySrc,
    int srcWidth, int srcHeight, const void* bits, const BITMAPINFO* info, UINT, DWORD rop) {
    Dc* dc = dcFrom(handle);
    if (!dc || !info) return 0;
    Surface view; std::vector<std::uint32_t> scratch;
    if (!surfaceFromDib(info, bits, view, scratch)) return 0;
    // DIB source coordinates are measured from the bottom-left for bottom-up DIBs.
    int sy = ySrc;
    if (info->bmiHeader.biHeight > 0) sy = view.height - ySrc - srcHeight;
    const POINT a = dc->toDevice(xDest, yDest), b = dc->toDevice(xDest + destWidth, yDest + destHeight);
    stretchCore(*dc, a.x, a.y, b.x - a.x, b.y - a.y, &view, 0, 0, xSrc, sy, srcWidth, srcHeight, rop, dc->state.stretchMode);
    return std::abs(srcHeight);
}
int SetDIBitsToDevice(HDC handle, int xDest, int yDest, DWORD width, DWORD height, int xSrc, int ySrc,
    UINT startScan, UINT scanLines, const void* bits, const BITMAPINFO* info, UINT) {
    Dc* dc = dcFrom(handle);
    if (!dc || !info || !bits) return 0;
    const BITMAPINFOHEADER& h = info->bmiHeader;
    const int fullHeight = std::abs(h.biHeight);
    const bool bottomUp = h.biHeight > 0;
    Surface view; std::vector<std::uint32_t> scratch;
    BITMAPINFO partial = *info;
    partial.bmiHeader.biHeight = bottomUp ? static_cast<std::int32_t>(scanLines) : -static_cast<std::int32_t>(scanLines);
    if (!surfaceFromDib(bottomUp ? &partial : info, bits, view, scratch, static_cast<int>(scanLines))) return 0;
    // Visual row of buffer row 0 inside the complete DIB.
    int visualTop = 0;
    if (bottomUp) visualTop = fullHeight - static_cast<int>(startScan) - static_cast<int>(scanLines);
    else visualTop = static_cast<int>(startScan);
    int sy = bottomUp ? fullHeight - ySrc - static_cast<int>(height) : ySrc;
    sy -= visualTop;
    const POINT a = dc->toDevice(xDest, yDest);
    stretchCore(*dc, a.x, a.y, static_cast<int>(width), static_cast<int>(height), &view, 0, 0, xSrc, sy,
        static_cast<int>(width), static_cast<int>(height), SRCCOPY, COLORONCOLOR);
    return static_cast<int>(scanLines);
}
BOOL GdiAlphaBlend(HDC dstHandle, int xDst, int yDst, int wDst, int hDst, HDC srcHandle, int xSrc, int ySrc, int wSrc, int hSrc, BLENDFUNCTION blend) {
    Dc* dst = dcFrom(dstHandle);
    Dc* src = dcFrom(srcHandle);
    if (!dst || !src || wDst <= 0 || hDst <= 0 || wSrc <= 0 || hSrc <= 0) return FALSE;
    const Surface target = dst->surface(), source = src->surface();
    if (!target.valid() || !source.valid()) return FALSE;
    const POINT a = dst->toDevice(xDst, yDst), b = dst->toDevice(xDst + wDst, yDst + hDst);
    const POINT o = dst->deviceOrigin(), so = src->deviceOrigin();
    const POINT sa = src->toDevice(xSrc, ySrc);
    const int dw = b.x - a.x, dh = b.y - a.y;
    if (dw <= 0 || dh <= 0) return FALSE;
    if (sa.x + so.x < 0 || sa.y + so.y < 0 || sa.x + so.x + wSrc > source.width || sa.y + so.y + hSrc > source.height) return FALSE;
    const RECT dest{a.x + o.x, a.y + o.y, a.x + o.x + dw, a.y + o.y + dh};
    const unsigned constant = blend.SourceConstantAlpha;
    const bool perPixel = (blend.AlphaFormat & AC_SRC_ALPHA) != 0;
    dst->effectiveClip().forEachRect([&](int cl, int ct, int cr, int cb) {
        const RECT area = intersect(dest, {cl, ct, cr, cb});
        if (emptyRect(area)) return;
        for (int y = area.top; y < area.bottom; ++y) {
            const int sy = sa.y + so.y + ((y - dest.top) * hSrc) / dh;
            const std::uint32_t* in = source.row(sy);
            std::uint32_t* out = target.row(y);
            for (int x = area.left; x < area.right; ++x) {
                const std::uint32_t s = in[sa.x + so.x + ((x - dest.left) * wSrc) / dw];
                const std::uint32_t d = out[x];
                std::uint32_t result = 0;
                if (perPixel) {
                    const unsigned sA = ((s >> 24) * constant + 127) / 255;
                    for (int shift = 0; shift < 32; shift += 8) {
                        const unsigned sc = (((s >> shift) & 0xFF) * constant + 127) / 255;
                        const unsigned dc = (d >> shift) & 0xFF;
                        result |= std::min(255u, sc + (dc * (255 - sA) + 127) / 255) << shift;
                    }
                } else {
                    for (int shift = 0; shift < 32; shift += 8) {
                        const unsigned sc = (s >> shift) & 0xFF, dc = (d >> shift) & 0xFF;
                        result |= ((sc * constant + dc * (255 - constant) + 127) / 255) << shift;
                    }
                }
                out[x] = result;
            }
        }
    });
    return TRUE;
}
BOOL GdiTransparentBlt(HDC dstHandle, int xDst, int yDst, int wDst, int hDst, HDC srcHandle, int xSrc, int ySrc, int wSrc, int hSrc, UINT transparent) {
    Dc* dst = dcFrom(dstHandle);
    Dc* src = dcFrom(srcHandle);
    if (!dst || !src || wDst <= 0 || hDst <= 0 || wSrc <= 0 || hSrc <= 0) return FALSE;
    const Surface target = dst->surface(), source = src->surface();
    if (!target.valid() || !source.valid()) return FALSE;
    const POINT a = dst->toDevice(xDst, yDst), o = dst->deviceOrigin(), so = src->deviceOrigin();
    const POINT sa = src->toDevice(xSrc, ySrc);
    const std::uint32_t key = pixelFromColor(transparent);
    const RECT dest{a.x + o.x, a.y + o.y, a.x + o.x + wDst, a.y + o.y + hDst};
    dst->effectiveClip().forEachRect([&](int cl, int ct, int cr, int cb) {
        const RECT area = intersect(dest, {cl, ct, cr, cb});
        if (emptyRect(area)) return;
        for (int y = area.top; y < area.bottom; ++y) {
            const int sy = sa.y + so.y + ((y - dest.top) * hSrc) / hDst;
            if (sy < 0 || sy >= source.height) continue;
            const std::uint32_t* in = source.row(sy);
            std::uint32_t* out = target.row(y);
            for (int x = area.left; x < area.right; ++x) {
                const int sx = sa.x + so.x + ((x - dest.left) * wSrc) / wDst;
                if (sx < 0 || sx >= source.width) continue;
                const std::uint32_t s = in[sx];
                if ((s & 0x00FFFFFFu) != key) out[x] = s;
            }
        }
    });
    return TRUE;
}

// ------------------------------------------------------------------ shapes
int FillRect(HDC handle, const RECT* rect, HBRUSH brushHandle) {
    Dc* dc = dcFrom(handle);
    if (!dc || !rect) return 0;
    HGDIOBJ object = brushHandle;
    // (HBRUSH)(COLOR_xxx + 1) system color brushes.
    const auto value = reinterpret_cast<std::uintptr_t>(brushHandle);
    if (value > 0 && value <= 31) object = GetSysColorBrush(static_cast<int>(value - 1));
    Brush* brush = lookup<Brush>(object, Kind::Brush);
    if (!brush) return 0;
    if (brush->style == BS_NULL) return 1;
    fillRectDevice(*dc, logicalToDeviceRect(*dc, rect->left, rect->top, rect->right, rect->bottom), brushColor(*dc, brush));
    return 1;
}
int FrameRect(HDC handle, const RECT* rect, HBRUSH brushHandle) {
    Dc* dc = dcFrom(handle);
    Brush* brush = lookup<Brush>(brushHandle, Kind::Brush);
    if (!dc || !rect || !brush) return 0;
    if (brush->style == BS_NULL) return 1;
    const RECT d = logicalToDeviceRect(*dc, rect->left, rect->top, rect->right, rect->bottom);
    if (emptyRect(d)) return 1;
    const COLORREF color = brushColor(*dc, brush);
    fillRectDevice(*dc, {d.left, d.top, d.right, d.top + 1}, color);
    fillRectDevice(*dc, {d.left, d.bottom - 1, d.right, d.bottom}, color);
    fillRectDevice(*dc, {d.left, d.top, d.left + 1, d.bottom}, color);
    fillRectDevice(*dc, {d.right - 1, d.top, d.right, d.bottom}, color);
    return 1;
}
BOOL InvertRect(HDC handle, const RECT* rect) {
    Dc* dc = dcFrom(handle);
    if (!dc || !rect) return FALSE;
    fillRectDevice(*dc, logicalToDeviceRect(*dc, rect->left, rect->top, rect->right, rect->bottom), 0, R2_NOT);
    return TRUE;
}
namespace {
// Fills `interior` (device region) with the brush and strokes `outline` with the pen.
void fillAndStroke(Dc& dc, const Region& interiorDevice, const std::vector<POINT>& outlineLogical, bool closed) {
    Brush* brush = lookup<Brush>(dc.state.brush, Kind::Brush);
    if (brush && brush->style != BS_NULL) {
        Region surfaceRegion = interiorDevice;
        const POINT o = dc.deviceOrigin();
        surfaceRegion.offset(o.x, o.y);
        fillRegionWith(dc, surfaceRegion, brushColor(dc, brush), dc.state.rop2);
    }
    Pen* pen = currentPen(dc);
    if (!pen || pen->style == PS_NULL || outlineLogical.size() < 2) return;
    for (std::size_t i = 0; i + 1 < outlineLogical.size(); ++i) strokeLogicalLine(dc, outlineLogical[i], outlineLogical[i + 1]);
    if (closed) strokeLogicalLine(dc, outlineLogical.back(), outlineLogical.front());
}
std::vector<POINT> ellipsePoints(double cx, double cy, double rx, double ry, int segments) {
    std::vector<POINT> points;
    for (int i = 0; i < segments; ++i) {
        const double angle = 2.0 * 3.14159265358979323846 * i / segments;
        points.push_back({static_cast<LONG>(std::lround(cx + rx * std::cos(angle))), static_cast<LONG>(std::lround(cy + ry * std::sin(angle)))});
    }
    return points;
}
} // namespace
BOOL Rectangle(HDC handle, int left, int top, int right, int bottom) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    RECT r = normalized({left, top, right, bottom});
    Pen* pen = currentPen(*dc);
    const bool outlined = pen && pen->style != PS_NULL;
    const RECT d = logicalToDeviceRect(*dc, r.left, r.top, r.right, r.bottom);
    if (emptyRect(d)) return TRUE;
    const RECT inner = outlined ? RECT{d.left + 1, d.top + 1, d.right - 1, d.bottom - 1} : RECT{d.left, d.top, d.right - 1, d.bottom - 1};
    Brush* brush = lookup<Brush>(dc->state.brush, Kind::Brush);
    if (brush && brush->style != BS_NULL && !emptyRect(inner)) {
        const RECT s = toSurface(*dc, inner);
        fillRegionWith(*dc, Region::fromRect(s.left, s.top, s.right, s.bottom), brushColor(*dc, brush), dc->state.rop2);
    }
    if (outlined) {
        const COLORREF color = penColor(*dc, pen);
        const int w = std::max(1, penDeviceWidth(*dc, pen));
        for (int i = 0; i < w; ++i) {
            const RECT ring{d.left + i, d.top + i, d.right - i, d.bottom - i};
            if (emptyRect(ring)) break;
            const RECT rs = toSurface(*dc, ring);
            Region frame = Region::combine(Region::fromRect(rs.left, rs.top, rs.right, rs.bottom),
                Region::fromRect(rs.left + 1, rs.top + 1, rs.right - 1, rs.bottom - 1), RGN_DIFF);
            fillRegionWith(*dc, frame, color, dc->state.rop2);
        }
    }
    return TRUE;
}
BOOL RoundRect(HDC handle, int left, int top, int right, int bottom, int width, int height) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    const RECT d = logicalToDeviceRect(*dc, left, top, right, bottom);
    const int ew = std::min<int>(std::abs(dc->scaleX(width)), d.right - d.left), eh = std::min<int>(std::abs(dc->scaleY(height)), d.bottom - d.top);
    if (ew < 2 || eh < 2) return Rectangle(handle, left, top, right, bottom);
    const int r = d.right - 1, b = d.bottom - 1;
    Region shape = Region::fromRect(d.left + ew / 2, d.top, r - ew / 2, b);
    shape = Region::combine(shape, Region::fromRect(d.left, d.top + eh / 2, r, b - eh / 2), RGN_OR);
    shape = Region::combine(shape, Region::fromEllipse(d.left, d.top, d.left + ew, d.top + eh), RGN_OR);
    shape = Region::combine(shape, Region::fromEllipse(r - ew, d.top, r, d.top + eh), RGN_OR);
    shape = Region::combine(shape, Region::fromEllipse(d.left, b - eh, d.left + ew, b), RGN_OR);
    shape = Region::combine(shape, Region::fromEllipse(r - ew, b - eh, r, b), RGN_OR);
    Brush* brush = lookup<Brush>(dc->state.brush, Kind::Brush);
    Pen* pen = currentPen(*dc);
    const POINT o = dc->deviceOrigin();
    if (pen && pen->style != PS_NULL) {
        Region surfaceShape = shape; surfaceShape.offset(o.x, o.y);
        fillRegionWith(*dc, surfaceShape, penColor(*dc, pen), dc->state.rop2);
        Region inner = shape;
        // Shrink by one pixel: intersect with copies shifted in four directions.
        for (const POINT delta : {POINT{1, 0}, POINT{-1, 0}, POINT{0, 1}, POINT{0, -1}}) {
            Region moved = shape; moved.offset(delta.x, delta.y);
            inner = Region::combine(inner, moved, RGN_AND);
        }
        shape = inner;
    }
    if (brush && brush->style != BS_NULL) {
        shape.offset(o.x, o.y);
        fillRegionWith(*dc, shape, brushColor(*dc, brush), dc->state.rop2);
    }
    return TRUE;
}
BOOL Ellipse(HDC handle, int left, int top, int right, int bottom) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    const RECT d = logicalToDeviceRect(*dc, left, top, right, bottom);
    if (d.right - d.left < 2 || d.bottom - d.top < 2) return TRUE;
    Region shape = Region::fromEllipse(d.left, d.top, d.right - 1, d.bottom - 1);
    Pen* pen = currentPen(*dc);
    Brush* brush = lookup<Brush>(dc->state.brush, Kind::Brush);
    const POINT o = dc->deviceOrigin();
    if (pen && pen->style != PS_NULL) {
        const int w = penDeviceWidth(*dc, pen);
        Region inner = Region::fromEllipse(d.left + w, d.top + w, d.right - 1 - w, d.bottom - 1 - w);
        Region ring = Region::combine(shape, inner, RGN_DIFF);
        ring.offset(o.x, o.y);
        fillRegionWith(*dc, ring, penColor(*dc, pen), dc->state.rop2);
        shape = inner;
    }
    if (brush && brush->style != BS_NULL) {
        shape.offset(o.x, o.y);
        fillRegionWith(*dc, shape, brushColor(*dc, brush), dc->state.rop2);
    }
    return TRUE;
}
BOOL Polygon(HDC handle, const POINT* points, int count) {
    Dc* dc = dcFrom(handle);
    if (!dc || !points || count < 2) return FALSE;
    std::vector<POINT> device(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) device[i] = dc->toDevice(points[i]);
    const Region interior = Region::fromPolygon(device.data(), count, dc->state.polyFillMode);
    fillAndStroke(*dc, interior, std::vector<POINT>(points, points + count), true);
    return TRUE;
}
BOOL Polyline(HDC handle, const POINT* points, int count) {
    Dc* dc = dcFrom(handle);
    if (!dc || !points || count < 2) return FALSE;
    for (int i = 0; i + 1 < count; ++i) strokeLogicalLine(*dc, points[i], points[i + 1]);
    return TRUE;
}
BOOL PolyPolyline(HDC handle, const POINT* points, const DWORD* counts, DWORD polylines) {
    if (!points || !counts) return FALSE;
    std::size_t offset = 0;
    for (DWORD i = 0; i < polylines; ++i) {
        if (!Polyline(handle, points + offset, static_cast<int>(counts[i]))) return FALSE;
        offset += counts[i];
    }
    return TRUE;
}
BOOL MoveToEx(HDC handle, int x, int y, LPPOINT previous) { return setPoint(handle, &DcState::current, x, y, previous); }
BOOL LineTo(HDC handle, int x, int y) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    strokeLogicalLine(*dc, dc->state.current, {x, y});
    dc->state.current = {x, y};
    return TRUE;
}
COLORREF SetPixel(HDC handle, int x, int y, COLORREF color) {
    Dc* dc = dcFrom(handle);
    if (!dc) return CLR_INVALID;
    const POINT d = dc->toDevice(x, y), o = dc->deviceOrigin();
    const Surface s = dc->surface();
    if (!dc->effectiveClip().contains(d.x + o.x, d.y + o.y)) return CLR_INVALID;
    std::uint32_t* p = pixelAt(s, d.x + o.x, d.y + o.y);
    if (!p) return CLR_INVALID;
    *p = pixelFromColor(color);
    return color & 0x00FFFFFFu;
}
BOOL SetPixelV(HDC handle, int x, int y, COLORREF color) { return SetPixel(handle, x, y, color) != CLR_INVALID; }
COLORREF GetPixel(HDC handle, int x, int y) {
    Dc* dc = dcFrom(handle);
    if (!dc) return CLR_INVALID;
    const POINT d = dc->toDevice(x, y), o = dc->deviceOrigin();
    if (!dc->effectiveClip().contains(d.x + o.x, d.y + o.y)) return CLR_INVALID;
    const std::uint32_t* p = pixelAt(dc->surface(), d.x + o.x, d.y + o.y);
    return p ? colorFromPixel(*p) : CLR_INVALID;
}
BOOL DrawFrameControl(HDC handle, LPRECT rect, UINT type, UINT state) {
    Dc* dc = dcFrom(handle);
    if (!dc || !rect) return FALSE;
    (void)type;
    const bool pushed = (state & 0x0200) != 0; // DFCS_PUSHED
    const RECT d = logicalToDeviceRect(*dc, rect->left, rect->top, rect->right, rect->bottom);
    fillRectDevice(*dc, d, GetSysColor(COLOR_BTNFACE));
    const COLORREF light = pushed ? RGB(105, 105, 105) : RGB(255, 255, 255);
    const COLORREF dark = pushed ? RGB(255, 255, 255) : RGB(105, 105, 105);
    fillRectDevice(*dc, {d.left, d.top, d.right, d.top + 1}, light);
    fillRectDevice(*dc, {d.left, d.top, d.left + 1, d.bottom}, light);
    fillRectDevice(*dc, {d.left, d.bottom - 1, d.right, d.bottom}, dark);
    fillRectDevice(*dc, {d.right - 1, d.top, d.right, d.bottom}, dark);
    return TRUE;
}
BOOL DrawFocusRect(HDC handle, const RECT* rect) {
    Dc* dc = dcFrom(handle);
    if (!dc || !rect) return FALSE;
    const RECT d = logicalToDeviceRect(*dc, rect->left, rect->top, rect->right, rect->bottom);
    const Surface s = dc->surface();
    const POINT o = dc->deviceOrigin();
    const Region clip = dc->effectiveClip();
    const auto flip = [&](int x, int y) {
        if (!clip.contains(x + o.x, y + o.y)) return;
        if (std::uint32_t* p = pixelAt(s, x + o.x, y + o.y)) *p ^= 0x00FFFFFFu;
    };
    for (int x = d.left; x < d.right; x += 2) { flip(x, d.top); flip(x, d.bottom - 1); }
    for (int y = d.top + 2; y < d.bottom - 1; y += 2) { flip(d.left, y); flip(d.right - 1, y); }
    return TRUE;
}

// ------------------------------------------------------------------ images
HANDLE LoadImageW(HINSTANCE, LPCWSTR name, UINT type, int, int, UINT flags) {
    if (type == IMAGE_CURSOR || type == IMAGE_ICON) {
        if (isIntResource(name)) return LoadCursorW(nullptr, name);
        return nullptr;
    }
    if (type != IMAGE_BITMAP || !(flags & LR_LOADFROMFILE) || !name || isIntResource(name)) return nullptr;
    std::ifstream file(toUtf8(name), std::ios::binary);
    if (!file) return nullptr;
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) || bytes[0] != 'B' || bytes[1] != 'M') return nullptr;
    BITMAPFILEHEADER fileHeader{};
    std::memcpy(&fileHeader, bytes.data(), sizeof(fileHeader));
    const auto* info = reinterpret_cast<const BITMAPINFO*>(bytes.data() + sizeof(BITMAPFILEHEADER));
    BITMAPINFOHEADER header = info->bmiHeader;
    if (header.biSize < 40 || fileHeader.bfOffBits >= bytes.size()) return nullptr;
    if (header.biCompression != BI_RGB && !(header.biCompression == BI_BITFIELDS && (header.biBitCount == 32 || header.biBitCount == 16))) return nullptr;
    // Palette entries follow the (possibly larger) header.
    std::vector<std::uint8_t> infoCopy(bytes.begin() + sizeof(BITMAPFILEHEADER), bytes.begin() + fileHeader.bfOffBits);
    auto* normalizedInfo = reinterpret_cast<BITMAPINFO*>(infoCopy.data());
    const int width = header.biWidth, height = std::abs(header.biHeight);
    if (width <= 0 || height <= 0) return nullptr;
    const std::size_t needed = static_cast<std::size_t>(dibStride(width, header.biBitCount)) * height;
    if (fileHeader.bfOffBits + needed > bytes.size()) return nullptr;
    Surface view; std::vector<std::uint32_t> scratch;
    if (!surfaceFromDib(normalizedInfo, bytes.data() + fileHeader.bfOffBits, view, scratch)) return nullptr;
    Bitmap* bitmap = newBitmap(width, height, true);
    bitmap->isDib = (flags & LR_CREATEDIBSECTION) != 0;
    for (int y = 0; y < height; ++y) {
        std::uint32_t* out = bitmap->surface.row(y);
        const std::uint32_t* in = view.row(y);
        for (int x = 0; x < width; ++x) out[x] = in[x] & 0x00FFFFFFu;
    }
    return reinterpret_cast<HANDLE>(bitmap);
}

// ------------------------------------------------------------------ metafiles (recording unsupported)
HDC CreateEnhMetaFileW(HDC, LPCWSTR, const RECT*, LPCWSTR) { SetLastError(ERROR_NOT_SUPPORTED); return nullptr; }
HENHMETAFILE CloseEnhMetaFile(HDC) { return nullptr; }
BOOL DeleteEnhMetaFile(HENHMETAFILE) { return FALSE; }
BOOL EnumEnhMetaFile(HDC, HENHMETAFILE, ENHMFENUMPROC, LPVOID, const RECT*) { return FALSE; }
BOOL PlayEnhMetaFile(HDC, HENHMETAFILE, const RECT*) { return FALSE; }
BOOL PlayEnhMetaFileRecord(HDC, HANDLETABLE*, const ENHMETARECORD*, UINT) { return FALSE; }
UINT GetEnhMetaFileBits(HENHMETAFILE, UINT, LPBYTE) { return 0; }
BOOL GdiComment(HDC, UINT, const BYTE*) { return FALSE; }
