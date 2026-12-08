// ConcordRTS Win32 compatibility layer: windows, messages, painting and input
// on SDL3. Top-level windows are SDL windows whose client area is a software
// back buffer; child windows are emulated inside their top-level's buffer.
#include "internal.h"
#include <commdlg.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>

namespace w32 {
HDC createWindowDc(Window* window, const Region& visibleClient);
HDC createScreenDc();
void deleteDcObject(Dc* dc);
bool eventWaitReady(void* handle);
std::size_t liveCount(Kind kind);

namespace {
struct Timer {
    HWND hwnd;
    UINT_PTR id;
    UINT elapse;
    TIMERPROC proc;
    std::uint64_t due;
};
struct Hook final : Header {
    Hook() : Header(Kind::Hook) {}
    int id = 0;
    HOOKPROC proc = nullptr;
};
struct Cursor final : Header {
    Cursor() : Header(Kind::Cursor) {}
    SDL_Cursor* cursor = nullptr;
    int resource = 0;
};

struct State {
    std::map<std::wstring, std::unique_ptr<WindowClass>> classes;
    std::vector<Window*> topLevels; // front() is topmost
    std::vector<Window*> graveyard;
    Window* focus = nullptr;
    Window* active = nullptr;
    Window* capture = nullptr;
    Window* hover = nullptr;
    std::deque<MSG> input;           // translated SDL input, UI thread only
    std::mutex postedLock;
    std::deque<MSG> posted;          // any thread
    bool quitPosted = false;
    int quitCode = 0;
    std::vector<Timer> timers;
    UINT_PTR nextTimerId = 0x7000;
    BYTE keyState[256]{};
    HCURSOR cursor = nullptr;
    int showCursorCount = 0;
    std::vector<Hook*> hooks;
    DWORD messageTime = 0;
    POINT messagePos{};
    bool appActive = false;
    float wheelRemainder = 0, hwheelRemainder = 0;
    std::optional<RECT> clipCursor;
    int sendDepth = 0;
};
State& S() { static State* s = new State; return *s; }

std::wstring classKey(LPCWSTR name) {
    if (!name) return {};
    if (isIntResource(name)) return L"#" + std::to_wstring(reinterpret_cast<std::uintptr_t>(name));
    std::wstring key(name);
    for (auto& c : key) c = static_cast<wchar_t>(std::towlower(c));
    return key;
}

std::uint32_t timeNow() { return static_cast<std::uint32_t>(nowMs()); }

void wakeUiThread() {
    if (!SDL_WasInit(SDL_INIT_EVENTS)) return;
    SDL_Event wake{};
    wake.type = SDL_EVENT_USER;
    SDL_PushEvent(&wake);
}

bool isDescendant(Window* ancestor, Window* w) {
    for (; w; w = w->isChild() ? w->parent : nullptr) if (w == ancestor) return true;
    return false;
}

POINT screenOrigin(Window* w) {
    POINT p{0, 0};
    for (; w; w = w->parent) {
        p.x += w->rect.left; p.y += w->rect.top;
        if (!w->isChild()) break;
    }
    return p;
}

LRESULT callHooks(int id, int code, WPARAM wParam, LPARAM lParam) {
    for (Hook* hook : std::vector<Hook*>(S().hooks)) {
        if (hook->id == id && hook->proc && isLive(hook)) {
            const LRESULT result = hook->proc(code, wParam, lParam);
            if (result) return result;
        }
    }
    return 0;
}
} // namespace

std::recursive_mutex& uiLock() { static auto* lock = new std::recursive_mutex; return *lock; }

void ensureSdlVideo() {
    static bool ready = [] {
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "1");
        SDL_SetHint(SDL_HINT_APP_NAME, "ConcordRTS");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            SDL_Log("ConcordRTS: SDL video init failed: %s", SDL_GetError());
            return false;
        }
        registerBuiltinControlClasses();
        return true;
    }();
    (void)ready;
}

Window* windowFrom(HWND hwnd) {
    Window* w = lookup<Window>(hwnd, Kind::Window);
    return (w && !w->destroyed) ? w : nullptr;
}
Window* topLevelOf(Window* w) {
    while (w && w->isChild()) w = w->parent;
    return w;
}
POINT clientOriginInTop(Window* w) {
    POINT p{0, 0};
    for (; w && w->isChild(); w = w->parent) { p.x += w->rect.left; p.y += w->rect.top; }
    return p;
}
bool isWindowReallyVisible(Window* w) {
    for (; w; w = w->isChild() ? w->parent : nullptr) {
        if (!w->visible || w->destroyed) return false;
        if (!w->isChild()) return !w->minimized;
    }
    return false;
}
Region visibleRegionInClient(Window* w) {
    if (!isWindowReallyVisible(w)) return {};
    const POINT origin = clientOriginInTop(w);
    Region r = Region::fromRect(origin.x, origin.y, origin.x + w->clientWidth(), origin.y + w->clientHeight());
    for (Window* c = w; c->isChild(); c = c->parent) {
        Window* p = c->parent;
        const POINT po = clientOriginInTop(p);
        r = Region::combine(r, Region::fromRect(po.x, po.y, po.x + p->clientWidth(), po.y + p->clientHeight()), RGN_AND);
        for (Window* sibling : p->children) {
            if (sibling == c) break;
            if (!sibling->visible) continue;
            r = Region::combine(r, Region::fromRect(po.x + sibling->rect.left, po.y + sibling->rect.top,
                po.x + sibling->rect.right, po.y + sibling->rect.bottom), RGN_DIFF);
        }
    }
    for (Window* child : w->children) {
        if (!child->visible) continue;
        r = Region::combine(r, Region::fromRect(origin.x + child->rect.left, origin.y + child->rect.top,
            origin.x + child->rect.right, origin.y + child->rect.bottom), RGN_DIFF);
    }
    r.offset(-origin.x, -origin.y);
    return r;
}
Surface backingSurface(Window* top) {
    if (!top || top->backing.empty()) return {};
    return {reinterpret_cast<std::uint8_t*>(top->backing.data()), top->backingWidth, top->backingHeight, top->backingWidth * 4, false};
}
void ensureBacking(Window* top) {
    if (!top) return;
    const int w = std::max(1, top->clientWidth()), h = std::max(1, top->clientHeight());
    if (top->backingWidth == w && top->backingHeight == h && !top->backing.empty()) return;
    std::vector<std::uint32_t> next(static_cast<std::size_t>(w) * h, 0);
    for (int y = 0; y < std::min(h, top->backingHeight); ++y)
        std::memcpy(next.data() + static_cast<std::size_t>(y) * w, top->backing.data() + static_cast<std::size_t>(y) * top->backingWidth,
            static_cast<std::size_t>(std::min(w, top->backingWidth)) * 4);
    top->backing.swap(next);
    top->backingWidth = w; top->backingHeight = h;
    top->dirty = true;
}
void markDirty(Window* w) {
    if (Window* top = topLevelOf(w)) top->dirty = true;
}
void presentDirtyWindows() {
    for (Window* top : S().topLevels) {
        if (!top->dirty || !top->sdl || !top->renderer || !top->visible || top->minimized) continue;
        top->dirty = false;
        ensureBacking(top);
        if (!top->texture || top->textureWidth != top->backingWidth || top->textureHeight != top->backingHeight) {
            if (top->texture) SDL_DestroyTexture(top->texture);
            top->texture = SDL_CreateTexture(top->renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                top->backingWidth, top->backingHeight);
            top->textureWidth = top->backingWidth; top->textureHeight = top->backingHeight;
        }
        if (!top->texture) continue;
        int outW = 0, outH = 0;
        SDL_GetCurrentRenderOutputSize(top->renderer, &outW, &outH);
        const bool integral = outW > 0 && outH > 0 && outW % top->backingWidth == 0 && outH % top->backingHeight == 0
            && outW / top->backingWidth == outH / top->backingHeight;
        SDL_SetTextureScaleMode(top->texture, integral ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
        SDL_UpdateTexture(top->texture, nullptr, top->backing.data(), top->backingWidth * 4);
        SDL_SetRenderDrawColor(top->renderer, 0, 0, 0, 255);
        SDL_RenderClear(top->renderer);
        SDL_RenderTexture(top->renderer, top->texture, nullptr, nullptr);
        SDL_RenderPresent(top->renderer);
    }
}

} // namespace w32

using namespace w32;

// ====================================================================== classes
ATOM RegisterClassExW(const WNDCLASSEXW* wc) {
    ensureSdlVideo();
    if (!wc || !wc->lpszClassName || !wc->lpfnWndProc) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    const std::wstring key = classKey(wc->lpszClassName);
    auto& classes = S().classes;
    if (auto found = classes.find(key); found != classes.end() && !found->second->builtin) {
        SetLastError(ERROR_CLASS_ALREADY_EXISTS);
        return 0;
    }
    auto cls = std::make_unique<WindowClass>();
    cls->name = isIntResource(wc->lpszClassName) ? key : std::wstring(wc->lpszClassName);
    cls->proc = wc->lpfnWndProc; cls->style = wc->style; cls->clsExtra = wc->cbClsExtra; cls->wndExtra = wc->cbWndExtra;
    cls->instance = wc->hInstance; cls->icon = wc->hIcon; cls->iconSmall = wc->hIconSm; cls->cursor = wc->hCursor;
    cls->background = wc->hbrBackground;
    cls->extra.assign(static_cast<std::size_t>(std::max(0, wc->cbClsExtra)), 0);
    classes[key] = std::move(cls);
    static ATOM next = 0xC000;
    return next++;
}
ATOM RegisterClassW(const WNDCLASSW* wc) {
    if (!wc) return 0;
    WNDCLASSEXW ex{};
    ex.cbSize = sizeof(ex); ex.style = wc->style; ex.lpfnWndProc = wc->lpfnWndProc; ex.cbClsExtra = wc->cbClsExtra;
    ex.cbWndExtra = wc->cbWndExtra; ex.hInstance = wc->hInstance; ex.hIcon = wc->hIcon; ex.hCursor = wc->hCursor;
    ex.hbrBackground = wc->hbrBackground; ex.lpszMenuName = wc->lpszMenuName; ex.lpszClassName = wc->lpszClassName;
    return RegisterClassExW(&ex);
}
BOOL UnregisterClassW(LPCWSTR className, HINSTANCE) {
    const std::wstring key = classKey(className);
    auto& classes = S().classes;
    auto found = classes.find(key);
    if (found == classes.end() || found->second->builtin) { SetLastError(ERROR_CLASS_DOES_NOT_EXIST); return FALSE; }
    // Keep the class object alive for windows that still reference it.
    static std::vector<std::unique_ptr<WindowClass>> retired;
    for (Window* top : S().topLevels) (void)top;
    retired.push_back(std::move(found->second));
    classes.erase(found);
    return TRUE;
}
namespace w32 {
void registerBuiltinClass(const wchar_t* name, WNDPROC proc, UINT style) {
    auto cls = std::make_unique<WindowClass>();
    cls->name = name; cls->proc = proc; cls->style = style; cls->builtin = true;
    S().classes[classKey(name)] = std::move(cls);
}
}
static WindowClass* findClass(LPCWSTR name) {
    ensureSdlVideo();
    auto& classes = S().classes;
    const auto found = classes.find(classKey(name));
    return found == classes.end() ? nullptr : found->second.get();
}
BOOL GetClassInfoExW(HINSTANCE, LPCWSTR className, WNDCLASSEXW* out) {
    WindowClass* cls = findClass(className);
    if (!cls || !out) { SetLastError(ERROR_CLASS_DOES_NOT_EXIST); return FALSE; }
    out->style = cls->style; out->lpfnWndProc = cls->proc; out->cbClsExtra = cls->clsExtra; out->cbWndExtra = cls->wndExtra;
    out->hInstance = cls->instance; out->hIcon = cls->icon; out->hCursor = cls->cursor; out->hbrBackground = cls->background;
    out->lpszMenuName = nullptr; out->lpszClassName = className; out->hIconSm = cls->iconSmall;
    return TRUE;
}
BOOL GetClassInfoW(HINSTANCE instance, LPCWSTR className, WNDCLASSW* out) {
    WNDCLASSEXW ex{};
    if (!out || !GetClassInfoExW(instance, className, &ex)) return FALSE;
    out->style = ex.style; out->lpfnWndProc = ex.lpfnWndProc; out->cbClsExtra = ex.cbClsExtra; out->cbWndExtra = ex.cbWndExtra;
    out->hInstance = ex.hInstance; out->hIcon = ex.hIcon; out->hCursor = ex.hCursor; out->hbrBackground = ex.hbrBackground;
    out->lpszMenuName = nullptr; out->lpszClassName = className;
    return TRUE;
}
int GetClassNameW(HWND hwnd, LPWSTR buffer, int count) {
    Window* w = windowFrom(hwnd);
    if (!w || !buffer || count <= 0) return 0;
    const std::wstring& name = w->cls->name;
    const int copy = std::min<int>(static_cast<int>(name.size()), count - 1);
    std::wmemcpy(buffer, name.data(), static_cast<std::size_t>(copy));
    buffer[copy] = 0;
    return copy;
}

// ====================================================================== messages (send)
LRESULT SendMessageW(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* w = windowFrom(hwnd);
    if (!w || !w->proc) return 0;
    ++S().sendDepth;
    const LRESULT result = w->proc(hwnd, message, wParam, lParam);
    --S().sendDepth;
    return result;
}
LRESULT CallWindowProcW(WNDPROC procedure, HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    return procedure ? procedure(hwnd, message, wParam, lParam) : 0;
}

// ====================================================================== invalidation helpers
namespace {
void invalidateClient(Window* w, const Region& client, bool erase) {
    if (!w || w->destroyed) return;
    const Region bounded = Region::combine(client, Region::fromRect(0, 0, w->clientWidth(), w->clientHeight()), RGN_AND);
    if (bounded.empty()) return;
    w->update = Region::combine(w->update, bounded, RGN_OR);
    w->erasePending = w->erasePending || erase;
}
void invalidateTree(Window* w, bool erase) {
    invalidateClient(w, Region::fromRect(0, 0, w->clientWidth(), w->clientHeight()), erase);
    for (Window* child : w->children) if (child->visible) invalidateTree(child, erase);
}
// Invalidate the area a child occupied in its parent (parent client coordinates).
void invalidateParentArea(Window* w, RECT area) {
    if (!w->isChild()) return;
    Window* parent = w->parent;
    invalidateClient(parent, Region::fromRect(area.left, area.top, area.right, area.bottom), true);
    // Siblings below the uncovered area must repaint too.
    for (Window* sibling : parent->children) {
        if (sibling == w || !sibling->visible) continue;
        RECT overlap{std::max(area.left, sibling->rect.left), std::max(area.top, sibling->rect.top),
            std::min(area.right, sibling->rect.right), std::min(area.bottom, sibling->rect.bottom)};
        if (overlap.right > overlap.left && overlap.bottom > overlap.top) {
            OffsetRect(&overlap, -sibling->rect.left, -sibling->rect.top);
            invalidateClient(sibling, Region::fromRect(overlap.left, overlap.top, overlap.right, overlap.bottom), true);
        }
    }
}
Window* findPaintWindow(Window* w, HWND filter) {
    if (!w->visible || w->destroyed || (!w->isChild() && w->minimized)) return nullptr;
    if (!w->update.empty() || w->internalPaint) {
        if (!filter || isDescendant(windowFrom(filter), w)) return w;
    }
    // Paint bottom-most children first so higher siblings end up on top.
    for (auto it = w->children.rbegin(); it != w->children.rend(); ++it)
        if (Window* found = findPaintWindow(*it, filter)) return found;
    return nullptr;
}
} // namespace

