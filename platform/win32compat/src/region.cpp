// ConcordRTS Win32 compatibility layer: GDI regions.
#include "internal.h"
#include <algorithm>
#include <climits>
#include <cmath>

namespace w32 {

Region Region::fromRect(int l, int t, int r, int b) {
    Region region;
    if (l > r) std::swap(l, r);
    if (t > b) std::swap(t, b);
    if (l < r && t < b) region.bands.push_back({t, b, {l, r}});
    return region;
}

RECT Region::bounds() const {
    if (bands.empty()) return {0, 0, 0, 0};
    RECT box{INT_MAX, bands.front().top, INT_MIN, bands.back().bottom};
    for (const Band& band : bands) {
        box.left = std::min<LONG>(box.left, band.xs.front());
        box.right = std::max<LONG>(box.right, band.xs.back());
    }
    return box;
}

bool Region::contains(int x, int y) const {
    for (const Band& band : bands) {
        if (y < band.top) return false;
        if (y >= band.bottom) continue;
        for (std::size_t i = 0; i + 1 < band.xs.size(); i += 2)
            if (x >= band.xs[i] && x < band.xs[i + 1]) return true;
        return false;
    }
    return false;
}

void Region::offset(int dx, int dy) {
    for (Band& band : bands) {
        band.top += dy; band.bottom += dy;
        for (int& x : band.xs) x += dx;
    }
}

int Region::complexity() const {
    if (bands.empty()) return NULLREGION;
    return (bands.size() == 1 && bands.front().xs.size() == 2) ? SIMPLEREGION : COMPLEXREGION;
}

void Region::normalize() {
    std::vector<Band> merged;
    for (Band& band : bands) {
        if (band.xs.empty() || band.top >= band.bottom) continue;
        if (!merged.empty() && merged.back().bottom == band.top && merged.back().xs == band.xs)
            merged.back().bottom = band.bottom;
        else
            merged.push_back(std::move(band));
    }
    bands = std::move(merged);
}

namespace {
const std::vector<int>* intervalsAt(const Region& region, int y) {
    for (const Band& band : region.bands) {
        if (y < band.top) return nullptr;
        if (y < band.bottom) return &band.xs;
    }
    return nullptr;
}
std::vector<int> combineIntervals(const std::vector<int>* a, const std::vector<int>* b, int mode) {
    static const std::vector<int> none;
    const std::vector<int>& left = a ? *a : none;
    const std::vector<int>& right = b ? *b : none;
    std::vector<int> edges;
    edges.reserve(left.size() + right.size());
    edges.insert(edges.end(), left.begin(), left.end());
    edges.insert(edges.end(), right.begin(), right.end());
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    const auto inside = [](const std::vector<int>& xs, int x) {
        for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
            if (x < xs[i]) return false;
            if (x < xs[i + 1]) return true;
        }
        return false;
    };
    std::vector<int> out;
    for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
        const int x0 = edges[i], x1 = edges[i + 1];
        const bool inA = inside(left, x0), inB = inside(right, x0);
        bool on = false;
        switch (mode) {
        case RGN_AND: on = inA && inB; break;
        case RGN_OR: on = inA || inB; break;
        case RGN_XOR: on = inA != inB; break;
        case RGN_DIFF: on = inA && !inB; break;
        default: on = inA; break;
        }
        if (!on) continue;
        if (!out.empty() && out.back() == x0) out.back() = x1;
        else { out.push_back(x0); out.push_back(x1); }
    }
    return out;
}
} // namespace

Region Region::combine(const Region& a, const Region& b, int mode) {
    if (mode == RGN_COPY) return a;
    std::vector<int> ys;
    for (const Band& band : a.bands) { ys.push_back(band.top); ys.push_back(band.bottom); }
    for (const Band& band : b.bands) { ys.push_back(band.top); ys.push_back(band.bottom); }
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    Region out;
    for (std::size_t i = 0; i + 1 < ys.size(); ++i) {
        const int top = ys[i], bottom = ys[i + 1];
        auto xs = combineIntervals(intervalsAt(a, top), intervalsAt(b, top), mode);
        if (!xs.empty()) out.bands.push_back({top, bottom, std::move(xs)});
    }
    out.normalize();
    return out;
}

