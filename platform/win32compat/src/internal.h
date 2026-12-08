// ConcordRTS Win32 compatibility layer: shared internal state.
// Everything here is private to platform/win32compat/src.
#pragma once
#include <windows.h>
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace w32 {

// ---------------------------------------------------------------- strings
std::string toUtf8(std::wstring_view text);
std::string toUtf8(const wchar_t* text, int count = -1);
std::wstring fromUtf8(std::string_view text);
std::wstring fromAnsi(const char* text, int count = -1); // Windows "A" APIs: treat bytes as UTF-8
bool equalsIgnoreCase(std::wstring_view a, std::wstring_view b);
inline bool isIntResource(const void* p) { return (reinterpret_cast<std::uintptr_t>(p) >> 16) == 0; }

// ---------------------------------------------------------------- handles
// Every handle points to an object whose first member is a Header. The live
// registry lets IsWindow/GetObjectType reject stale or foreign values without
// dereferencing them.
constexpr std::uint32_t kMagic = 0x57334243u; // "CB3W"
enum class Kind : std::uint8_t { Window, Dc, Pen, Brush, Font, Bitmap, Region, Hook, Cursor, Event, File, Mapping, Other };
struct Header {
    std::uint32_t magic = kMagic;
    Kind kind;
    explicit Header(Kind k) : kind(k) {}
    virtual ~Header() { magic = 0; }
};
void registerHandle(Header* object);
void unregisterHandle(Header* object);
bool isLive(const void* handle);
template <class T> T* lookup(const void* handle, Kind kind) {
    if (!handle || !isLive(handle)) return nullptr;
    auto* header = static_cast<Header*>(const_cast<void*>(handle));
    return header->kind == kind ? static_cast<T*>(header) : nullptr;
}

// ---------------------------------------------------------------- pixels
// 32-bit surfaces store B,G,R,X bytes (Windows DIB order). GDI writes X=0.
inline std::uint32_t pixelFromColor(COLORREF c) {
    return ((c & 0xFFu) << 16) | (c & 0xFF00u) | ((c >> 16) & 0xFFu);
}
inline COLORREF colorFromPixel(std::uint32_t p) {
    return ((p >> 16) & 0xFFu) | (p & 0xFF00u) | ((p & 0xFFu) << 16);
}

struct Surface {
    std::uint8_t* bits = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;        // bytes between visually consecutive rows (positive)
    bool bottomUp = false; // DIB stored bottom row first
    bool valid() const { return bits && width > 0 && height > 0; }
    std::uint32_t* row(int y) const {
        const int stored = bottomUp ? (height - 1 - y) : y;
        return reinterpret_cast<std::uint32_t*>(bits + static_cast<std::ptrdiff_t>(stored) * stride);
    }
};

// ---------------------------------------------------------------- regions
// Y-banded rectangle lists (like GDI): bands sorted by top, non-overlapping;
// each band holds sorted, disjoint [x0,x1) pairs.
struct Band {
    int top = 0, bottom = 0;
    std::vector<int> xs;
};
struct Region {
    std::vector<Band> bands;
    static Region fromRect(int l, int t, int r, int b);
    static Region fromPolygon(const POINT* points, int count, int fillMode);
    static Region fromEllipse(int l, int t, int r, int b);
    bool empty() const { return bands.empty(); }
    RECT bounds() const;
    bool contains(int x, int y) const;
    void offset(int dx, int dy);
    int complexity() const; // NULLREGION / SIMPLEREGION / COMPLEXREGION
    static Region combine(const Region& a, const Region& b, int mode);
    void normalize();
    template <class F> void forEachRect(F&& f) const {
        for (const Band& band : bands)
            for (std::size_t i = 0; i + 1 < band.xs.size(); i += 2) f(band.xs[i], band.top, band.xs[i + 1], band.bottom);
    }
};

// ---------------------------------------------------------------- GDI objects
struct Pen final : Header {
    Pen() : Header(Kind::Pen) {}
    int style = PS_SOLID;
    int width = 1;
    COLORREF color = 0;
    bool stock = false;
    bool dcPen = false;
};
struct Brush final : Header {
    Brush() : Header(Kind::Brush) {}
    int style = BS_SOLID;
    COLORREF color = 0;
    bool stock = false;
    bool dcBrush = false;
    int sysColor = -1;
};
struct FontFace; // text.cpp
struct Font final : Header {
    Font() : Header(Kind::Font) {}
    LOGFONTW log{};
    bool stock = false;
    std::shared_ptr<FontFace> face; // resolved lazily (text.cpp)
    std::mutex faceLock;
};
struct Dc;
struct Bitmap final : Header {
    Bitmap() : Header(Kind::Bitmap) {}
    Surface surface;
    std::vector<std::uint32_t> storage; // when we own the pixels
    BITMAPINFOHEADER dib{};
    bool isDib = false;
    bool stock = false;
    Dc* selectedInto = nullptr;
};
struct RegionObject final : Header {
    RegionObject() : Header(Kind::Region) {}
    Region region;
};

// ---------------------------------------------------------------- DCs
struct Window;
struct DcState {
    HGDIOBJ pen = nullptr, brush = nullptr, font = nullptr, bitmap = nullptr;
    COLORREF textColor = 0, bkColor = 0xFFFFFF, dcBrushColor = 0xFFFFFF, dcPenColor = 0;
    int bkMode = OPAQUE, rop2 = R2_COPYPEN, stretchMode = BLACKONWHITE, mapMode = MM_TEXT, graphicsMode = GM_COMPATIBLE;
    int arcDirection = AD_COUNTERCLOCKWISE, polyFillMode = ALTERNATE, icmMode = ICM_OFF;
    UINT textAlign = TA_LEFT | TA_TOP;
    DWORD layout = 0;
    POINT viewportOrg{0, 0}, windowOrg{0, 0}, brushOrg{0, 0}, current{0, 0};
    SIZE viewportExt{1, 1}, windowExt{1, 1};
    std::optional<Region> clip; // device coordinates
};
enum class DcKind { Memory, Window, Screen };
struct Dc final : Header {
    Dc() : Header(Kind::Dc) {}
    DcKind dcKind = DcKind::Memory;
    Window* window = nullptr;   // window DCs
    bool paintDc = false;
    Region visible;             // device coordinates (window DCs), excludes children
    DcState state;
    std::vector<DcState> saved;
    Bitmap* screenBitmap = nullptr; // Screen DCs draw into a private 1x1 sink
    mutable bool clipDirty = true;
    mutable Region clipCache;
    mutable const void* clipKeyBits = nullptr;
    mutable int clipKeyWidth = 0, clipKeyHeight = 0;
    void invalidateClip() { clipDirty = true; }

    // Resolved per drawing call.
    Surface surface() const;
    POINT deviceOrigin() const;   // surface coordinates of device (0,0)
    Region effectiveClip() const; // surface coordinates
    POINT toDevice(int x, int y) const;
    POINT toDevice(POINT p) const { return toDevice(p.x, p.y); }
    int scaleX(int length) const;
    int scaleY(int length) const;
    POINT toLogical(int x, int y) const;
};
Dc* dcFrom(HDC dc);
std::uint32_t* pixelAt(const Surface& s, int x, int y);

// Stock objects (gdi.cpp)
HGDIOBJ stockObject(int index);
Brush* resolveBrush(Dc& dc, HGDIOBJ brush);
COLORREF brushColor(Dc& dc, Brush* brush);

// Raster helpers (gdi.cpp)
void fillRegionSolid(Dc& dc, const Region& deviceRegion, COLORREF color);
void fillRectDevice(Dc& dc, RECT deviceRect, COLORREF color, int rop2 = R2_COPYPEN);

// ---------------------------------------------------------------- text (text.cpp)
struct TextRun {
    int width = 0, height = 0;        // coverage bitmap size
    std::vector<std::uint8_t> alpha;  // coverage 0..255
    int advance = 0;                  // pen advance in pixels
};
struct FontMetrics {
    int height = 0, ascent = 0, descent = 0, internalLeading = 0, aveCharWidth = 0, maxCharWidth = 0, weight = 400;
};
Font* currentFont(Dc& dc);
FontMetrics fontMetrics(Font* font);
SIZE measureText(Font* font, std::wstring_view text);
std::shared_ptr<const TextRun> renderText(Font* font, std::wstring_view text);
bool fontHasGlyph(Font* font, char32_t ch);
void drawTextRun(Dc& dc, int x, int y, std::wstring_view text, const RECT* clipRect, UINT options, const RECT* opaqueRect);

// ---------------------------------------------------------------- windows (window.cpp)
struct WindowClass {
    std::wstring name;
    WNDPROC proc = nullptr;
    UINT style = 0;
    int clsExtra = 0, wndExtra = 0;
    HINSTANCE instance = nullptr;
    HICON icon = nullptr, iconSmall = nullptr;
    HCURSOR cursor = nullptr;
    HBRUSH background = nullptr;
    bool builtin = false;
    std::vector<std::uint8_t> extra;
};
struct ControlState { virtual ~ControlState() = default; };
struct Window final : Header {
    Window() : Header(Kind::Window) {}
    WindowClass* cls = nullptr;
    WNDPROC proc = nullptr;
    DWORD style = 0, exStyle = 0;
    std::wstring text;
    Window* parent = nullptr;          // WS_CHILD parent
    Window* owner = nullptr;           // owner of a top-level window
    std::vector<Window*> children;     // z-order: front() is topmost
    RECT rect{};                       // parent client coordinates (children) or screen points (top-level)
    LONG_PTR id = 0;                   // GWLP_ID / HMENU
    LONG_PTR userData = 0;
    HINSTANCE instance = nullptr;
    std::vector<std::uint8_t> extra;
    std::map<std::wstring, HANDLE> props;
    bool visible = false, enabled = true, destroying = false, destroyed = false;
    bool minimized = false, maximized = false;
    Region update;                     // client coordinates
    bool erasePending = false;
    bool internalPaint = false;
    HFONT font = nullptr;              // WM_SETFONT for controls
    std::unique_ptr<ControlState> control;
    DWORD threadId = 0;
    bool trackLeave = false;

    // Top-level presentation
    SDL_Window* sdl = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    int textureWidth = 0, textureHeight = 0;
    std::vector<std::uint32_t> backing;
    int backingWidth = 0, backingHeight = 0;
    bool dirty = false;

    bool isChild() const { return (style & WS_CHILD) != 0 && parent != nullptr; }
    int clientWidth() const { return rect.right - rect.left; }
    int clientHeight() const { return rect.bottom - rect.top; }
};
Window* windowFrom(HWND hwnd);
inline HWND handleOf(Window* w) { return reinterpret_cast<HWND>(w); }
Window* topLevelOf(Window* w);
POINT clientOriginInTop(Window* w);    // client (0,0) in top-level backing coordinates
Region visibleRegionInClient(Window* w); // client coordinates, excludes children and higher siblings
Surface backingSurface(Window* top);
void ensureBacking(Window* top);
void markDirty(Window* w);
void presentDirtyWindows();
bool isWindowReallyVisible(Window* w);
std::recursive_mutex& uiLock();

// builtin controls (controls.cpp)
void registerBuiltinControlClasses();
LRESULT CALLBACK buttonProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK staticProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK listBoxProc(HWND, UINT, WPARAM, LPARAM);

// SDL lifetime
void ensureSdlVideo();
void ensureSdlAudio();
std::uint64_t nowMs();

} // namespace w32