BOOL InvalidateRect(HWND hwnd, const RECT* rect, BOOL erase) {
    if (!hwnd) {
        for (Window* top : S().topLevels) invalidateTree(top, erase != FALSE);
        return TRUE;
    }
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    const Region area = rect ? Region::fromRect(rect->left, rect->top, rect->right, rect->bottom)
                             : Region::fromRect(0, 0, w->clientWidth(), w->clientHeight());
    invalidateClient(w, area, erase != FALSE);
    return TRUE;
}
BOOL ValidateRect(HWND hwnd, const RECT* rect) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    if (!rect) { w->update = {}; w->erasePending = false; return TRUE; }
    w->update = Region::combine(w->update, Region::fromRect(rect->left, rect->top, rect->right, rect->bottom), RGN_DIFF);
    return TRUE;
}
BOOL GetUpdateRect(HWND hwnd, LPRECT rect, BOOL) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    if (rect) *rect = w->update.bounds();
    return !w->update.empty();
}
BOOL UpdateWindow(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    if (!w->update.empty() && isWindowReallyVisible(w)) SendMessageW(hwnd, WM_PAINT, 0, 0);
    return TRUE;
}
static void paintNow(Window* w, bool children) {
    if (!w || w->destroyed) return;
    if (!w->update.empty() && isWindowReallyVisible(w)) SendMessageW(handleOf(w), WM_PAINT, 0, 0);
    if (children) for (Window* child : std::vector<Window*>(w->children)) paintNow(child, true);
}
BOOL RedrawWindow(HWND hwnd, const RECT* rect, HRGN regionHandle, UINT flags) {
    Window* w = hwnd ? windowFrom(hwnd) : nullptr;
    if (hwnd && !w) return FALSE;
    std::vector<Window*> targets;
    if (w) targets.push_back(w); else targets = S().topLevels;
    for (Window* target : targets) {
        Region area = Region::fromRect(0, 0, target->clientWidth(), target->clientHeight());
        if (rect) area = Region::fromRect(rect->left, rect->top, rect->right, rect->bottom);
        else if (auto* region = lookup<RegionObject>(regionHandle, Kind::Region)) area = region->region;
        const bool all = (flags & RDW_ALLCHILDREN) != 0;
        if (flags & RDW_INVALIDATE) {
            invalidateClient(target, area, (flags & RDW_ERASE) != 0);
            if (all) for (Window* child : target->children) if (child->visible) invalidateTree(child, (flags & RDW_ERASE) != 0);
        }
        if (flags & RDW_INTERNALPAINT) target->internalPaint = true;
        if (flags & RDW_VALIDATE) target->update = Region::combine(target->update, area, RGN_DIFF);
        if (flags & RDW_NOINTERNALPAINT) target->internalPaint = false;
        if (flags & (RDW_UPDATENOW | RDW_ERASENOW)) paintNow(target, all);
    }
    return TRUE;
}

HDC BeginPaint(HWND hwnd, LPPAINTSTRUCT ps) {
    Window* w = windowFrom(hwnd);
    if (!w || !ps) return nullptr;
    *ps = {};
    Region update = w->update;
    const bool erase = w->erasePending;
    w->update = {};
    w->erasePending = false;
    w->internalPaint = false;
    const Region visible = visibleRegionInClient(w);
    const Region clip = Region::combine(visible, update, RGN_AND);
    HDC dc = createWindowDc(w, clip);
    if (Dc* d = dcFrom(dc)) d->paintDc = true;
    ps->hdc = dc;
    ps->rcPaint = update.bounds();
    ps->fErase = TRUE;
    if (erase) ps->fErase = SendMessageW(hwnd, WM_ERASEBKGND, reinterpret_cast<WPARAM>(dc), 0) ? FALSE : TRUE;
    return dc;
}
BOOL EndPaint(HWND hwnd, const PAINTSTRUCT* ps) {
    Window* w = windowFrom(hwnd);
    if (ps) if (Dc* dc = dcFrom(ps->hdc)) deleteDcObject(dc);
    if (w) markDirty(w);
    return TRUE;
}
HDC GetDC(HWND hwnd) {
    ensureSdlVideo();
    if (!hwnd) return createScreenDc();
    Window* w = windowFrom(hwnd);
    if (!w) return nullptr;
    return createWindowDc(w, visibleRegionInClient(w));
}
HDC GetWindowDC(HWND hwnd) { return GetDC(hwnd); }
int ReleaseDC(HWND, HDC handle) {
    Dc* dc = dcFrom(handle);
    if (!dc) return 0;
    if (dc->dcKind == DcKind::Window && dc->window) markDirty(dc->window);
    deleteDcObject(dc);
    return 1;
}

// ====================================================================== window creation
namespace {
void applyTopLevelGeometry(Window* w) {
    if (!w->sdl) return;
    SDL_SetWindowPosition(w->sdl, w->rect.left, w->rect.top);
    SDL_SetWindowSize(w->sdl, std::max(1, w->clientWidth()), std::max(1, w->clientHeight()));
}
bool coversDisplay(const RECT& r) {
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    SDL_Rect bounds{};
    if (!SDL_GetDisplayBounds(display, &bounds)) return false;
    return r.left <= bounds.x && r.top <= bounds.y && r.right >= bounds.x + bounds.w && r.bottom >= bounds.y + bounds.h;
}
void createSdlWindow(Window* w) {
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    const bool popup = (w->style & WS_POPUP) != 0 && (w->style & WS_CAPTION) != WS_CAPTION;
    const bool owned = w->owner != nullptr;
    // An unowned popup is an application main window: give it a normal Mac title
    // bar so it can be moved, unless it intends to cover the whole display.
    if (popup && owned) flags |= SDL_WINDOW_BORDERLESS;
    if (w->exStyle & WS_EX_TOOLWINDOW) flags |= SDL_WINDOW_BORDERLESS;
    if (w->style & WS_THICKFRAME) flags |= SDL_WINDOW_RESIZABLE;
    if (popup && !owned && coversDisplay(w->rect)) flags |= SDL_WINDOW_FULLSCREEN;
    const std::string title = toUtf8(w->text);
    w->sdl = SDL_CreateWindow(title.c_str(), std::max(1, w->clientWidth()), std::max(1, w->clientHeight()), flags);
    if (!w->sdl) { SDL_Log("ConcordRTS: SDL_CreateWindow failed: %s", SDL_GetError()); return; }
    SDL_SetWindowPosition(w->sdl, w->rect.left, w->rect.top);
    if (w->owner && w->owner->sdl) SDL_SetWindowParent(w->sdl, topLevelOf(w->owner)->sdl);
    w->renderer = SDL_CreateRenderer(w->sdl, nullptr);
    if (w->renderer) SDL_SetRenderVSync(w->renderer, 0);
    SDL_SetPointerProperty(SDL_GetWindowProperties(w->sdl), "concord.hwnd", w);
    SDL_StartTextInput(w->sdl);
    // The SDL window may have been placed differently (menu bar, screen edges).
    int x = 0, y = 0;
    SDL_GetWindowPosition(w->sdl, &x, &y);
    const int width = w->clientWidth(), height = w->clientHeight();
    w->rect = {x, y, x + width, y + height};
}
Window* windowFromSdl(SDL_WindowID id) {
    SDL_Window* sdl = SDL_GetWindowFromID(id);
    if (!sdl) return nullptr;
    auto* w = static_cast<Window*>(SDL_GetPointerProperty(SDL_GetWindowProperties(sdl), "concord.hwnd", nullptr));
    return windowFrom(handleOf(w));
}
void sendSizeMove(Window* w) {
    const HWND hwnd = handleOf(w);
    const WPARAM kind = w->minimized ? SIZE_MINIMIZED : w->maximized ? SIZE_MAXIMIZED : SIZE_RESTORED;
    SendMessageW(hwnd, WM_SIZE, kind, MAKELPARAM(w->minimized ? 0 : w->clientWidth(), w->minimized ? 0 : w->clientHeight()));
    SendMessageW(hwnd, WM_MOVE, 0, MAKELPARAM(w->rect.left, w->rect.top));
}
} // namespace

HWND CreateWindowExW(DWORD exStyle, LPCWSTR className, LPCWSTR windowName, DWORD style, int x, int y,
    int width, int height, HWND parentHandle, HMENU menu, HINSTANCE instance, LPVOID param) {
    ensureSdlVideo();
    WindowClass* cls = findClass(className);
    if (!cls) { SetLastError(ERROR_CLASS_DOES_NOT_EXIST); return nullptr; }
    Window* parent = windowFrom(parentHandle);
    if ((style & WS_CHILD) && !parent) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return nullptr; }
    auto* w = new Window;
    w->cls = cls; w->proc = cls->proc; w->style = style & ~WS_VISIBLE; w->exStyle = exStyle;
    w->text = windowName ? windowName : L"";
    w->instance = instance;
    w->threadId = GetCurrentThreadId();
    w->extra.assign(static_cast<std::size_t>(std::max(0, cls->wndExtra)), 0);
    if (style & WS_CHILD) { w->parent = parent; w->id = reinterpret_cast<LONG_PTR>(menu); }
    else if (parent) w->owner = topLevelOf(parent);
    // Geometry
    if (!(style & WS_CHILD)) {
        SDL_Rect usable{0, 0, 1280, 800};
        SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable);
        if (width == CW_USEDEFAULT || width <= 0) { width = std::min(1024, usable.w); height = std::min(768, usable.h); }
        if (height == CW_USEDEFAULT) height = std::min(768, usable.h);
        if (x == CW_USEDEFAULT) { x = usable.x + (usable.w - width) / 2; y = usable.y + (usable.h - height) / 2; }
    } else {
        if (x == CW_USEDEFAULT) x = 0;
        if (y == CW_USEDEFAULT) y = 0;
        if (width == CW_USEDEFAULT) width = 0;
        if (height == CW_USEDEFAULT) height = 0;
    }
    w->rect = {x, y, x + std::max(0, width), y + std::max(0, height)};
    registerHandle(w);
    const HWND hwnd = handleOf(w);
    if (w->isChild()) parent->children.insert(parent->children.begin(), w);
    else S().topLevels.insert(S().topLevels.begin(), w);
    if (!w->isChild()) createSdlWindow(w);

    CREATESTRUCTW cs{};
    cs.lpCreateParams = param; cs.hInstance = instance; cs.hMenu = menu; cs.hwndParent = parentHandle;
    cs.cy = height; cs.cx = width; cs.y = y; cs.x = x; cs.style = static_cast<LONG>(style); cs.lpszName = windowName;
    cs.lpszClass = className; cs.dwExStyle = exStyle;
    CBT_CREATEWNDW cbt{&cs, nullptr};
    if (callHooks(WH_CBT, HCBT_CREATEWND, reinterpret_cast<WPARAM>(hwnd), reinterpret_cast<LPARAM>(&cbt))) {
        DestroyWindow(hwnd);
        return nullptr;
    }
    if (!SendMessageW(hwnd, WM_NCCREATE, 0, reinterpret_cast<LPARAM>(&cs))) { DestroyWindow(hwnd); return nullptr; }
    if (SendMessageW(hwnd, WM_CREATE, 0, reinterpret_cast<LPARAM>(&cs)) == -1) { DestroyWindow(hwnd); return nullptr; }
    if (!windowFrom(hwnd)) return nullptr;
    sendSizeMove(w);
    if (w->isChild() && !(exStyle & WS_EX_NOPARENTNOTIFY))
        SendMessageW(parentHandle, WM_PARENTNOTIFY, MAKEWPARAM(WM_CREATE, static_cast<WORD>(w->id)), reinterpret_cast<LPARAM>(hwnd));
    if (style & WS_VISIBLE) {
        if (style & WS_MAXIMIZE) ShowWindow(hwnd, SW_SHOWMAXIMIZED);
        else if (style & WS_MINIMIZE) ShowWindow(hwnd, SW_SHOWMINIMIZED);
        else ShowWindow(hwnd, SW_SHOW);
    }
    return windowFrom(hwnd) ? hwnd : nullptr;
}

namespace {
void purgeQueues(HWND hwnd) {
    auto& s = S();
    s.input.erase(std::remove_if(s.input.begin(), s.input.end(), [&](const MSG& m) { return m.hwnd == hwnd; }), s.input.end());
    std::lock_guard guard(s.postedLock);
    s.posted.erase(std::remove_if(s.posted.begin(), s.posted.end(), [&](const MSG& m) { return m.hwnd == hwnd; }), s.posted.end());
}
void destroyRecursive(Window* w) {
    const HWND hwnd = handleOf(w);
    w->destroying = true;
    SendMessageW(hwnd, WM_DESTROY, 0, 0);
    for (Window* child : std::vector<Window*>(w->children)) destroyRecursive(child);
    SendMessageW(hwnd, WM_NCDESTROY, 0, 0);
    auto& s = S();
    s.timers.erase(std::remove_if(s.timers.begin(), s.timers.end(), [&](const Timer& t) { return t.hwnd == hwnd; }), s.timers.end());
    if (s.capture == w) s.capture = nullptr;
    if (s.focus == w) s.focus = nullptr;
    if (s.hover == w) s.hover = nullptr;
    if (s.active == w) s.active = nullptr;
    purgeQueues(hwnd);
    if (w->texture) SDL_DestroyTexture(w->texture);
    if (w->renderer) SDL_DestroyRenderer(w->renderer);
    if (w->sdl) SDL_DestroyWindow(w->sdl);
    w->texture = nullptr; w->renderer = nullptr; w->sdl = nullptr;
    w->control.reset();
    w->backing.clear(); w->backing.shrink_to_fit();
    w->destroyed = true;
    unregisterHandle(w);
    s.graveyard.push_back(w);
}
} // namespace

BOOL DestroyWindow(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    if (!w || w->destroying) return w != nullptr;
    callHooks(WH_CBT, HCBT_DESTROYWND, reinterpret_cast<WPARAM>(hwnd), 0);
    // Owned top-level windows go first.
    for (Window* other : std::vector<Window*>(S().topLevels))
        if (other->owner == w) DestroyWindow(handleOf(other));
    if (w->visible) {
        if (w->isChild()) invalidateParentArea(w, w->rect);
        w->visible = false;
        if (w->sdl) SDL_HideWindow(w->sdl);
    }
    const bool hadFocus = S().focus && isDescendant(w, S().focus);
    if (hadFocus) {
        Window* old = S().focus;
        S().focus = nullptr;
        if (!old->destroying) SendMessageW(handleOf(old), WM_KILLFOCUS, 0, 0);
    }
    if (S().capture && isDescendant(w, S().capture)) S().capture = nullptr;
    Window* parent = w->isChild() ? w->parent : nullptr;
    destroyRecursive(w);
    if (parent) parent->children.erase(std::remove(parent->children.begin(), parent->children.end(), w), parent->children.end());
    else S().topLevels.erase(std::remove(S().topLevels.begin(), S().topLevels.end(), w), S().topLevels.end());
    // Activate the owner, as Windows does.
    if (!parent && w->owner && windowFrom(handleOf(w->owner)) && S().active == nullptr) {
        S().active = w->owner;
        if (w->owner->sdl && SDL_GetKeyboardFocus()) SDL_RaiseWindow(w->owner->sdl);
    }
    return TRUE;
}
BOOL IsWindow(HWND hwnd) { return windowFrom(hwnd) != nullptr; }
BOOL IsWindowVisible(HWND hwnd) { Window* w = windowFrom(hwnd); return w && isWindowReallyVisible(w) ? TRUE : (w && w->visible && !w->isChild()); }
BOOL IsWindowEnabled(HWND hwnd) { Window* w = windowFrom(hwnd); return w && w->enabled; }
BOOL EnableWindow(HWND hwnd, BOOL enable) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    const bool wasDisabled = !w->enabled;
    if (w->enabled != (enable != FALSE)) {
        w->enabled = enable != FALSE;
        if (!w->enabled) {
            if (S().focus && isDescendant(w, S().focus)) SetFocus(nullptr);
            if (S().capture && isDescendant(w, S().capture)) ReleaseCapture();
        }
        SendMessageW(hwnd, WM_ENABLE, enable, 0);
        InvalidateRect(hwnd, nullptr, TRUE);
    }
    return wasDisabled;
}
BOOL IsIconic(HWND hwnd) { Window* w = windowFrom(hwnd); return w && w->minimized; }
BOOL IsZoomed(HWND hwnd) { Window* w = windowFrom(hwnd); return w && w->maximized; }
BOOL IsChild(HWND parentHandle, HWND hwnd) {
    Window* parent = windowFrom(parentHandle);
    Window* w = windowFrom(hwnd);
    if (!parent || !w || parent == w) return FALSE;
    return isDescendant(parent, w);
}