Region Region::fromPolygon(const POINT* points, int count, int fillMode) {
    Region region;
    if (!points || count < 3) return region;
    int minY = INT_MAX, maxY = INT_MIN;
    for (int i = 0; i < count; ++i) { minY = std::min<int>(minY, points[i].y); maxY = std::max<int>(maxY, points[i].y); }
    struct Crossing { double x; int winding; };
    std::vector<Crossing> crossings;
    for (int y = minY; y < maxY; ++y) {
        const double sampleY = y + 0.5;
        crossings.clear();
        for (int i = 0; i < count; ++i) {
            const POINT& p0 = points[i];
            const POINT& p1 = points[(i + 1) % count];
            if (p0.y == p1.y) continue;
            const bool down = p1.y > p0.y;
            const double y0 = down ? p0.y : p1.y, y1 = down ? p1.y : p0.y;
            if (sampleY < y0 || sampleY >= y1) continue;
            const double x0 = down ? p0.x : p1.x, x1 = down ? p1.x : p0.x;
            crossings.push_back({x0 + (sampleY - y0) * (x1 - x0) / (y1 - y0), down ? 1 : -1});
        }
        std::sort(crossings.begin(), crossings.end(), [](const Crossing& l, const Crossing& r) { return l.x < r.x; });
        std::vector<int> xs;
        int winding = 0;
        for (std::size_t i = 0; i + 1 < crossings.size(); ++i) {
            winding += crossings[i].winding;
            const bool inside = fillMode == WINDING ? winding != 0 : (i % 2) == 0;
            if (!inside) continue;
            const int x0 = static_cast<int>(std::ceil(crossings[i].x - 0.5));
            const int x1 = static_cast<int>(std::ceil(crossings[i + 1].x - 0.5));
            if (x1 <= x0) continue;
            if (!xs.empty() && xs.back() >= x0) xs.back() = std::max(xs.back(), x1);
            else { xs.push_back(x0); xs.push_back(x1); }
        }
        if (!xs.empty()) region.bands.push_back({y, y + 1, std::move(xs)});
    }
    region.normalize();
    return region;
}

Region Region::fromEllipse(int l, int t, int r, int b) {
    Region region;
    if (l > r) std::swap(l, r);
    if (t > b) std::swap(t, b);
    if (r - l < 1 || b - t < 1) return region;
    const double cx = (l + r) / 2.0, cy = (t + b) / 2.0;
    const double rx = (r - l) / 2.0, ry = (b - t) / 2.0;
    for (int y = t; y < b; ++y) {
        const double dy = (y + 0.5 - cy) / ry;
        const double span = 1.0 - dy * dy;
        if (span <= 0) continue;
        const double half = rx * std::sqrt(span);
        const int x0 = static_cast<int>(std::lround(cx - half));
        const int x1 = static_cast<int>(std::lround(cx + half));
        if (x1 > x0) region.bands.push_back({y, y + 1, {x0, x1}});
    }
    region.normalize();
    return region;
}

} // namespace w32

using namespace w32;

static HRGN newRegion(Region region) {
    auto* object = new RegionObject;
    object->region = std::move(region);
    registerHandle(object);
    return reinterpret_cast<HRGN>(object);
}
static RegionObject* regionFrom(HRGN handle) { return lookup<RegionObject>(handle, Kind::Region); }

HRGN CreateRectRgn(int left, int top, int right, int bottom) { return newRegion(Region::fromRect(left, top, right, bottom)); }
HRGN CreateRectRgnIndirect(const RECT* rect) {
    return rect ? CreateRectRgn(rect->left, rect->top, rect->right, rect->bottom) : nullptr;
}
HRGN CreatePolygonRgn(const POINT* points, int count, int fillMode) {
    if (!points || count < 2) return nullptr;
    return newRegion(Region::fromPolygon(points, count, fillMode));
}
HRGN CreateEllipticRgn(int left, int top, int right, int bottom) { return newRegion(Region::fromEllipse(left, top, right, bottom)); }
int CombineRgn(HRGN destination, HRGN a, HRGN b, int mode) {
    auto* out = regionFrom(destination);
    auto* left = regionFrom(a);
    auto* right = mode == RGN_COPY ? left : regionFrom(b);
    if (!out || !left || !right) return ERROR;
    out->region = Region::combine(left->region, right->region, mode);
    return out->region.complexity();
}
BOOL SetRectRgn(HRGN handle, int left, int top, int right, int bottom) {
    auto* region = regionFrom(handle);
    if (!region) return FALSE;
    region->region = Region::fromRect(left, top, right, bottom);
    return TRUE;
}
int GetRgnBox(HRGN handle, LPRECT rect) {
    auto* region = regionFrom(handle);
    if (!region || !rect) return ERROR;
    *rect = region->region.bounds();
    return region->region.complexity();
}
BOOL PtInRegion(HRGN handle, int x, int y) {
    auto* region = regionFrom(handle);
    return region && region->region.contains(x, y);
}
int OffsetRgn(HRGN handle, int dx, int dy) {
    auto* region = regionFrom(handle);
    if (!region) return ERROR;
    region->region.offset(dx, dy);
    return region->region.complexity();
}