namespace {
void activateTopLevel(Window* top, bool fromSystem) {
    auto& s = S();
    if (!top || top->isChild()) return;
    Window* previous = s.active;
    if (previous == top) return;
    callHooks(WH_CBT, HCBT_ACTIVATE, reinterpret_cast<WPARAM>(handleOf(top)), 0);
    if (!s.appActive) {
        s.appActive = true;
        for (Window* t : std::vector<Window*>(s.topLevels)) SendMessageW(handleOf(t), WM_ACTIVATEAPP, TRUE, 0);
    }
    if (previous && windowFrom(handleOf(previous)))
        SendMessageW(handleOf(previous), WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), reinterpret_cast<LPARAM>(handleOf(top)));
    s.active = top;
    auto& order = s.topLevels;
    order.erase(std::remove(order.begin(), order.end(), top), order.end());
    order.insert(order.begin(), top);
    SendMessageW(handleOf(top), WM_ACTIVATE, MAKEWPARAM(WA_ACTIVE, top->minimized ? 1 : 0),
        previous ? reinterpret_cast<LPARAM>(handleOf(previous)) : 0);
    if (!fromSystem && top->sdl && SDL_GetKeyboardFocus()) SDL_RaiseWindow(top->sdl);
}
} // namespace

BOOL ShowWindow(HWND hwnd, int command) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    const bool wasVisible = w->visible;
    const bool show = command != SW_HIDE;
    if (show != wasVisible) SendMessageW(hwnd, WM_SHOWWINDOW, show, 0);
    if (!windowFrom(hwnd)) return wasVisible;
    if (!show) {
        if (wasVisible) {
            w->visible = false;
            if (w->isChild()) invalidateParentArea(w, w->rect);
            if (w->sdl) SDL_HideWindow(w->sdl);
            if (S().focus && isDescendant(w, S().focus)) SetFocus(w->isChild() ? handleOf(w->parent) : nullptr);
            if (S().capture && isDescendant(w, S().capture)) ReleaseCapture();
        }
        return wasVisible;
    }
    w->visible = true;
    w->style |= WS_VISIBLE;
    if (w->isChild()) {
        invalidateTree(w, true);
        return wasVisible;
    }
    switch (command) {
    case SW_MINIMIZE: case SW_SHOWMINIMIZED: case SW_SHOWMINNOACTIVE: case SW_FORCEMINIMIZE:
        if (w->sdl) { SDL_ShowWindow(w->sdl); SDL_MinimizeWindow(w->sdl); }
        w->minimized = true; break;
    case SW_SHOWMAXIMIZED:
        if (w->sdl) { SDL_ShowWindow(w->sdl); SDL_MaximizeWindow(w->sdl); }
        w->maximized = true; w->minimized = false; break;
    case SW_RESTORE:
        if (w->sdl) { SDL_ShowWindow(w->sdl); SDL_RestoreWindow(w->sdl); }
        w->minimized = false; w->maximized = false; break;
    default:
        if (w->sdl) SDL_ShowWindow(w->sdl);
        break;
    }
    ensureBacking(w);
    invalidateTree(w, true);
    if (command != SW_SHOWNA && command != SW_SHOWNOACTIVATE && command != SW_SHOWMINNOACTIVE && !wasVisible) {
        activateTopLevel(w, false);
        if (!S().focus || !isDescendant(w, S().focus)) SetFocus(hwnd);
    }
    return wasVisible;
}

BOOL SetWindowPos(HWND hwnd, HWND insertAfter, int x, int y, int cx, int cy, UINT flags) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    WINDOWPOS pos{hwnd, insertAfter, x, y, cx, cy, flags};
    if (flags & SWP_NOMOVE) { pos.x = w->rect.left; pos.y = w->rect.top; }
    if (flags & SWP_NOSIZE) { pos.cx = w->clientWidth(); pos.cy = w->clientHeight(); }
    SendMessageW(hwnd, WM_WINDOWPOSCHANGING, 0, reinterpret_cast<LPARAM>(&pos));
    if (!windowFrom(hwnd)) return FALSE;
    const RECT old = w->rect;
    const RECT next{pos.x, pos.y, pos.x + std::max(0, pos.cx), pos.y + std::max(0, pos.cy)};
    const bool moved = next.left != old.left || next.top != old.top;
    const bool sized = (next.right - next.left) != (old.right - old.left) || (next.bottom - next.top) != (old.bottom - old.top);
    if (moved || sized) {
        if (w->isChild() && w->visible) invalidateParentArea(w, old);
        w->rect = next;
        if (!w->isChild()) applyTopLevelGeometry(w);
        if (sized && !w->isChild()) ensureBacking(w);
        if (w->visible && !(flags & SWP_NOREDRAW)) invalidateTree(w, true);
    }
    if (!(flags & SWP_NOZORDER) && insertAfter != HWND_TOPMOST && insertAfter != HWND_NOTOPMOST) {
        auto& siblings = w->isChild() ? w->parent->children : S().topLevels;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), w), siblings.end());
        if (insertAfter == HWND_BOTTOM) siblings.push_back(w);
        else if (insertAfter == HWND_TOP || !insertAfter) siblings.insert(siblings.begin(), w);
        else {
            auto it = std::find(siblings.begin(), siblings.end(), windowFrom(insertAfter));
            siblings.insert(it == siblings.end() ? siblings.begin() : it + 1, w);
        }
        if (w->visible) invalidateTree(w, true);
    }
    if (flags & SWP_SHOWWINDOW) ShowWindow(hwnd, (flags & SWP_NOACTIVATE) ? SW_SHOWNA : SW_SHOW);
    if (flags & SWP_HIDEWINDOW) ShowWindow(hwnd, SW_HIDE);
    if (!windowFrom(hwnd)) return TRUE;
    pos.x = w->rect.left; pos.y = w->rect.top; pos.cx = w->clientWidth(); pos.cy = w->clientHeight();
    if (!moved) pos.flags |= SWP_NOMOVE;
    if (!sized) pos.flags |= SWP_NOSIZE;
    SendMessageW(hwnd, WM_WINDOWPOSCHANGED, 0, reinterpret_cast<LPARAM>(&pos));
    if (!(flags & SWP_NOACTIVATE) && !w->isChild() && w->visible && !(flags & SWP_HIDEWINDOW) && (flags & SWP_SHOWWINDOW))
        activateTopLevel(w, false);
    return TRUE;
}
BOOL MoveWindow(HWND hwnd, int x, int y, int width, int height, BOOL repaint) {
    return SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | (repaint ? 0 : SWP_NOREDRAW));
}
BOOL GetClientRect(HWND hwnd, LPRECT rect) {
    Window* w = windowFrom(hwnd);
    if (!w || !rect) return FALSE;
    *rect = {0, 0, w->clientWidth(), w->clientHeight()};
    return TRUE;
}
BOOL GetWindowRect(HWND hwnd, LPRECT rect) {
    Window* w = windowFrom(hwnd);
    if (!w || !rect) return FALSE;
    const POINT origin = screenOrigin(w);
    *rect = {origin.x, origin.y, origin.x + w->clientWidth(), origin.y + w->clientHeight()};
    return TRUE;
}
// The Mac title bar lives outside the SDL client area, so client == window.
BOOL AdjustWindowRect(LPRECT rect, DWORD, BOOL) { return rect != nullptr; }
BOOL AdjustWindowRectEx(LPRECT rect, DWORD, BOOL, DWORD) { return rect != nullptr; }
BOOL ClientToScreen(HWND hwnd, LPPOINT point) {
    Window* w = windowFrom(hwnd);
    if (!w || !point) return FALSE;
    const POINT origin = screenOrigin(w);
    point->x += origin.x; point->y += origin.y;
    return TRUE;
}
BOOL ScreenToClient(HWND hwnd, LPPOINT point) {
    Window* w = windowFrom(hwnd);
    if (!w || !point) return FALSE;
    const POINT origin = screenOrigin(w);
    point->x -= origin.x; point->y -= origin.y;
    return TRUE;
}
int MapWindowPoints(HWND from, HWND to, LPPOINT points, UINT count) {
    POINT a{0, 0}, b{0, 0};
    if (Window* w = windowFrom(from)) a = screenOrigin(w);
    if (Window* w = windowFrom(to)) b = screenOrigin(w);
    const int dx = a.x - b.x, dy = a.y - b.y;
    for (UINT i = 0; points && i < count; ++i) { points[i].x += dx; points[i].y += dy; }
    return MAKELONG(static_cast<WORD>(dx), static_cast<WORD>(dy));
}

namespace {
Window* childAt(Window* w, POINT client, bool skipInvisible) {
    for (Window* child : w->children) {
        if (skipInvisible && !child->visible) continue;
        if (client.x >= child->rect.left && client.x < child->rect.right && client.y >= child->rect.top && client.y < child->rect.bottom) {
            POINT inner{client.x - child->rect.left, client.y - child->rect.top};
            Window* deeper = childAt(child, inner, skipInvisible);
            if (deeper) return deeper;
            if (skipInvisible) {
                // Plain STATIC controls are transparent to the mouse, as on Windows.
                POINT screen = screenOrigin(child);
                screen.x += inner.x; screen.y += inner.y;
                const LRESULT hit = SendMessageW(handleOf(child), WM_NCHITTEST, 0,
                    MAKELPARAM(static_cast<WORD>(static_cast<SHORT>(screen.x)), static_cast<WORD>(static_cast<SHORT>(screen.y))));
                if (hit == HTTRANSPARENT) continue;
            }
            return child;
        }
    }
    return nullptr;
}
Window* topLevelAtScreen(POINT p) {
    for (Window* top : S().topLevels) {
        if (!top->visible || top->minimized) continue;
        if (p.x >= top->rect.left && p.x < top->rect.right && p.y >= top->rect.top && p.y < top->rect.bottom) return top;
    }
    return nullptr;
}
} // namespace

HWND WindowFromPoint(POINT point) {
    Window* top = topLevelAtScreen(point);
    if (!top) return nullptr;
    POINT client{point.x - top->rect.left, point.y - top->rect.top};
    Window* hit = childAt(top, client, true);
    return handleOf(hit ? hit : top);
}
HWND ChildWindowFromPoint(HWND parentHandle, POINT point) {
    Window* parent = windowFrom(parentHandle);
    if (!parent) return nullptr;
    if (point.x < 0 || point.y < 0 || point.x >= parent->clientWidth() || point.y >= parent->clientHeight()) return nullptr;
    for (Window* child : parent->children)
        if (point.x >= child->rect.left && point.x < child->rect.right && point.y >= child->rect.top && point.y < child->rect.bottom)
            return handleOf(child);
    return parentHandle;
}
HWND GetParent(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    if (!w) return nullptr;
    if (w->isChild()) return handleOf(w->parent);
    return (w->style & WS_POPUP) && w->owner ? handleOf(w->owner) : nullptr;
}
HWND SetParent(HWND childHandle, HWND parentHandle) {
    Window* w = windowFrom(childHandle);
    Window* parent = windowFrom(parentHandle);
    if (!w) return nullptr;
    Window* old = w->isChild() ? w->parent : nullptr;
    if (old) old->children.erase(std::remove(old->children.begin(), old->children.end(), w), old->children.end());
    else S().topLevels.erase(std::remove(S().topLevels.begin(), S().topLevels.end(), w), S().topLevels.end());
    if (parent) { w->parent = parent; w->style |= WS_CHILD; parent->children.insert(parent->children.begin(), w); }
    else { w->parent = nullptr; w->style &= ~WS_CHILD; S().topLevels.insert(S().topLevels.begin(), w); }
    if (w->visible) invalidateTree(w, true);
    return handleOf(old);
}
HWND GetAncestor(HWND hwnd, UINT flags) {
    Window* w = windowFrom(hwnd);
    if (!w) return nullptr;
    switch (flags) {
    case GA_PARENT: return w->isChild() ? handleOf(w->parent) : nullptr;
    case GA_ROOT: return handleOf(topLevelOf(w));
    case GA_ROOTOWNER: { Window* top = topLevelOf(w); while (top->owner) top = top->owner; return handleOf(top); }
    default: return nullptr;
    }
}
HWND GetWindow(HWND hwnd, UINT command) {
    Window* w = windowFrom(hwnd);
    if (!w) return nullptr;
    const auto& siblings = w->isChild() ? w->parent->children : S().topLevels;
    const auto it = std::find(siblings.begin(), siblings.end(), w);
    switch (command) {
    case GW_HWNDFIRST: return siblings.empty() ? nullptr : handleOf(siblings.front());
    case GW_HWNDLAST: return siblings.empty() ? nullptr : handleOf(siblings.back());
    case GW_HWNDNEXT: return (it == siblings.end() || it + 1 == siblings.end()) ? nullptr : handleOf(*(it + 1));
    case GW_HWNDPREV: return (it == siblings.begin() || it == siblings.end()) ? nullptr : handleOf(*(it - 1));
    case GW_OWNER: return w->owner ? handleOf(w->owner) : nullptr;
    case GW_CHILD: return w->children.empty() ? nullptr : handleOf(w->children.front());
    case GW_ENABLEDPOPUP: {
        for (Window* top : S().topLevels) if (top->owner == w && top->visible && top->enabled) return handleOf(top);
        return nullptr;
    }
    default: return nullptr;
    }
}
HWND GetDlgItem(HWND dialog, int id) {
    Window* w = windowFrom(dialog);
    if (!w) return nullptr;
    for (Window* child : w->children) if (static_cast<int>(child->id) == id) return handleOf(child);
    return nullptr;
}
int GetDlgCtrlID(HWND hwnd) { Window* w = windowFrom(hwnd); return w && w->isChild() ? static_cast<int>(w->id) : 0; }
HWND FindWindowExW(HWND parentHandle, HWND after, LPCWSTR className, LPCWSTR windowName) {
    std::vector<Window*> list;
    if (Window* parent = windowFrom(parentHandle)) list = parent->children; else list = S().topLevels;
    bool started = after == nullptr;
    for (Window* w : list) {
        if (!started) { if (handleOf(w) == after) started = true; continue; }
        if (className && classKey(className) != classKey(w->cls->name.c_str())) continue;
        if (windowName && w->text != windowName) continue;
        return handleOf(w);
    }
    return nullptr;
}
HWND FindWindowW(LPCWSTR className, LPCWSTR windowName) { return FindWindowExW(nullptr, nullptr, className, windowName); }
namespace {
bool enumChildren(Window* w, WNDENUMPROC callback, LPARAM param) {
    for (Window* child : std::vector<Window*>(w->children)) {
        if (!windowFrom(handleOf(child))) continue;
        if (!callback(handleOf(child), param)) return false;
        if (!enumChildren(child, callback, param)) return false;
    }
    return true;
}
}
BOOL EnumChildWindows(HWND parentHandle, WNDENUMPROC callback, LPARAM param) {
    Window* parent = windowFrom(parentHandle);
    if (!callback) return FALSE;
    if (!parent) { for (Window* top : std::vector<Window*>(S().topLevels)) if (!enumChildren(top, callback, param)) break; return TRUE; }
    enumChildren(parent, callback, param);
    return TRUE;
}
BOOL EnumWindows(WNDENUMPROC callback, LPARAM param) {
    if (!callback) return FALSE;
    for (Window* top : std::vector<Window*>(S().topLevels)) if (windowFrom(handleOf(top)) && !callback(handleOf(top), param)) break;
    return TRUE;
}
BOOL EnumThreadWindows(DWORD threadId, WNDENUMPROC callback, LPARAM param) {
    if (!callback) return FALSE;
    for (Window* top : std::vector<Window*>(S().topLevels))
        if (windowFrom(handleOf(top)) && top->threadId == threadId && !callback(handleOf(top), param)) break;
    return TRUE;
}
BOOL EnumDesktopWindows(HDESK, WNDENUMPROC callback, LPARAM param) { return EnumWindows(callback, param); }
DWORD GetWindowThreadProcessId(HWND hwnd, LPDWORD processId) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    if (processId) *processId = GetCurrentProcessId();
    return w->threadId;
}

LONG_PTR GetWindowLongPtrW(HWND hwnd, int index) {
    Window* w = windowFrom(hwnd);
    if (!w) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    switch (index) {
    case GWLP_WNDPROC: return reinterpret_cast<LONG_PTR>(w->proc);
    case GWLP_HINSTANCE: return reinterpret_cast<LONG_PTR>(w->instance);
    case GWLP_HWNDPARENT: return reinterpret_cast<LONG_PTR>(w->isChild() ? handleOf(w->parent) : handleOf(w->owner));
    case GWLP_ID: return w->id;
    case GWL_STYLE: return static_cast<LONG_PTR>(w->style | (w->visible ? WS_VISIBLE : 0) | (w->enabled ? 0 : WS_DISABLED));
    case GWL_EXSTYLE: return static_cast<LONG_PTR>(w->exStyle);
    case GWLP_USERDATA: return w->userData;
    default:
        if (index >= 0 && static_cast<std::size_t>(index) + sizeof(LONG_PTR) <= w->extra.size()) {
            LONG_PTR value = 0;
            std::memcpy(&value, w->extra.data() + index, sizeof(value));
            return value;
        }
        SetLastError(ERROR_INVALID_PARAMETER ? 1413 : 0); // ERROR_INVALID_INDEX
        return 0;
    }
}
LONG_PTR SetWindowLongPtrW(HWND hwnd, int index, LONG_PTR value) {
    Window* w = windowFrom(hwnd);
    if (!w) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    const LONG_PTR old = GetWindowLongPtrW(hwnd, index);
    SetLastError(0);
    switch (index) {
    case GWLP_WNDPROC: w->proc = reinterpret_cast<WNDPROC>(value); break;
    case GWLP_HINSTANCE: w->instance = reinterpret_cast<HINSTANCE>(value); break;
    case GWLP_HWNDPARENT: if (!w->isChild()) w->owner = windowFrom(reinterpret_cast<HWND>(value)); break;
    case GWLP_ID: w->id = value; break;
    case GWL_STYLE: {
        const DWORD next = static_cast<DWORD>(value);
        w->style = (next & ~(WS_VISIBLE | WS_DISABLED)) | (w->style & WS_CHILD);
        w->enabled = !(next & WS_DISABLED);
        break;
    }
    case GWL_EXSTYLE: w->exStyle = static_cast<DWORD>(value); break;
    case GWLP_USERDATA: w->userData = value; break;
    default:
        if (index >= 0 && static_cast<std::size_t>(index) + sizeof(LONG_PTR) <= w->extra.size()) {
            std::memcpy(w->extra.data() + index, &value, sizeof(value));
            break;
        }
        SetLastError(1413);
        return 0;
    }
    return old;
}
LONG GetWindowLongW(HWND hwnd, int index) { return static_cast<LONG>(GetWindowLongPtrW(hwnd, index)); }
LONG SetWindowLongW(HWND hwnd, int index, LONG value) { return static_cast<LONG>(SetWindowLongPtrW(hwnd, index, value)); }
ULONG_PTR GetClassLongPtrW(HWND hwnd, int index) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    switch (index) {
    case GCLP_HCURSOR: return reinterpret_cast<ULONG_PTR>(w->cls->cursor);
    case GCLP_HBRBACKGROUND: return reinterpret_cast<ULONG_PTR>(w->cls->background);
    case GCL_STYLE: return w->cls->style;
    default: return 0;
    }
}
ULONG_PTR SetClassLongPtrW(HWND hwnd, int index, LONG_PTR value) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    const ULONG_PTR old = GetClassLongPtrW(hwnd, index);
    switch (index) {
    case GCLP_HCURSOR: w->cls->cursor = reinterpret_cast<HCURSOR>(value); break;
    case GCLP_HBRBACKGROUND: w->cls->background = reinterpret_cast<HBRUSH>(value); break;
    case GCL_STYLE: w->cls->style = static_cast<UINT>(value); break;
    default: break;
    }
    return old;
}
static std::wstring propKey(LPCWSTR name) {
    return isIntResource(name) ? L"#" + std::to_wstring(reinterpret_cast<std::uintptr_t>(name)) : std::wstring(name ? name : L"");
}
BOOL SetPropW(HWND hwnd, LPCWSTR name, HANDLE data) {
    Window* w = windowFrom(hwnd);
    if (!w || !name) return FALSE;
    w->props[propKey(name)] = data;
    return TRUE;
}
HANDLE GetPropW(HWND hwnd, LPCWSTR name) {
    Window* w = windowFrom(hwnd);
    if (!w || !name) return nullptr;
    const auto found = w->props.find(propKey(name));
    return found == w->props.end() ? nullptr : found->second;
}
HANDLE RemovePropW(HWND hwnd, LPCWSTR name) {
    Window* w = windowFrom(hwnd);
    if (!w || !name) return nullptr;
    const auto found = w->props.find(propKey(name));
    if (found == w->props.end()) return nullptr;
    HANDLE value = found->second;
    w->props.erase(found);
    return value;
}
BOOL SetWindowTextW(HWND hwnd, LPCWSTR text) { return static_cast<BOOL>(SendMessageW(hwnd, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text))); }
int GetWindowTextW(HWND hwnd, LPWSTR buffer, int count) {
    if (!buffer || count <= 0) return 0;
    buffer[0] = 0;
    return static_cast<int>(SendMessageW(hwnd, WM_GETTEXT, static_cast<WPARAM>(count), reinterpret_cast<LPARAM>(buffer)));
}
int GetWindowTextLengthW(HWND hwnd) { return static_cast<int>(SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, 0)); }
HMENU GetMenu(HWND) { return nullptr; }

// ====================================================================== focus / capture / activation
HWND SetFocus(HWND hwnd) {
    auto& s = S();
    Window* w = hwnd ? windowFrom(hwnd) : nullptr;
    if (hwnd && !w) return nullptr;
    Window* old = s.focus;
    if (old == w) return handleOf(old);
    if (w && !w->enabled) return nullptr;
    s.focus = w;
    if (old && windowFrom(handleOf(old))) SendMessageW(handleOf(old), WM_KILLFOCUS, reinterpret_cast<WPARAM>(hwnd), 0);
    if (w && s.focus == w) {
        Window* top = topLevelOf(w);
        if (top != s.active) activateTopLevel(top, false);
        SendMessageW(hwnd, WM_SETFOCUS, reinterpret_cast<WPARAM>(handleOf(old)), 0);
    }
    return handleOf(old);
}
HWND GetFocus() { return handleOf(S().focus); }
HWND SetActiveWindow(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    Window* old = S().active;
    if (w) activateTopLevel(topLevelOf(w), false);
    return handleOf(old);
}
HWND GetActiveWindow() { return handleOf(S().active); }
HWND GetForegroundWindow() { return S().appActive ? handleOf(S().active) : nullptr; }
BOOL SetForegroundWindow(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    activateTopLevel(topLevelOf(w), false);
    return TRUE;
}
BOOL BringWindowToTop(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    if (!w) return FALSE;
    if (w->isChild()) {
        auto& siblings = w->parent->children;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), w), siblings.end());
        siblings.insert(siblings.begin(), w);
        invalidateTree(w, true);
        return TRUE;
    }
    activateTopLevel(w, false);
    return TRUE;
}
HWND SetCapture(HWND hwnd) {
    Window* w = windowFrom(hwnd);
    Window* old = S().capture;
    S().capture = w;
    if (w) SDL_CaptureMouse(true);
    if (old && old != w && windowFrom(handleOf(old))) SendMessageW(handleOf(old), WM_CAPTURECHANGED, 0, reinterpret_cast<LPARAM>(hwnd));
    return handleOf(old);
}
HWND GetCapture() { return handleOf(S().capture); }
BOOL ReleaseCapture() {
    Window* old = S().capture;
    S().capture = nullptr;
    SDL_CaptureMouse(false);
    if (old && windowFrom(handleOf(old))) SendMessageW(handleOf(old), WM_CAPTURECHANGED, 0, 0);
    return TRUE;
}
BOOL TrackMouseEvent(LPTRACKMOUSEEVENT track) {
    if (!track) return FALSE;
    Window* w = windowFrom(track->hwndTrack);
    if (!w) return FALSE;
    if (track->dwFlags & TME_CANCEL) w->trackLeave = false;
    else if (track->dwFlags & TME_LEAVE) w->trackLeave = true;
    return TRUE;
}

// ====================================================================== keyboard mapping
namespace {
struct KeyMap { SDL_Scancode scancode; BYTE vk; WORD scan; bool extended; const wchar_t* name; };
const KeyMap kKeys[] = {
    {SDL_SCANCODE_ESCAPE, VK_ESCAPE, 0x01, false, L"Esc"}, {SDL_SCANCODE_1, '1', 0x02, false, L"1"},
    {SDL_SCANCODE_2, '2', 0x03, false, L"2"}, {SDL_SCANCODE_3, '3', 0x04, false, L"3"}, {SDL_SCANCODE_4, '4', 0x05, false, L"4"},
    {SDL_SCANCODE_5, '5', 0x06, false, L"5"}, {SDL_SCANCODE_6, '6', 0x07, false, L"6"}, {SDL_SCANCODE_7, '7', 0x08, false, L"7"},
    {SDL_SCANCODE_8, '8', 0x09, false, L"8"}, {SDL_SCANCODE_9, '9', 0x0A, false, L"9"}, {SDL_SCANCODE_0, '0', 0x0B, false, L"0"},
    {SDL_SCANCODE_MINUS, VK_OEM_MINUS, 0x0C, false, L"-"}, {SDL_SCANCODE_EQUALS, VK_OEM_PLUS, 0x0D, false, L"="},
    {SDL_SCANCODE_BACKSPACE, VK_BACK, 0x0E, false, L"Backspace"}, {SDL_SCANCODE_TAB, VK_TAB, 0x0F, false, L"Tab"},
    {SDL_SCANCODE_Q, 'Q', 0x10, false, L"Q"}, {SDL_SCANCODE_W, 'W', 0x11, false, L"W"}, {SDL_SCANCODE_E, 'E', 0x12, false, L"E"},
    {SDL_SCANCODE_R, 'R', 0x13, false, L"R"}, {SDL_SCANCODE_T, 'T', 0x14, false, L"T"}, {SDL_SCANCODE_Y, 'Y', 0x15, false, L"Y"},
    {SDL_SCANCODE_U, 'U', 0x16, false, L"U"}, {SDL_SCANCODE_I, 'I', 0x17, false, L"I"}, {SDL_SCANCODE_O, 'O', 0x18, false, L"O"},
    {SDL_SCANCODE_P, 'P', 0x19, false, L"P"}, {SDL_SCANCODE_LEFTBRACKET, VK_OEM_4, 0x1A, false, L"["},
    {SDL_SCANCODE_RIGHTBRACKET, VK_OEM_6, 0x1B, false, L"]"}, {SDL_SCANCODE_RETURN, VK_RETURN, 0x1C, false, L"Enter"},
    {SDL_SCANCODE_LCTRL, VK_CONTROL, 0x1D, false, L"Ctrl"}, {SDL_SCANCODE_A, 'A', 0x1E, false, L"A"},
    {SDL_SCANCODE_S, 'S', 0x1F, false, L"S"}, {SDL_SCANCODE_D, 'D', 0x20, false, L"D"}, {SDL_SCANCODE_F, 'F', 0x21, false, L"F"},
    {SDL_SCANCODE_G, 'G', 0x22, false, L"G"}, {SDL_SCANCODE_H, 'H', 0x23, false, L"H"}, {SDL_SCANCODE_J, 'J', 0x24, false, L"J"},
    {SDL_SCANCODE_K, 'K', 0x25, false, L"K"}, {SDL_SCANCODE_L, 'L', 0x26, false, L"L"},
    {SDL_SCANCODE_SEMICOLON, VK_OEM_1, 0x27, false, L";"}, {SDL_SCANCODE_APOSTROPHE, VK_OEM_7, 0x28, false, L"'"},
    {SDL_SCANCODE_GRAVE, VK_OEM_3, 0x29, false, L"`"}, {SDL_SCANCODE_LSHIFT, VK_SHIFT, 0x2A, false, L"Shift"},
    {SDL_SCANCODE_BACKSLASH, VK_OEM_5, 0x2B, false, L"\\"}, {SDL_SCANCODE_Z, 'Z', 0x2C, false, L"Z"},
    {SDL_SCANCODE_X, 'X', 0x2D, false, L"X"}, {SDL_SCANCODE_C, 'C', 0x2E, false, L"C"}, {SDL_SCANCODE_V, 'V', 0x2F, false, L"V"},
    {SDL_SCANCODE_B, 'B', 0x30, false, L"B"}, {SDL_SCANCODE_N, 'N', 0x31, false, L"N"}, {SDL_SCANCODE_M, 'M', 0x32, false, L"M"},
    {SDL_SCANCODE_COMMA, VK_OEM_COMMA, 0x33, false, L","}, {SDL_SCANCODE_PERIOD, VK_OEM_PERIOD, 0x34, false, L"."},
    {SDL_SCANCODE_SLASH, VK_OEM_2, 0x35, false, L"/"}, {SDL_SCANCODE_RSHIFT, VK_SHIFT, 0x36, false, L"Right Shift"},
    {SDL_SCANCODE_KP_MULTIPLY, VK_MULTIPLY, 0x37, false, L"Num *"}, {SDL_SCANCODE_LALT, VK_MENU, 0x38, false, L"Alt"},
    {SDL_SCANCODE_SPACE, VK_SPACE, 0x39, false, L"Space"}, {SDL_SCANCODE_CAPSLOCK, VK_CAPITAL, 0x3A, false, L"Caps Lock"},
    {SDL_SCANCODE_F1, VK_F1, 0x3B, false, L"F1"}, {SDL_SCANCODE_F2, VK_F2, 0x3C, false, L"F2"}, {SDL_SCANCODE_F3, VK_F3, 0x3D, false, L"F3"},
    {SDL_SCANCODE_F4, VK_F4, 0x3E, false, L"F4"}, {SDL_SCANCODE_F5, VK_F5, 0x3F, false, L"F5"}, {SDL_SCANCODE_F6, VK_F6, 0x40, false, L"F6"},
    {SDL_SCANCODE_F7, VK_F7, 0x41, false, L"F7"}, {SDL_SCANCODE_F8, VK_F8, 0x42, false, L"F8"}, {SDL_SCANCODE_F9, VK_F9, 0x43, false, L"F9"},
    {SDL_SCANCODE_F10, VK_F10, 0x44, false, L"F10"}, {SDL_SCANCODE_NUMLOCKCLEAR, VK_NUMLOCK, 0x45, true, L"Num Lock"},
    {SDL_SCANCODE_SCROLLLOCK, VK_SCROLL, 0x46, false, L"Scroll Lock"}, {SDL_SCANCODE_KP_7, VK_NUMPAD7, 0x47, false, L"Num 7"},
    {SDL_SCANCODE_KP_8, VK_NUMPAD8, 0x48, false, L"Num 8"}, {SDL_SCANCODE_KP_9, VK_NUMPAD9, 0x49, false, L"Num 9"},
    {SDL_SCANCODE_KP_MINUS, VK_SUBTRACT, 0x4A, false, L"Num -"}, {SDL_SCANCODE_KP_4, VK_NUMPAD4, 0x4B, false, L"Num 4"},
    {SDL_SCANCODE_KP_5, VK_NUMPAD5, 0x4C, false, L"Num 5"}, {SDL_SCANCODE_KP_6, VK_NUMPAD6, 0x4D, false, L"Num 6"},
    {SDL_SCANCODE_KP_PLUS, VK_ADD, 0x4E, false, L"Num +"}, {SDL_SCANCODE_KP_1, VK_NUMPAD1, 0x4F, false, L"Num 1"},
    {SDL_SCANCODE_KP_2, VK_NUMPAD2, 0x50, false, L"Num 2"}, {SDL_SCANCODE_KP_3, VK_NUMPAD3, 0x51, false, L"Num 3"},
    {SDL_SCANCODE_KP_0, VK_NUMPAD0, 0x52, false, L"Num 0"}, {SDL_SCANCODE_KP_PERIOD, VK_DECIMAL, 0x53, false, L"Num Del"},
    {SDL_SCANCODE_F11, VK_F11, 0x57, false, L"F11"}, {SDL_SCANCODE_F12, VK_F12, 0x58, false, L"F12"},
    {SDL_SCANCODE_KP_ENTER, VK_RETURN, 0x1C, true, L"Num Enter"}, {SDL_SCANCODE_RCTRL, VK_CONTROL, 0x1D, true, L"Right Ctrl"},
    {SDL_SCANCODE_KP_DIVIDE, VK_DIVIDE, 0x35, true, L"Num /"}, {SDL_SCANCODE_PRINTSCREEN, VK_SNAPSHOT, 0x37, true, L"Prnt Scrn"},
    {SDL_SCANCODE_RALT, VK_MENU, 0x38, true, L"Right Alt"}, {SDL_SCANCODE_PAUSE, VK_PAUSE, 0x45, false, L"Pause"},
    {SDL_SCANCODE_HOME, VK_HOME, 0x47, true, L"Home"}, {SDL_SCANCODE_UP, VK_UP, 0x48, true, L"Up"},
    {SDL_SCANCODE_PAGEUP, VK_PRIOR, 0x49, true, L"Page Up"}, {SDL_SCANCODE_LEFT, VK_LEFT, 0x4B, true, L"Left"},
    {SDL_SCANCODE_RIGHT, VK_RIGHT, 0x4D, true, L"Right"}, {SDL_SCANCODE_END, VK_END, 0x4F, true, L"End"},
    {SDL_SCANCODE_DOWN, VK_DOWN, 0x50, true, L"Down"}, {SDL_SCANCODE_PAGEDOWN, VK_NEXT, 0x51, true, L"Page Down"},
    {SDL_SCANCODE_INSERT, VK_INSERT, 0x52, true, L"Insert"}, {SDL_SCANCODE_DELETE, VK_DELETE, 0x53, true, L"Delete"},
    // The Mac Command keys act as Ctrl (team keys, copy/paste, force fire).
    {SDL_SCANCODE_LGUI, VK_CONTROL, 0x1D, false, L"Ctrl"}, {SDL_SCANCODE_RGUI, VK_CONTROL, 0x1D, true, L"Right Ctrl"},
    {SDL_SCANCODE_APPLICATION, VK_APPS, 0x5D, true, L"Application"},
    {SDL_SCANCODE_NONUSBACKSLASH, VK_OEM_102, 0x56, false, L"\\"},
};
const KeyMap* keyForScancode(SDL_Scancode code) {
    for (const KeyMap& key : kKeys) if (key.scancode == code) return &key;
    return nullptr;
}
const KeyMap* keyForVk(UINT vk) {
    for (const KeyMap& key : kKeys) if (key.vk == vk) return &key;
    return nullptr;
}
BYTE sidedVk(SDL_Scancode code) {
    switch (code) {
    case SDL_SCANCODE_LSHIFT: return VK_LSHIFT;
    case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
    case SDL_SCANCODE_LCTRL: case SDL_SCANCODE_LGUI: return VK_LCONTROL;
    case SDL_SCANCODE_RCTRL: case SDL_SCANCODE_RGUI: return VK_RCONTROL;
    case SDL_SCANCODE_LALT: return VK_LMENU;
    case SDL_SCANCODE_RALT: return VK_RMENU;
    default: return 0;
    }
}
WPARAM mouseKeyFlags() {
    auto& s = S();
    WPARAM flags = 0;
    if (s.keyState[VK_LBUTTON] & 0x80) flags |= MK_LBUTTON;
    if (s.keyState[VK_RBUTTON] & 0x80) flags |= MK_RBUTTON;
    if (s.keyState[VK_MBUTTON] & 0x80) flags |= MK_MBUTTON;
    if (s.keyState[VK_XBUTTON1] & 0x80) flags |= MK_XBUTTON1;
    if (s.keyState[VK_XBUTTON2] & 0x80) flags |= MK_XBUTTON2;
    if (s.keyState[VK_SHIFT] & 0x80) flags |= MK_SHIFT;
    if (s.keyState[VK_CONTROL] & 0x80) flags |= MK_CONTROL;
    return flags;
}
void setKey(BYTE vk, bool down) {
    auto& ks = S().keyState;
    if (down) {
        if (!(ks[vk] & 0x80)) ks[vk] ^= 0x01; // toggle on press
        ks[vk] |= 0x80;
    } else {
        ks[vk] &= static_cast<BYTE>(~0x80);
    }
}
void refreshModifierAggregates() {
    auto& ks = S().keyState;
    const auto both = [&](BYTE aggregate, BYTE left, BYTE right) {
        const bool down = (ks[left] & 0x80) || (ks[right] & 0x80);
        ks[aggregate] = static_cast<BYTE>((ks[aggregate] & 0x01) | (down ? 0x80 : 0));
    };
    both(VK_SHIFT, VK_LSHIFT, VK_RSHIFT);
    both(VK_CONTROL, VK_LCONTROL, VK_RCONTROL);
    both(VK_MENU, VK_LMENU, VK_RMENU);
}
void queueInput(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, POINT screen) {
    MSG m{hwnd, message, wParam, lParam, timeNow(), screen};
    S().input.push_back(m);
}
Window* keyboardTarget() {
    auto& s = S();
    if (s.focus && windowFrom(handleOf(s.focus))) return s.focus;
    if (s.active && windowFrom(handleOf(s.active))) return s.active;
    return nullptr;
}
bool inputBlocked(Window* w) {
    for (Window* p = w; p; p = p->isChild() ? p->parent : nullptr) if (!p->enabled) return true;
    return false;
}
POINT globalCursor() {
    float x = 0, y = 0;
    SDL_GetGlobalMouseState(&x, &y);
    return {static_cast<LONG>(std::lround(x)), static_cast<LONG>(std::lround(y))};
}

// Delivers WM_SETCURSOR and returns the window that receives mouse input.
Window* mouseTarget(Window* top, POINT client, POINT screen, UINT message) {
    auto& s = S();
    Window* target = nullptr;
    if (s.capture && windowFrom(handleOf(s.capture))) target = s.capture;
    else {
        Window* hit = childAt(top, client, true);
        target = hit ? hit : top;
        if (inputBlocked(target)) {
            // Disabled windows swallow mouse input (modal loops); keep the arrow.
            if (s.cursor == nullptr || true) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return nullptr;
        }
        SendMessageW(handleOf(target), WM_SETCURSOR, reinterpret_cast<WPARAM>(handleOf(target)), MAKELPARAM(HTCLIENT, message));
    }
    (void)screen;
    return target;
}
LPARAM clientLParam(Window* target, POINT screen) {
    const POINT origin = screenOrigin(target);
    return MAKELPARAM(static_cast<WORD>(static_cast<SHORT>(screen.x - origin.x)), static_cast<WORD>(static_cast<SHORT>(screen.y - origin.y)));
}
void updateHover(Window* target) {
    auto& s = S();
    if (s.hover == target) return;
    Window* old = s.hover;
    s.hover = target;
    if (old && windowFrom(handleOf(old)) && old->trackLeave) {
        old->trackLeave = false;
        queueInput(handleOf(old), WM_MOUSELEAVE, 0, 0, globalCursor());
    }
}

void translateSdlEvent(const SDL_Event& e) {
    auto& s = S();
    switch (e.type) {
    case SDL_EVENT_MOUSE_MOTION: {
        Window* top = windowFromSdl(e.motion.windowID);
        if (!top) break;
        const POINT client{static_cast<LONG>(std::floor(e.motion.x)), static_cast<LONG>(std::floor(e.motion.y))};
        const POINT screen{client.x + top->rect.left, client.y + top->rect.top};
        Window* target = mouseTarget(top, client, screen, WM_MOUSEMOVE);
        updateHover(target);
        if (target) queueInput(handleOf(target), WM_MOUSEMOVE, mouseKeyFlags(), clientLParam(target, screen), screen);
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        Window* top = windowFromSdl(e.button.windowID);
        const bool down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        BYTE vk = 0; UINT downMsg = 0, upMsg = 0, dblMsg = 0; WPARAM extra = 0;
        switch (e.button.button) {
        case SDL_BUTTON_LEFT: vk = VK_LBUTTON; downMsg = WM_LBUTTONDOWN; upMsg = WM_LBUTTONUP; dblMsg = WM_LBUTTONDBLCLK; break;
        case SDL_BUTTON_RIGHT: vk = VK_RBUTTON; downMsg = WM_RBUTTONDOWN; upMsg = WM_RBUTTONUP; dblMsg = WM_RBUTTONDBLCLK; break;
        case SDL_BUTTON_MIDDLE: vk = VK_MBUTTON; downMsg = WM_MBUTTONDOWN; upMsg = WM_MBUTTONUP; dblMsg = WM_MBUTTONDBLCLK; break;
        case SDL_BUTTON_X1: vk = VK_XBUTTON1; downMsg = WM_XBUTTONDOWN; upMsg = WM_XBUTTONUP; dblMsg = WM_XBUTTONDBLCLK; extra = XBUTTON1; break;
        case SDL_BUTTON_X2: vk = VK_XBUTTON2; downMsg = WM_XBUTTONDOWN; upMsg = WM_XBUTTONUP; dblMsg = WM_XBUTTONDBLCLK; extra = XBUTTON2; break;
        default: break;
        }
        if (!vk) break;
        setKey(vk, down);
        if (!top) break;
        const POINT client{static_cast<LONG>(std::floor(e.button.x)), static_cast<LONG>(std::floor(e.button.y))};
        const POINT screen{client.x + top->rect.left, client.y + top->rect.top};
        if (down && s.active != top) activateTopLevel(top, true);
        UINT message = down ? downMsg : upMsg;
        Window* target = mouseTarget(top, client, screen, message);
        if (!target) break;
        if (down && e.button.clicks >= 2 && (e.button.clicks % 2) == 0 && (target->cls->style & CS_DBLCLKS)) message = dblMsg;
        queueInput(handleOf(target), message, mouseKeyFlags() | (extra << 16), clientLParam(target, screen), screen);
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        Window* top = windowFromSdl(e.wheel.windowID);
        if (!top) break;
        float dy = e.wheel.y, dx = e.wheel.x;
        if (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) { dy = -dy; dx = -dx; }
        const POINT screen = globalCursor();
        POINT client{screen.x - top->rect.left, screen.y - top->rect.top};
        Window* hit = childAt(top, client, true);
        Window* target = s.capture ? s.capture : (hit ? hit : (s.focus ? s.focus : top));
        if (inputBlocked(target)) break;
        const auto emit = [&](float delta, float& remainder, UINT message) {
            const float total = delta * WHEEL_DELTA + remainder;
            const int whole = static_cast<int>(total);
            remainder = total - static_cast<float>(whole);
            if (whole != 0)
                queueInput(handleOf(target), message, MAKEWPARAM(mouseKeyFlags(), static_cast<WORD>(static_cast<SHORT>(whole))),
                    MAKELPARAM(static_cast<WORD>(static_cast<SHORT>(screen.x)), static_cast<WORD>(static_cast<SHORT>(screen.y))), screen);
        };
        emit(dy, s.wheelRemainder, WM_MOUSEWHEEL);
        emit(dx, s.hwheelRemainder, WM_MOUSEHWHEEL);
        break;
    }
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const bool down = e.type == SDL_EVENT_KEY_DOWN;
        const KeyMap* key = keyForScancode(e.key.scancode);
        if (!key) break;
        const BYTE side = sidedVk(e.key.scancode);
        const bool wasDown = (s.keyState[side ? side : key->vk] & 0x80) != 0;
        if (side) setKey(side, down);
        setKey(key->vk, down);
        refreshModifierAggregates();
        Window* target = keyboardTarget();
        if (!target || inputBlocked(target)) break;
        const bool alt = (s.keyState[VK_MENU] & 0x80) != 0 && key->vk != VK_CONTROL;
        UINT message = down ? (alt || key->vk == VK_F10 ? WM_SYSKEYDOWN : WM_KEYDOWN) : (alt || key->vk == VK_F10 ? WM_SYSKEYUP : WM_KEYUP);
        if (key->vk == VK_MENU) message = down ? WM_SYSKEYDOWN : WM_SYSKEYUP;
        LPARAM lParam = 1 | (static_cast<LPARAM>(key->scan) << 16) | (key->extended ? (1L << 24) : 0);
        if (alt) lParam |= 1L << 29;
        if (down && (e.key.repeat || wasDown)) lParam |= 1L << 30;
        if (!down) lParam |= (1L << 30) | (1L << 31);
        queueInput(handleOf(target), message, key->vk, static_cast<LPARAM>(static_cast<DWORD>(lParam)), globalCursor());
        break;
    }
    case SDL_EVENT_TEXT_INPUT: {
        Window* target = keyboardTarget();
        if (!target || inputBlocked(target) || !e.text.text) break;
        // Ctrl/Command shortcuts are delivered as key messages only.
        if (s.keyState[VK_CONTROL] & 0x80) break;
        for (wchar_t c : fromUtf8(e.text.text)) queueInput(handleOf(target), WM_CHAR, static_cast<WPARAM>(c), 1, globalCursor());
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_GAINED: {
        if (Window* top = windowFromSdl(e.window.windowID)) {
            activateTopLevel(top, true);
            if (!s.focus || !isDescendant(top, s.focus)) SetFocus(handleOf(top));
            if (s.clipCursor && top->sdl) {
                SDL_Rect area{static_cast<int>(s.clipCursor->left - top->rect.left), static_cast<int>(s.clipCursor->top - top->rect.top),
                    static_cast<int>(s.clipCursor->right - s.clipCursor->left), static_cast<int>(s.clipCursor->bottom - s.clipCursor->top)};
                SDL_SetWindowMouseRect(top->sdl, &area);
            }
        }
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST: {
        Window* top = windowFromSdl(e.window.windowID);
        if (!top) break;
        if (top->sdl) SDL_SetWindowMouseRect(top->sdl, nullptr);
        // Defer the decision: another of our windows may gain focus right away.
        SDL_Event peek[4];
        const int pending = SDL_PeepEvents(peek, 4, SDL_PEEKEVENT, SDL_EVENT_WINDOW_FOCUS_GAINED, SDL_EVENT_WINDOW_FOCUS_GAINED);
        if (s.focus && isDescendant(top, s.focus)) {
            Window* old = s.focus;
            s.focus = nullptr;
            SendMessageW(handleOf(old), WM_KILLFOCUS, 0, 0);
        }
        if (s.capture) ReleaseCapture();
        std::memset(s.keyState, 0, sizeof(s.keyState));
        if (pending <= 0) {
            if (s.active == top) {
                SendMessageW(handleOf(top), WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
                s.active = nullptr;
            }
            if (s.appActive) {
                s.appActive = false;
                for (Window* t : std::vector<Window*>(s.topLevels)) SendMessageW(handleOf(t), WM_ACTIVATEAPP, FALSE, 0);
            }
        }
        break;
    }
    case SDL_EVENT_WINDOW_RESIZED: {
        Window* top = windowFromSdl(e.window.windowID);
        if (!top) break;
        const int w = e.window.data1, h = e.window.data2;
        if (w == top->clientWidth() && h == top->clientHeight()) break;
        top->rect.right = top->rect.left + w;
        top->rect.bottom = top->rect.top + h;
        ensureBacking(top);
        WINDOWPOS pos{handleOf(top), nullptr, static_cast<int>(top->rect.left), static_cast<int>(top->rect.top), w, h, SWP_NOMOVE | SWP_NOZORDER};
        SendMessageW(handleOf(top), WM_WINDOWPOSCHANGED, 0, reinterpret_cast<LPARAM>(&pos));
        invalidateTree(top, true);
        break;
    }
    case SDL_EVENT_WINDOW_MOVED: {
        Window* top = windowFromSdl(e.window.windowID);
        if (!top) break;
        const int w = top->clientWidth(), h = top->clientHeight();
        top->rect = {e.window.data1, e.window.data2, e.window.data1 + w, e.window.data2 + h};
        SendMessageW(handleOf(top), WM_MOVE, 0, MAKELPARAM(top->rect.left, top->rect.top));
        break;
    }
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED: {
        Window* top = windowFromSdl(e.window.windowID);
        if (!top) break;
        top->minimized = e.type == SDL_EVENT_WINDOW_MINIMIZED;
        top->maximized = e.type == SDL_EVENT_WINDOW_MAXIMIZED;
        SendMessageW(handleOf(top), WM_SIZE, top->minimized ? SIZE_MINIMIZED : top->maximized ? SIZE_MAXIMIZED : SIZE_RESTORED,
            MAKELPARAM(top->minimized ? 0 : top->clientWidth(), top->minimized ? 0 : top->clientHeight()));
        if (!top->minimized) { top->dirty = true; invalidateTree(top, false); }
        break;
    }
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        if (Window* top = windowFromSdl(e.window.windowID)) top->dirty = true;
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        updateHover(nullptr);
        break;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        if (Window* top = windowFromSdl(e.window.windowID)) queueInput(handleOf(top), WM_CLOSE, 0, 0, globalCursor());
        break;
    case SDL_EVENT_QUIT: {
        // Command-Q / Dock quit: ask the main window to close like Alt+F4.
        Window* main = nullptr;
        for (Window* top : s.topLevels) if (top->visible && !top->owner) { main = top; break; }
        if (main) queueInput(handleOf(main), WM_CLOSE, 0, 0, globalCursor());
        else PostQuitMessage(0);
        break;
    }
    default: break;
    }
}

void pumpSdl() {
    ensureSdlVideo();
    SDL_Event e;
    while (SDL_PollEvent(&e)) translateSdlEvent(e);
}

bool matches(const MSG& m, HWND filter, UINT minMsg, UINT maxMsg) {
    if (filter == reinterpret_cast<HWND>(static_cast<LONG_PTR>(-1))) { if (m.hwnd) return false; }
    else if (filter) {
        Window* f = windowFrom(filter);
        Window* w = windowFrom(m.hwnd);
        if (!f || !w || !isDescendant(f, w)) return false;
    }
    if (minMsg == 0 && maxMsg == 0) return true;
    return m.message >= minMsg && m.message <= maxMsg;
}

// Retrieves the next message following Windows priorities.
bool nextMessage(MSG* out, HWND filter, UINT minMsg, UINT maxMsg, UINT flags, bool remove) {
    auto& s = S();
    const UINT qs = flags >> 16;
    const bool wantPosted = qs == 0 || (qs & (QS_POSTMESSAGE >> 0)) || (qs & QS_SENDMESSAGE);
    const bool wantInput = qs == 0 || (qs & QS_INPUT);
    const bool wantPaint = qs == 0 || (qs & QS_PAINT);
    const bool wantTimer = qs == 0 || (qs & QS_TIMER);
    if (wantPosted) {
        std::lock_guard guard(s.postedLock);
        for (auto it = s.posted.begin(); it != s.posted.end(); ++it) {
            if (!matches(*it, filter, minMsg, maxMsg)) continue;
            *out = *it;
            if (remove) s.posted.erase(it);
            return true;
        }
    }
    if (wantInput) {
        for (auto it = s.input.begin(); it != s.input.end(); ++it) {
            if (!matches(*it, filter, minMsg, maxMsg)) continue;
            *out = *it;
            if (remove) s.input.erase(it);
            return true;
        }
    }
    if (s.quitPosted && (minMsg == 0 && maxMsg == 0 || (WM_QUIT >= minMsg && WM_QUIT <= maxMsg))) {
        *out = {nullptr, WM_QUIT, static_cast<WPARAM>(s.quitCode), 0, timeNow(), globalCursor()};
        if (remove) s.quitPosted = false;
        return true;
    }
    if (wantPaint && (minMsg == 0 && maxMsg == 0 || (WM_PAINT >= minMsg && WM_PAINT <= maxMsg))) {
        for (Window* top : s.topLevels) {
            if (Window* w = findPaintWindow(top, filter == reinterpret_cast<HWND>(static_cast<LONG_PTR>(-1)) ? nullptr : filter)) {
                *out = {handleOf(w), WM_PAINT, 0, 0, timeNow(), globalCursor()};
                return true;
            }
        }
    }
    if (wantTimer && (minMsg == 0 && maxMsg == 0 || (WM_TIMER >= minMsg && WM_TIMER <= maxMsg))) {
        const std::uint64_t now = nowMs();
        for (Timer& t : s.timers) {
            if (t.due > now) continue;
            MSG m{t.hwnd, WM_TIMER, t.id, reinterpret_cast<LPARAM>(t.proc), timeNow(), globalCursor()};
            if (!matches(m, filter, minMsg, maxMsg)) continue;
            *out = m;
            if (remove) t.due = now + std::max<UINT>(t.elapse, 1);
            return true;
        }
    }
    return false;
}
std::uint64_t nextTimerDelay() {
    std::uint64_t delay = UINT64_MAX;
    const std::uint64_t now = nowMs();
    for (const Timer& t : S().timers) delay = std::min(delay, t.due > now ? t.due - now : 0);
    return delay;
}
bool anyMessage() {
    MSG m;
    return nextMessage(&m, nullptr, 0, 0, 0, false);
}
void waitForEvents(std::uint64_t timeoutMs) {
    presentDirtyWindows();
    const std::uint64_t timer = nextTimerDelay();
    const std::uint64_t wait = std::min(timeoutMs, timer);
    if (wait == 0) return;
    SDL_WaitEventTimeout(nullptr, static_cast<Sint32>(std::min<std::uint64_t>(wait, 1000)));
}
} // namespace

BOOL PeekMessageW(LPMSG message, HWND hwnd, UINT filterMin, UINT filterMax, UINT removeFlags) {
    if (!message) return FALSE;
    pumpSdl();
    presentDirtyWindows();
    if (!nextMessage(message, hwnd, filterMin, filterMax, removeFlags, (removeFlags & PM_REMOVE) != 0)) return FALSE;
    S().messageTime = message->time;
    S().messagePos = message->pt;
    return TRUE;
}
BOOL GetMessageW(LPMSG message, HWND hwnd, UINT filterMin, UINT filterMax) {
    if (!message) return -1;
    for (;;) {
        pumpSdl();
        if (nextMessage(message, hwnd, filterMin, filterMax, 0, true)) break;
        waitForEvents(UINT64_MAX);
    }
    S().messageTime = message->time;
    S().messagePos = message->pt;
    return message->message == WM_QUIT ? FALSE : TRUE;
}
BOOL WaitMessage() {
    pumpSdl();
    while (!anyMessage()) { waitForEvents(UINT64_MAX); pumpSdl(); }
    return TRUE;
}
DWORD MsgWaitForMultipleObjectsEx(DWORD count, const HANDLE* handles, DWORD milliseconds, DWORD, DWORD) {
    const std::uint64_t deadline = milliseconds == INFINITE ? UINT64_MAX : nowMs() + milliseconds;
    for (;;) {
        for (DWORD i = 0; i < count; ++i) if (handles && eventWaitReady(handles[i])) return WAIT_OBJECT_0 + i;
        pumpSdl();
        if (anyMessage()) return WAIT_OBJECT_0 + count;
        const std::uint64_t now = nowMs();
        if (now >= deadline) return WAIT_TIMEOUT;
        const std::uint64_t slice = count ? std::min<std::uint64_t>(deadline - now, 2) : deadline - now;
        waitForEvents(slice);
    }
}
DWORD MsgWaitForMultipleObjects(DWORD count, const HANDLE* handles, BOOL, DWORD milliseconds, DWORD wakeMask) {
    return MsgWaitForMultipleObjectsEx(count, handles, milliseconds, wakeMask, 0);
}
DWORD GetQueueStatus(UINT flags) {
    pumpSdl();
    DWORD status = 0;
    auto& s = S();
    { std::lock_guard guard(s.postedLock); if (!s.posted.empty()) status |= QS_POSTMESSAGE; }
    for (const MSG& m : s.input) {
        if (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST) status |= QS_KEY;
        else if (m.message == WM_MOUSEMOVE) status |= QS_MOUSEMOVE;
        else if (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST) status |= QS_MOUSEBUTTON;
        else status |= QS_POSTMESSAGE;
    }
    if (nextTimerDelay() == 0) status |= QS_TIMER;
    for (Window* top : s.topLevels) if (findPaintWindow(top, nullptr)) { status |= QS_PAINT; break; }
    return (status & flags) | ((status & flags) << 16);
}
DWORD GetMessageTime() { return S().messageTime; }
BOOL InSendMessage() { return FALSE; }
BOOL PostMessageW(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (hwnd && !isLive(hwnd)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    {
        std::lock_guard guard(S().postedLock);
        S().posted.push_back({hwnd, message, wParam, lParam, timeNow(), {}});
    }
    wakeUiThread();
    return TRUE;
}
BOOL PostThreadMessageW(DWORD, UINT message, WPARAM wParam, LPARAM lParam) { return PostMessageW(nullptr, message, wParam, lParam); }
void PostQuitMessage(int exitCode) { S().quitPosted = true; S().quitCode = exitCode; wakeUiThread(); }
BOOL TranslateMessage(const MSG* message) {
    if (!message || (message->message != WM_KEYDOWN && message->message != WM_SYSKEYDOWN)) return FALSE;
    const UINT vk = static_cast<UINT>(message->wParam);
    wchar_t ch = 0;
    switch (vk) {
    case VK_BACK: ch = 8; break;
    case VK_TAB: ch = 9; break;
    case VK_RETURN: ch = 13; break;
    case VK_ESCAPE: ch = 27; break;
    default:
        if ((S().keyState[VK_CONTROL] & 0x80) && vk >= 'A' && vk <= 'Z') ch = static_cast<wchar_t>(vk - 'A' + 1);
        break;
    }
    if (!ch) return FALSE;
    S().input.push_front({message->hwnd, message->message == WM_SYSKEYDOWN ? static_cast<UINT>(WM_SYSCHAR) : static_cast<UINT>(WM_CHAR),
        static_cast<WPARAM>(ch), message->lParam, message->time, message->pt});
    return TRUE;
}
LRESULT DispatchMessageW(const MSG* message) {
    if (!message) return 0;
    if (message->message == WM_TIMER && message->lParam) {
        reinterpret_cast<TIMERPROC>(message->lParam)(message->hwnd, WM_TIMER, message->wParam, timeNow());
        return 0;
    }
    if (!message->hwnd) return 0;
    if (message->message == WM_PAINT) {
        Window* w = windowFrom(message->hwnd);
        const LRESULT result = SendMessageW(message->hwnd, WM_PAINT, 0, 0);
        // A WM_PAINT handler that did not validate would loop forever.
        if (w && windowFrom(message->hwnd)) { w->internalPaint = false; }
        return result;
    }
    return SendMessageW(message->hwnd, message->message, message->wParam, message->lParam);
}

// ====================================================================== timers
UINT_PTR SetTimer(HWND hwnd, UINT_PTR id, UINT elapse, TIMERPROC callback) {
    auto& s = S();
    if (hwnd && !windowFrom(hwnd)) return 0;
    elapse = std::clamp<UINT>(elapse, 10, 0x7FFFFFFF);
    if (hwnd) {
        for (Timer& t : s.timers) if (t.hwnd == hwnd && t.id == id) { t.elapse = elapse; t.proc = callback; t.due = nowMs() + elapse; return id ? id : 1; }
        s.timers.push_back({hwnd, id, elapse, callback, nowMs() + elapse});
        return id ? id : 1;
    }
    const UINT_PTR newId = id ? id : s.nextTimerId++;
    for (Timer& t : s.timers) if (!t.hwnd && t.id == newId) { t.elapse = elapse; t.proc = callback; t.due = nowMs() + elapse; return newId; }
    s.timers.push_back({nullptr, newId, elapse, callback, nowMs() + elapse});
    return newId;
}
BOOL KillTimer(HWND hwnd, UINT_PTR id) {
    auto& timers = S().timers;
    const auto before = timers.size();
    timers.erase(std::remove_if(timers.begin(), timers.end(), [&](const Timer& t) { return t.hwnd == hwnd && t.id == id; }), timers.end());
    auto& s = S();
    std::lock_guard guard(s.postedLock);
    return timers.size() != before;
}

// ====================================================================== DefWindowProc
LRESULT DefWindowProcW(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    switch (message) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        if (cs && cs->lpszName && !isIntResource(cs->lpszName)) w->text = cs->lpszName;
        return TRUE;
    }
    case WM_CLOSE: DestroyWindow(hwnd); return 0;
    case WM_SETTEXT: {
        w->text = lParam ? reinterpret_cast<LPCWSTR>(lParam) : L"";
        if (w->sdl) SDL_SetWindowTitle(w->sdl, toUtf8(w->text).c_str());
        return TRUE;
    }
    case WM_GETTEXT: {
        auto* buffer = reinterpret_cast<LPWSTR>(lParam);
        const int count = static_cast<int>(wParam);
        if (!buffer || count <= 0) return 0;
        const int copy = std::min<int>(static_cast<int>(w->text.size()), count - 1);
        std::wmemcpy(buffer, w->text.data(), static_cast<std::size_t>(copy));
        buffer[copy] = 0;
        return copy;
    }
    case WM_GETTEXTLENGTH: return static_cast<LRESULT>(w->text.size());
    case WM_ERASEBKGND: {
        HBRUSH brush = w->cls->background;
        if (!brush) return 0;
        RECT client{0, 0, w->clientWidth(), w->clientHeight()};
        FillRect(reinterpret_cast<HDC>(wParam), &client, brush);
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR: {
        if (w->isChild() && SendMessageW(handleOf(w->parent), WM_SETCURSOR, wParam, lParam)) return TRUE;
        if (LOWORD(lParam) == HTCLIENT) { SetCursor(w->cls->cursor ? w->cls->cursor : LoadCursorW(nullptr, IDC_ARROW)); return TRUE; }
        return FALSE;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE && !w->minimized && (!S().focus || !isDescendant(w, S().focus))) SetFocus(hwnd);
        return 0;
    case WM_MOUSEACTIVATE: return MA_ACTIVATE;
    case WM_NCHITTEST: return HTCLIENT;
    case WM_WINDOWPOSCHANGED: {
        auto* pos = reinterpret_cast<WINDOWPOS*>(lParam);
        if (pos && !(pos->flags & SWP_NOSIZE))
            SendMessageW(hwnd, WM_SIZE, w->maximized ? SIZE_MAXIMIZED : SIZE_RESTORED, MAKELPARAM(w->clientWidth(), w->clientHeight()));
        if (pos && !(pos->flags & SWP_NOMOVE)) SendMessageW(hwnd, WM_MOVE, 0, MAKELPARAM(w->rect.left, w->rect.top));
        return 0;
    }
    case WM_SYSKEYDOWN:
        if (wParam == VK_F4 && (lParam & (1L << 29))) { PostMessageW(handleOf(topLevelOf(w)), WM_CLOSE, 0, 0); return 0; }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_CLOSE) { SendMessageW(hwnd, WM_CLOSE, 0, 0); return 0; }
        if ((wParam & 0xFFF0) == SC_MINIMIZE) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
        if ((wParam & 0xFFF0) == SC_RESTORE) { ShowWindow(hwnd, SW_RESTORE); return 0; }
        return 0;
    case WM_GETFONT: return reinterpret_cast<LRESULT>(w->font);
    case WM_SETFONT: w->font = reinterpret_cast<HFONT>(wParam); if (LOWORD(lParam)) InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (w->isChild()) return SendMessageW(handleOf(w->parent), message, wParam, lParam);
        return 0;
    default: return 0;
    }
}

// ====================================================================== keyboard state
SHORT GetKeyState(int vk) {
    if (vk < 0 || vk > 255) return 0;
    const BYTE state = S().keyState[vk];
    return static_cast<SHORT>(((state & 0x80) ? 0x8000 : 0) | (state & 0x01));
}
SHORT GetAsyncKeyState(int vk) {
    ensureSdlVideo();
    SDL_PumpEvents();
    if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2) {
        const SDL_MouseButtonFlags buttons = SDL_GetGlobalMouseState(nullptr, nullptr);
        const int button = vk == VK_LBUTTON ? SDL_BUTTON_LEFT : vk == VK_RBUTTON ? SDL_BUTTON_RIGHT : vk == VK_MBUTTON ? SDL_BUTTON_MIDDLE
            : vk == VK_XBUTTON1 ? SDL_BUTTON_X1 : SDL_BUTTON_X2;
        return (buttons & SDL_BUTTON_MASK(button)) ? static_cast<SHORT>(0x8000) : 0;
    }
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    bool down = false;
    for (const KeyMap& key : kKeys) {
        const BYTE side = sidedVk(key.scancode);
        if ((key.vk == vk || side == vk) && key.scancode < count && keys[key.scancode]) { down = true; break; }
    }
    return down ? static_cast<SHORT>(0x8000) : 0;
}
BOOL GetKeyboardState(PBYTE state) {
    if (!state) return FALSE;
    std::memcpy(state, S().keyState, 256);
    return TRUE;
}
BOOL SetKeyboardState(PBYTE state) {
    if (!state) return FALSE;
    std::memcpy(S().keyState, state, 256);
    return TRUE;
}
UINT MapVirtualKeyW(UINT code, UINT mapType) {
    switch (mapType) {
    case MAPVK_VK_TO_VSC: case 4: { // MAPVK_VK_TO_VSC_EX
        if (code == VK_LSHIFT) return 0x2A;
        if (code == VK_RSHIFT) return 0x36;
        if (code == VK_LCONTROL) return 0x1D;
        if (code == VK_RCONTROL) return mapType == 4 ? 0xE01D : 0x1D;
        if (code == VK_LMENU) return 0x38;
        if (code == VK_RMENU) return mapType == 4 ? 0xE038 : 0x38;
        const KeyMap* key = keyForVk(code);
        if (!key) return 0;
        return (mapType == 4 && key->extended) ? (0xE000 | key->scan) : key->scan;
    }
    case MAPVK_VSC_TO_VK: case MAPVK_VSC_TO_VK_EX:
        for (const KeyMap& key : kKeys) {
            if (key.scan != (code & 0xFF) || key.extended) continue;
            if (mapType == MAPVK_VSC_TO_VK_EX) {
                if (key.scancode == SDL_SCANCODE_LSHIFT) return VK_LSHIFT;
                if (key.scancode == SDL_SCANCODE_RSHIFT) return VK_RSHIFT;
                if (key.scancode == SDL_SCANCODE_LCTRL) return VK_LCONTROL;
                if (key.scancode == SDL_SCANCODE_LALT) return VK_LMENU;
            }
            return key.vk;
        }
        return 0;
    case MAPVK_VK_TO_CHAR:
        if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) return code;
        switch (code) {
        case VK_OEM_MINUS: return '-'; case VK_OEM_PLUS: return '='; case VK_OEM_COMMA: return ',';
        case VK_OEM_PERIOD: return '.'; case VK_OEM_1: return ';'; case VK_OEM_2: return '/'; case VK_OEM_3: return '`';
        case VK_OEM_4: return '['; case VK_OEM_5: return '\\'; case VK_OEM_6: return ']'; case VK_OEM_7: return '\'';
        case VK_SPACE: return ' '; case VK_RETURN: return '\r'; case VK_BACK: return '\b'; case VK_TAB: return '\t';
        case VK_ESCAPE: return 0x1B;
        default: return 0;
        }
    default: return 0;
    }
}
int GetKeyNameTextW(LONG lParam, LPWSTR buffer, int count) {
    if (!buffer || count <= 0) return 0;
    const WORD scan = static_cast<WORD>((lParam >> 16) & 0xFF);
    const bool extended = (lParam >> 24) & 1;
    const wchar_t* name = nullptr;
    for (const KeyMap& key : kKeys) {
        if (key.scan == scan && key.extended == extended && key.scancode != SDL_SCANCODE_LGUI && key.scancode != SDL_SCANCODE_RGUI) { name = key.name; break; }
    }
    if (!name) for (const KeyMap& key : kKeys) if (key.scan == scan) { name = key.name; break; }
    if (!name) { buffer[0] = 0; return 0; }
    const int copy = std::min<int>(static_cast<int>(std::wcslen(name)), count - 1);
    std::wmemcpy(buffer, name, static_cast<std::size_t>(copy));
    buffer[copy] = 0;
    return copy;
}
UINT GetDoubleClickTime() { return 500; }
UINT SendInput(UINT count, LPINPUT inputs, int size) {
    if (!inputs || size != static_cast<int>(sizeof(INPUT))) return 0;
    for (UINT i = 0; i < count; ++i) {
        const INPUT& in = inputs[i];
        if (in.type == INPUT_KEYBOARD) {
            const KeyMap* key = keyForVk(in.ki.wVk);
            if (!key) continue;
            SDL_Event e{};
            e.type = (in.ki.dwFlags & KEYEVENTF_KEYUP) ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN;
            e.key.scancode = key->scancode;
            e.key.down = e.type == SDL_EVENT_KEY_DOWN;
            translateSdlEvent(e);
        } else if (in.type == INPUT_MOUSE) {
            POINT p = globalCursor();
            if (in.mi.dwFlags & MOUSEEVENTF_MOVE) {
                if (in.mi.dwFlags & MOUSEEVENTF_ABSOLUTE) {
                    p = {MulDiv(in.mi.dx, GetSystemMetrics(SM_CXSCREEN), 65536), MulDiv(in.mi.dy, GetSystemMetrics(SM_CYSCREEN), 65536)};
                } else { p.x += in.mi.dx; p.y += in.mi.dy; }
                SetCursorPos(p.x, p.y);
            }
            Window* top = topLevelAtScreen(p);
            const auto button = [&](Uint8 which, bool down) {
                SDL_Event e{};
                e.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                e.button.button = which; e.button.down = down; e.button.clicks = 1;
                e.button.windowID = top && top->sdl ? SDL_GetWindowID(top->sdl) : 0;
                e.button.x = static_cast<float>(top ? p.x - top->rect.left : 0); e.button.y = static_cast<float>(top ? p.y - top->rect.top : 0);
                translateSdlEvent(e);
            };
            if (in.mi.dwFlags & MOUSEEVENTF_LEFTDOWN) button(SDL_BUTTON_LEFT, true);
            if (in.mi.dwFlags & MOUSEEVENTF_LEFTUP) button(SDL_BUTTON_LEFT, false);
            if (in.mi.dwFlags & MOUSEEVENTF_RIGHTDOWN) button(SDL_BUTTON_RIGHT, true);
            if (in.mi.dwFlags & MOUSEEVENTF_RIGHTUP) button(SDL_BUTTON_RIGHT, false);
        }
    }
    return count;
}

// ====================================================================== cursors
HCURSOR LoadCursorW(HINSTANCE, LPCWSTR name) {
    if (!isIntResource(name)) return nullptr;
    const int id = static_cast<int>(reinterpret_cast<std::uintptr_t>(name));
    static std::map<int, Cursor*> cache;
    if (auto found = cache.find(id); found != cache.end()) return reinterpret_cast<HCURSOR>(found->second);
    SDL_SystemCursor system = SDL_SYSTEM_CURSOR_DEFAULT;
    switch (id) {
    case 32512: system = SDL_SYSTEM_CURSOR_DEFAULT; break;
    case 32513: system = SDL_SYSTEM_CURSOR_TEXT; break;
    case 32514: system = SDL_SYSTEM_CURSOR_WAIT; break;
    case 32515: system = SDL_SYSTEM_CURSOR_CROSSHAIR; break;
    case 32642: system = SDL_SYSTEM_CURSOR_NWSE_RESIZE; break;
    case 32643: system = SDL_SYSTEM_CURSOR_NESW_RESIZE; break;
    case 32644: system = SDL_SYSTEM_CURSOR_EW_RESIZE; break;
    case 32645: system = SDL_SYSTEM_CURSOR_NS_RESIZE; break;
    case 32646: system = SDL_SYSTEM_CURSOR_MOVE; break;
    case 32648: system = SDL_SYSTEM_CURSOR_NOT_ALLOWED; break;
    case 32649: system = SDL_SYSTEM_CURSOR_POINTER; break;
    case 32650: system = SDL_SYSTEM_CURSOR_PROGRESS; break;
    default: system = SDL_SYSTEM_CURSOR_DEFAULT; break;
    }
    ensureSdlVideo();
    auto* cursor = new Cursor;
    cursor->resource = id;
    cursor->cursor = SDL_CreateSystemCursor(system);
    registerHandle(cursor);
    cache[id] = cursor;
    return reinterpret_cast<HCURSOR>(cursor);
}
HICON LoadIconW(HINSTANCE, LPCWSTR) { return nullptr; }
HCURSOR SetCursor(HCURSOR handle) {
    auto& s = S();
    const HCURSOR old = s.cursor;
    s.cursor = handle;
    auto* cursor = lookup<Cursor>(handle, Kind::Cursor);
    if (!cursor) { SDL_HideCursor(); return old; }
    if (s.showCursorCount >= 0) SDL_ShowCursor();
    if (cursor->cursor) SDL_SetCursor(cursor->cursor);
    return old;
}
HCURSOR GetCursor() { return S().cursor; }
int ShowCursor(BOOL show) {
    auto& s = S();
    s.showCursorCount += show ? 1 : -1;
    if (s.showCursorCount >= 0 && s.cursor) SDL_ShowCursor(); else SDL_HideCursor();
    return s.showCursorCount;
}
BOOL GetCursorPos(LPPOINT point) {
    if (!point) return FALSE;
    ensureSdlVideo();
    *point = globalCursor();
    return TRUE;
}
BOOL SetCursorPos(int x, int y) {
    ensureSdlVideo();
    // Never move the pointer while another application is in front.
    if (!SDL_GetKeyboardFocus()) return FALSE;
    return SDL_WarpMouseGlobal(static_cast<float>(x), static_cast<float>(y)) ? TRUE : FALSE;
}
BOOL GetCursorInfo(PCURSORINFO info) {
    if (!info) return FALSE;
    info->flags = (S().cursor && S().showCursorCount >= 0 && SDL_CursorVisible()) ? CURSOR_SHOWING : 0;
    info->hCursor = S().cursor;
    info->ptScreenPos = globalCursor();
    return TRUE;
}
BOOL ClipCursor(const RECT* rect) {
    auto& s = S();
    if (!rect) {
        s.clipCursor.reset();
        for (Window* top : s.topLevels) if (top->sdl) SDL_SetWindowMouseRect(top->sdl, nullptr);
        return TRUE;
    }
    s.clipCursor = *rect;
    Window* top = s.active;
    if (top && top->sdl && SDL_GetKeyboardFocus() == top->sdl) {
        SDL_Rect area{static_cast<int>(rect->left - top->rect.left), static_cast<int>(rect->top - top->rect.top),
            static_cast<int>(rect->right - rect->left), static_cast<int>(rect->bottom - rect->top)};
        SDL_SetWindowMouseRect(top->sdl, &area);
    }
    return TRUE;
}

// ====================================================================== hooks
HHOOK SetWindowsHookExW(int id, HOOKPROC procedure, HINSTANCE, DWORD) {
    if (!procedure) return nullptr;
    auto* hook = new Hook;
    hook->id = id; hook->proc = procedure;
    registerHandle(hook);
    S().hooks.insert(S().hooks.begin(), hook);
    return reinterpret_cast<HHOOK>(hook);
}
BOOL UnhookWindowsHookEx(HHOOK handle) {
    auto* hook = lookup<Hook>(handle, Kind::Hook);
    if (!hook) return FALSE;
    auto& hooks = S().hooks;
    hooks.erase(std::remove(hooks.begin(), hooks.end(), hook), hooks.end());
    unregisterHandle(hook);
    delete hook;
    return TRUE;
}
LRESULT CallNextHookEx(HHOOK, int, WPARAM, LPARAM) { return 0; }

// ====================================================================== system information
int GetSystemMetrics(int index) {
    ensureSdlVideo();
    SDL_Rect bounds{0, 0, 1280, 800};
    SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &bounds);
    switch (index) {
    case SM_CXSCREEN: return bounds.w;
    case SM_CYSCREEN: return bounds.h;
    case SM_XVIRTUALSCREEN: case SM_YVIRTUALSCREEN: {
        int count = 0; SDL_DisplayID* displays = SDL_GetDisplays(&count);
        int minX = 0, minY = 0;
        for (int i = 0; i < count; ++i) { SDL_Rect r{}; SDL_GetDisplayBounds(displays[i], &r); minX = std::min(minX, r.x); minY = std::min(minY, r.y); }
        SDL_free(displays);
        return index == SM_XVIRTUALSCREEN ? minX : minY;
    }
    case SM_CXVIRTUALSCREEN: case SM_CYVIRTUALSCREEN: {
        int count = 0; SDL_DisplayID* displays = SDL_GetDisplays(&count);
        int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
        for (int i = 0; i < count; ++i) {
            SDL_Rect r{}; SDL_GetDisplayBounds(displays[i], &r);
            minX = std::min(minX, r.x); minY = std::min(minY, r.y); maxX = std::max(maxX, r.x + r.w); maxY = std::max(maxY, r.y + r.h);
        }
        SDL_free(displays);
        if (count == 0) return index == SM_CXVIRTUALSCREEN ? bounds.w : bounds.h;
        return index == SM_CXVIRTUALSCREEN ? maxX - minX : maxY - minY;
    }
    case SM_CMONITORS: { int count = 0; SDL_DisplayID* d = SDL_GetDisplays(&count); SDL_free(d); return std::max(1, count); }
    case SM_CXCURSOR: case SM_CYCURSOR: return 32;
    case SM_CXICON: case SM_CYICON: return 32;
    case SM_CXSMICON: case SM_CYSMICON: return 16;
    case SM_CXDOUBLECLK: case SM_CYDOUBLECLK: return 4;
    case SM_CXDRAG: case SM_CYDRAG: return 4;
    case SM_CXVSCROLL: case SM_CYHSCROLL: return 15;
    case SM_CMOUSEBUTTONS: return 5;
    case SM_MOUSEPRESENT: return 1;
    default: return 0; // frame/caption sizes: the Mac title bar is outside the client
    }
}
BOOL SystemParametersInfoW(UINT action, UINT, PVOID data, UINT) {
    ensureSdlVideo();
    switch (action) {
    case SPI_GETWORKAREA: {
        if (!data) return FALSE;
        SDL_Rect usable{0, 0, 1280, 800};
        SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable);
        *static_cast<RECT*>(data) = {usable.x, usable.y, usable.x + usable.w, usable.y + usable.h};
        return TRUE;
    }
    case SPI_GETFONTSMOOTHING: if (data) *static_cast<BOOL*>(data) = TRUE; return TRUE;
    case SPI_GETFONTSMOOTHINGTYPE: if (data) *static_cast<UINT*>(data) = FE_FONTSMOOTHINGSTANDARD; return TRUE;
    case SPI_GETFONTSMOOTHINGCONTRAST: if (data) *static_cast<UINT*>(data) = 1400; return TRUE;
    case SPI_GETFONTSMOOTHINGORIENTATION: if (data) *static_cast<UINT*>(data) = FE_FONTSMOOTHINGORIENTATIONRGB; return TRUE;
    default: return FALSE;
    }
}
HMONITOR MonitorFromPoint(POINT point, DWORD) {
    ensureSdlVideo();
    SDL_Point p{point.x, point.y};
    SDL_DisplayID id = SDL_GetDisplayForPoint(&p);
    if (!id) id = SDL_GetPrimaryDisplay();
    return reinterpret_cast<HMONITOR>(static_cast<std::uintptr_t>(id));
}
HMONITOR MonitorFromWindow(HWND hwnd, DWORD flags) {
    Window* w = windowFrom(hwnd);
    Window* top = w ? topLevelOf(w) : nullptr;
    if (top && top->sdl) {
        if (SDL_DisplayID id = SDL_GetDisplayForWindow(top->sdl)) return reinterpret_cast<HMONITOR>(static_cast<std::uintptr_t>(id));
    }
    return MonitorFromPoint({0, 0}, flags);
}
BOOL GetMonitorInfoW(HMONITOR monitor, LPMONITORINFO info) {
    if (!info) return FALSE;
    ensureSdlVideo();
    const auto id = static_cast<SDL_DisplayID>(reinterpret_cast<std::uintptr_t>(monitor));
    SDL_Rect bounds{}, usable{};
    if (!SDL_GetDisplayBounds(id, &bounds)) return FALSE;
    SDL_GetDisplayUsableBounds(id, &usable);
    info->rcMonitor = {bounds.x, bounds.y, bounds.x + bounds.w, bounds.y + bounds.h};
    info->rcWork = {usable.x, usable.y, usable.x + usable.w, usable.y + usable.h};
    info->dwFlags = id == SDL_GetPrimaryDisplay() ? MONITORINFOF_PRIMARY : 0;
    return TRUE;
}
BOOL DisableProcessWindowsGhosting() { return TRUE; }
HDESK GetThreadDesktop(DWORD) { static int desktop = 0; return reinterpret_cast<HDESK>(&desktop); }
DWORD GetGuiResources(HANDLE, DWORD flags) {
    if (flags == 0) // GR_GDIOBJECTS
        return static_cast<DWORD>(liveCount(Kind::Pen) + liveCount(Kind::Brush) + liveCount(Kind::Font) + liveCount(Kind::Bitmap)
            + liveCount(Kind::Region) + liveCount(Kind::Dc));
    return static_cast<DWORD>(liveCount(Kind::Window) + liveCount(Kind::Cursor) + liveCount(Kind::Hook));
}
DPI_AWARENESS_CONTEXT GetThreadDpiAwarenessContext() { return DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2; }
DPI_AWARENESS GetAwarenessFromDpiAwarenessContext(DPI_AWARENESS_CONTEXT context) {
    if (context == DPI_AWARENESS_CONTEXT_UNAWARE) return DPI_AWARENESS_UNAWARE;
    if (context == DPI_AWARENESS_CONTEXT_SYSTEM_AWARE) return DPI_AWARENESS_SYSTEM_AWARE;
    return DPI_AWARENESS_PER_MONITOR_AWARE;
}
BOOL SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT) { return TRUE; }
UINT GetDpiForWindow(HWND) { return 96; }
DWORD GetSysColor(int index) {
    switch (index) {
    case COLOR_WINDOW: return RGB(255, 255, 255);
    case COLOR_WINDOWTEXT: case COLOR_BTNTEXT: return RGB(0, 0, 0);
    case COLOR_HIGHLIGHT: return RGB(0, 120, 215);
    case COLOR_HIGHLIGHTTEXT: return RGB(255, 255, 255);
    case COLOR_GRAYTEXT: return RGB(109, 109, 109);
    case COLOR_BTNFACE: default: return RGB(240, 240, 240);
    }
}
HBRUSH GetSysColorBrush(int index) {
    static std::map<int, Brush*> brushes;
    if (auto found = brushes.find(index); found != brushes.end()) return reinterpret_cast<HBRUSH>(found->second);
    auto* brush = new Brush;
    brush->color = GetSysColor(index);
    brush->sysColor = index;
    registerHandle(brush);
    brushes[index] = brush;
    return reinterpret_cast<HBRUSH>(brush);
}

// ====================================================================== dialogs
int MessageBoxW(HWND owner, LPCWSTR text, LPCWSTR caption, UINT type) {
    ensureSdlVideo();
    presentDirtyWindows();
    const std::string message = toUtf8(text ? text : L"");
    const std::string title = toUtf8(caption ? caption : L"ConcordRTS");
    std::vector<SDL_MessageBoxButtonData> buttons;
    const auto add = [&](int id, const char* label) { buttons.push_back({0, id, label}); };
    switch (type & MB_TYPEMASK) {
    case MB_OKCANCEL: add(IDOK, "确定"); add(IDCANCEL, "取消"); break;
    case MB_ABORTRETRYIGNORE: add(IDABORT, "中止"); add(IDRETRY, "重试"); add(IDIGNORE, "忽略"); break;
    case MB_YESNOCANCEL: add(IDYES, "是"); add(IDNO, "否"); add(IDCANCEL, "取消"); break;
    case MB_YESNO: add(IDYES, "是"); add(IDNO, "否"); break;
    case MB_RETRYCANCEL: add(IDRETRY, "重试"); add(IDCANCEL, "取消"); break;
    default: add(IDOK, "确定"); break;
    }
    const int defaultIndex = std::min<int>(static_cast<int>(((type & MB_DEFMASK) >> 8)), static_cast<int>(buttons.size()) - 1);
    buttons[defaultIndex].flags |= SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT;
    for (auto& b : buttons) if (b.buttonID == IDCANCEL || b.buttonID == IDNO || (buttons.size() == 1)) { b.flags |= SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT; break; }
    SDL_MessageBoxFlags flags = SDL_MESSAGEBOX_INFORMATION;
    switch (type & MB_ICONMASK) {
    case MB_ICONERROR: flags = SDL_MESSAGEBOX_ERROR; break;
    case MB_ICONWARNING: flags = SDL_MESSAGEBOX_WARNING; break;
    default: break;
    }
    Window* w = windowFrom(owner);
    Window* top = w ? topLevelOf(w) : S().active;
    SDL_MessageBoxData data{flags, top ? top->sdl : nullptr, title.c_str(), message.c_str(), static_cast<int>(buttons.size()), buttons.data(), nullptr};
    int pressed = buttons[defaultIndex].buttonID;
    if (!SDL_ShowMessageBox(&data, &pressed)) return 0;
    if (pressed < 0) pressed = (type & MB_TYPEMASK) == MB_OK ? IDOK : IDCANCEL;
    return pressed;
}
int MessageBoxA(HWND owner, LPCSTR text, LPCSTR caption, UINT type) {
    const std::wstring wideText = fromAnsi(text), wideCaption = fromAnsi(caption);
    return MessageBoxW(owner, wideText.c_str(), caption ? wideCaption.c_str() : nullptr, type);
}
BOOL MessageBeep(UINT) { return TRUE; }

namespace {
struct DialogResult {
    bool done = false;
    std::string path;
};
void SDLCALL dialogCallback(void* user, const char* const* files, int) {
    auto* result = static_cast<DialogResult*>(user);
    if (files && files[0]) result->path = files[0];
    result->done = true;
}
BOOL runFileDialog(LPOPENFILENAMEW options, bool save) {
    if (!options || !options->lpstrFile || options->nMaxFile == 0) return FALSE;
    ensureSdlVideo();
    std::vector<std::string> names, patterns;
    if (options->lpstrFilter) {
        const wchar_t* p = options->lpstrFilter;
        while (*p) {
            std::wstring name = p; p += name.size() + 1;
            if (!*p) break;
            std::wstring pattern = p; p += pattern.size() + 1;
            std::string converted;
            std::size_t start = 0;
            const std::string utf8 = toUtf8(pattern);
            while (start <= utf8.size()) {
                const std::size_t end = utf8.find(';', start);
                std::string item = utf8.substr(start, end == std::string::npos ? std::string::npos : end - start);
                if (item.rfind("*.", 0) == 0) item = item.substr(2);
                if (item == "*") item = "*";
                if (!item.empty()) { if (!converted.empty()) converted += ';'; converted += item; }
                if (end == std::string::npos) break;
                start = end + 1;
            }
            names.push_back(toUtf8(name));
            patterns.push_back(converted.empty() ? "*" : converted);
        }
    }
    std::vector<SDL_DialogFileFilter> filters;
    for (std::size_t i = 0; i < names.size(); ++i) filters.push_back({names[i].c_str(), patterns[i].c_str()});
    std::string initial = options->lpstrInitialDir ? toUtf8(options->lpstrInitialDir) : std::string();
    Window* owner = windowFrom(options->hwndOwner);
    SDL_Window* parent = owner ? topLevelOf(owner)->sdl : nullptr;
    DialogResult result;
    presentDirtyWindows();
    if (save) SDL_ShowSaveFileDialog(dialogCallback, &result, parent, filters.data(), static_cast<int>(filters.size()), initial.empty() ? nullptr : initial.c_str());
    else SDL_ShowOpenFileDialog(dialogCallback, &result, parent, filters.data(), static_cast<int>(filters.size()), initial.empty() ? nullptr : initial.c_str(), false);
    while (!result.done) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_WINDOW_EXPOSED) if (Window* t = windowFromSdl(e.window.windowID)) t->dirty = true;
        }
        presentDirtyWindows();
        SDL_Delay(10);
    }
    if (result.path.empty()) return FALSE;
    const std::wstring wide = fromUtf8(result.path);
    if (wide.size() + 1 > options->nMaxFile) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    std::wmemcpy(options->lpstrFile, wide.c_str(), wide.size() + 1);
    const std::size_t slash = wide.find_last_of(L'/');
    const std::size_t dot = wide.find_last_of(L'.');
    options->nFileOffset = static_cast<WORD>(slash == std::wstring::npos ? 0 : slash + 1);
    options->nFileExtension = static_cast<WORD>(dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash) ? wide.size() : dot + 1);
    if (options->lpstrFileTitle && options->nMaxFileTitle) {
        const std::wstring title = wide.substr(options->nFileOffset);
        const std::size_t copy = std::min<std::size_t>(title.size(), options->nMaxFileTitle - 1);
        std::wmemcpy(options->lpstrFileTitle, title.c_str(), copy);
        options->lpstrFileTitle[copy] = 0;
    }
    return TRUE;
}
} // namespace
BOOL GetOpenFileNameW(LPOPENFILENAMEW options) { return runFileDialog(options, false); }
BOOL GetSaveFileNameW(LPOPENFILENAMEW options) { return runFileDialog(options, true); }

// ====================================================================== rectangles
BOOL OffsetRect(LPRECT rect, int dx, int dy) {
    if (!rect) return FALSE;
    rect->left += dx; rect->right += dx; rect->top += dy; rect->bottom += dy;
    return TRUE;
}
BOOL InflateRect(LPRECT rect, int dx, int dy) {
    if (!rect) return FALSE;
    rect->left -= dx; rect->right += dx; rect->top -= dy; rect->bottom += dy;
    return TRUE;
}
BOOL IsRectEmpty(const RECT* rect) { return !rect || rect->right <= rect->left || rect->bottom <= rect->top; }
BOOL IntersectRect(LPRECT out, const RECT* a, const RECT* b) {
    if (!out || !a || !b) return FALSE;
    RECT r{std::max(a->left, b->left), std::max(a->top, b->top), std::min(a->right, b->right), std::min(a->bottom, b->bottom)};
    if (IsRectEmpty(&r)) { *out = {0, 0, 0, 0}; return FALSE; }
    *out = r;
    return TRUE;
}
BOOL UnionRect(LPRECT out, const RECT* a, const RECT* b) {
    if (!out || !a || !b) return FALSE;
    if (IsRectEmpty(a)) { if (IsRectEmpty(b)) { *out = {0, 0, 0, 0}; return FALSE; } *out = *b; return TRUE; }
    if (IsRectEmpty(b)) { *out = *a; return TRUE; }
    *out = {std::min(a->left, b->left), std::min(a->top, b->top), std::max(a->right, b->right), std::max(a->bottom, b->bottom)};
    return TRUE;
}
BOOL SubtractRect(LPRECT out, const RECT* a, const RECT* b) {
    if (!out || !a || !b) return FALSE;
    *out = *a;
    RECT i{};
    if (!IntersectRect(&i, a, b)) return !IsRectEmpty(out);
    if (i.top == a->top && i.bottom == a->bottom) {
        if (i.left == a->left) out->left = i.right; else if (i.right == a->right) out->right = i.left;
    } else if (i.left == a->left && i.right == a->right) {
        if (i.top == a->top) out->top = i.bottom; else if (i.bottom == a->bottom) out->bottom = i.top;
    }
    if (IsRectEmpty(out)) { *out = {0, 0, 0, 0}; return FALSE; }
    return TRUE;
}
BOOL EqualRect(const RECT* a, const RECT* b) {
    return a && b && a->left == b->left && a->top == b->top && a->right == b->right && a->bottom == b->bottom;
}
BOOL PtInRect(const RECT* rect, POINT point) {
    return rect && point.x >= rect->left && point.x < rect->right && point.y >= rect->top && point.y < rect->bottom;
}
BOOL SetRect(LPRECT rect, int left, int top, int right, int bottom) { if (!rect) return FALSE; *rect = {left, top, right, bottom}; return TRUE; }
BOOL SetRectEmpty(LPRECT rect) { if (!rect) return FALSE; *rect = {0, 0, 0, 0}; return TRUE; }
BOOL CopyRect(LPRECT out, const RECT* in) { if (!out || !in) return FALSE; *out = *in; return TRUE; }
