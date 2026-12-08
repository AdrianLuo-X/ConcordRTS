// ConcordRTS Win32 compatibility layer: GDI text on SDL3_ttf, with macOS font
// discovery through CoreText.
#include "internal.h"
#include <SDL3_ttf/SDL_ttf.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>

namespace w32 {

namespace {
std::recursive_mutex& ttfLock() { static auto* lock = new std::recursive_mutex; return *lock; }

bool ensureTtf() {
    static bool ready = [] { return TTF_Init(); }();
    return ready;
}

std::string cfString(CFStringRef value) {
    if (!value) return {};
    const CFIndex length = CFStringGetMaximumSizeForEncoding(CFStringGetLength(value), kCFStringEncodingUTF8) + 1;
    std::string out(static_cast<std::size_t>(length), '\0');
    if (!CFStringGetCString(value, out.data(), length, kCFStringEncodingUTF8)) return {};
    out.resize(std::strlen(out.c_str()));
    return out;
}

struct ResolvedFile {
    std::string path;
    std::string family;
    std::string style;
    bool syntheticBold = false;
    bool syntheticItalic = false;
};

// Finds the installed font file CoreText would use for a family and traits.
ResolvedFile resolveWithCoreText(const std::string& family, bool bold, bool italic) {
    ResolvedFile result;
    CFStringRef name = CFStringCreateWithCString(nullptr, family.c_str(), kCFStringEncodingUTF8);
    if (!name) return result;
    CFMutableDictionaryRef attributes = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(attributes, kCTFontFamilyNameAttribute, name);
    std::uint32_t symbolic = (bold ? kCTFontBoldTrait : 0) | (italic ? kCTFontItalicTrait : 0);
    CFNumberRef traitValue = CFNumberCreate(nullptr, kCFNumberSInt32Type, &symbolic);
    CFMutableDictionaryRef traits = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(traits, kCTFontSymbolicTrait, traitValue);
    CFDictionarySetValue(attributes, kCTFontTraitsAttribute, traits);
    CTFontDescriptorRef request = CTFontDescriptorCreateWithAttributes(attributes);
    CFSetRef mandatory = nullptr;
    {
        const void* keys[] = {kCTFontFamilyNameAttribute};
        mandatory = CFSetCreate(nullptr, keys, 1, &kCFTypeSetCallBacks);
    }
    CTFontDescriptorRef match = CTFontDescriptorCreateMatchingFontDescriptor(request, mandatory);
    if (match) {
        CFURLRef url = static_cast<CFURLRef>(CTFontDescriptorCopyAttribute(match, kCTFontURLAttribute));
        if (url) {
            char path[4096];
            if (CFURLGetFileSystemRepresentation(url, true, reinterpret_cast<UInt8*>(path), sizeof(path))) result.path = path;
            CFRelease(url);
        }
        CFStringRef familyName = static_cast<CFStringRef>(CTFontDescriptorCopyAttribute(match, kCTFontFamilyNameAttribute));
        CFStringRef styleName = static_cast<CFStringRef>(CTFontDescriptorCopyAttribute(match, kCTFontStyleNameAttribute));
        result.family = cfString(familyName);
        result.style = cfString(styleName);
        if (familyName) CFRelease(familyName);
        if (styleName) CFRelease(styleName);
        CFDictionaryRef matchedTraits = static_cast<CFDictionaryRef>(CTFontDescriptorCopyAttribute(match, kCTFontTraitsAttribute));
        std::uint32_t matchedSymbolic = 0;
        if (matchedTraits) {
            if (auto value = static_cast<CFNumberRef>(CFDictionaryGetValue(matchedTraits, kCTFontSymbolicTrait)))
                CFNumberGetValue(value, kCFNumberSInt32Type, &matchedSymbolic);
            CFRelease(matchedTraits);
        }
        result.syntheticBold = bold && !(matchedSymbolic & kCTFontBoldTrait);
        result.syntheticItalic = italic && !(matchedSymbolic & kCTFontItalicTrait);
        CFRelease(match);
    }
    CFRelease(mandatory);
    CFRelease(request);
    CFRelease(traits);
    CFRelease(traitValue);
    CFRelease(attributes);
    CFRelease(name);
    return result;
}

// Windows face names used by the game, mapped to macOS families.
std::vector<std::string> candidateFamilies(const std::wstring& face) {
    const std::string utf8 = toUtf8(face);
    std::string lower = utf8;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::vector<std::string> out;
    const bool cjk = lower.find("yahei") != std::string::npos || lower.find("simhei") != std::string::npos
        || lower.find("simsun") != std::string::npos || lower.find("nsimsun") != std::string::npos
        || lower.find("dengxian") != std::string::npos || lower.find("mingliu") != std::string::npos
        || lower.find("jhenghei") != std::string::npos || utf8 == "微软雅黑" || utf8 == "宋体" || utf8 == "黑体"
        || utf8 == "新宋体" || utf8 == "楷体" || utf8 == "仿宋";
    if (cjk) {
        if (lower.find("sun") != std::string::npos || utf8 == "宋体" || utf8 == "新宋体") out.push_back("Songti SC");
        out.insert(out.end(), {"PingFang SC", "Hiragino Sans GB", "STHeiti"});
    } else if (lower == "ms sans serif" || lower == "system" || lower == "ms shell dlg" || lower == "ms shell dlg 2"
        || lower == "segoe ui" || lower.empty()) {
        out.insert(out.end(), {"Tahoma", "Helvetica Neue", "Helvetica"});
    } else if (lower == "consolas" || lower == "lucida console" || lower == "fixedsys" || lower == "terminal") {
        out.insert(out.end(), {"Menlo", "Courier New"});
    } else {
        out.push_back(utf8);
    }
    out.insert(out.end(), {"Arial", "Helvetica"});
    return out;
}

TTF_Font* openFace(const ResolvedFile& file, float size) {
    TTF_Font* font = TTF_OpenFont(file.path.c_str(), size);
    if (!font) return nullptr;
    const int faces = static_cast<int>(TTF_GetNumFontFaces(font));
    if (faces <= 1 || file.family.empty()) return font;
    // Collections: pick the face CoreText matched.
    for (int index = 0; index < faces; ++index) {
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetStringProperty(props, TTF_PROP_FONT_CREATE_FILENAME_STRING, file.path.c_str());
        SDL_SetFloatProperty(props, TTF_PROP_FONT_CREATE_SIZE_FLOAT, size);
        SDL_SetNumberProperty(props, TTF_PROP_FONT_CREATE_FACE_NUMBER, index);
        TTF_Font* candidate = TTF_OpenFontWithProperties(props);
        SDL_DestroyProperties(props);
        if (!candidate) continue;
        const char* family = TTF_GetFontFamilyName(candidate);
        const char* style = TTF_GetFontStyleName(candidate);
        if (family && file.family == family && (file.style.empty() || (style && file.style == style))) {
            TTF_CloseFont(font);
            return candidate;
        }
        TTF_CloseFont(candidate);
    }
    return font;
}

TTF_Font* openFallback(const char* family, float size) {
    const ResolvedFile file = resolveWithCoreText(family, false, false);
    if (file.path.empty()) return nullptr;
    return openFace(file, size);
}
} // namespace

struct FontFace {
    TTF_Font* font = nullptr;
    std::vector<TTF_Font*> fallbacks;
    int ascent = 0, descent = 0, height = 0, emPixels = 0;
    int aveCharWidth = 0, maxCharWidth = 0, weight = FW_NORMAL;
    bool antialias = true;
    bool underline = false, strikeOut = false;
    ~FontFace() {
        std::lock_guard guard(ttfLock());
        if (font) TTF_CloseFont(font);
        for (TTF_Font* f : fallbacks) TTF_CloseFont(f);
    }
};

namespace {
struct FaceKey {
    std::wstring face;
    int height, weight; bool italic, underline, strike; int quality;
    bool operator<(const FaceKey& o) const {
        return std::tie(face, height, weight, italic, underline, strike, quality)
            < std::tie(o.face, o.height, o.weight, o.italic, o.underline, o.strike, o.quality);
    }
};
std::map<FaceKey, std::shared_ptr<FontFace>>& faceCache() { static auto* cache = new std::map<FaceKey, std::shared_ptr<FontFace>>; return *cache; }

std::shared_ptr<FontFace> buildFace(const FaceKey& key) {
    auto face = std::make_shared<FontFace>();
    if (!ensureTtf()) return face;
    const bool bold = key.weight >= FW_SEMIBOLD;
    ResolvedFile file;
    for (const std::string& family : candidateFamilies(key.face)) {
        file = resolveWithCoreText(family, bold, key.italic);
        if (!file.path.empty()) break;
    }
    if (file.path.empty()) return face;
    int requested = key.height;
    float size = requested < 0 ? static_cast<float>(-requested) : requested > 0 ? static_cast<float>(requested) : 12.0f;
    TTF_Font* font = openFace(file, size);
    if (!font) return face;
    if (requested > 0) {
        // Positive heights name the cell (ascent + descent) height.
        const int cell = TTF_GetFontHeight(font);
        if (cell > 0) { size = size * static_cast<float>(requested) / static_cast<float>(cell); TTF_SetFontSize(font, size); }
    }
    int style = TTF_STYLE_NORMAL;
    if (file.syntheticBold) style |= TTF_STYLE_BOLD;
    if (file.syntheticItalic) style |= TTF_STYLE_ITALIC;
    if (key.underline) style |= TTF_STYLE_UNDERLINE;
    if (key.strike) style |= TTF_STYLE_STRIKETHROUGH;
    TTF_SetFontStyle(font, static_cast<TTF_FontStyleFlags>(style));
    TTF_SetFontHinting(font, TTF_HINTING_LIGHT);
    // CJK and symbol coverage for every face.
    for (const char* family : {"PingFang SC", "Hiragino Sans GB", "Apple Symbols"}) {
        if (file.family == family) continue;
        if (TTF_Font* fallback = openFallback(family, size)) {
            TTF_SetFontStyle(fallback, static_cast<TTF_FontStyleFlags>(style & (TTF_STYLE_BOLD | TTF_STYLE_UNDERLINE | TTF_STYLE_STRIKETHROUGH)));
            if (TTF_AddFallbackFont(font, fallback)) face->fallbacks.push_back(fallback);
            else TTF_CloseFont(fallback);
        }
    }
    face->font = font;
    face->ascent = TTF_GetFontAscent(font);
    face->descent = -TTF_GetFontDescent(font);
    face->height = face->ascent + face->descent;
    face->emPixels = static_cast<int>(std::lround(size));
    face->weight = key.weight == 0 ? FW_NORMAL : key.weight;
    face->antialias = key.quality != NONANTIALIASED_QUALITY;
    int w = 0, h = 0;
    TTF_GetStringSize(font, "x", 1, &w, &h);
    face->aveCharWidth = std::max(1, w);
    TTF_GetStringSize(font, "W", 1, &w, &h);
    face->maxCharWidth = std::max(1, w * 2); // CJK glyphs are double width
    return face;
}

std::shared_ptr<FontFace> faceFor(Font* font, int deviceHeight) {
    if (!font) return nullptr;
    FaceKey key{font->log.lfFaceName, deviceHeight, static_cast<int>(font->log.lfWeight), font->log.lfItalic != 0,
        font->log.lfUnderline != 0, font->log.lfStrikeOut != 0, font->log.lfQuality};
    std::lock_guard guard(ttfLock());
    auto& cache = faceCache();
    const auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    auto face = buildFace(key);
    cache.emplace(key, face);
    return face;
}

std::wstring sanitize(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) {
        if (c == L'\t') out.push_back(L' ');
        else if (c >= 0x20 || c == 0) { if (c) out.push_back(c); }
    }
    return out;
}

// LRU cache of rendered strings.
struct RunKey {
    const FontFace* face;
    std::wstring text;
    bool operator==(const RunKey& o) const { return face == o.face && text == o.text; }
};
struct RunKeyHash {
    std::size_t operator()(const RunKey& k) const { return std::hash<std::wstring>()(k.text) ^ (std::hash<const void*>()(k.face) << 1); }
};
struct RunCache {
    std::list<std::pair<RunKey, std::shared_ptr<const TextRun>>> order;
    std::unordered_map<RunKey, decltype(order)::iterator, RunKeyHash> index;
};
RunCache& runCache() { static auto* cache = new RunCache; return *cache; }

std::shared_ptr<const TextRun> renderWithFace(const std::shared_ptr<FontFace>& face, std::wstring_view raw) {
    auto run = std::make_shared<TextRun>();
    if (!face || !face->font) return run;
    const std::wstring text = sanitize(raw);
    if (text.empty()) { run->height = face->height; return run; }
    std::lock_guard guard(ttfLock());
    RunCache& cache = runCache();
    RunKey key{face.get(), text};
    if (const auto found = cache.index.find(key); found != cache.index.end()) {
        cache.order.splice(cache.order.begin(), cache.order, found->second);
        return found->second->second;
    }
    const std::string utf8 = toUtf8(text);
    int advance = 0, h = 0;
    TTF_GetStringSize(face->font, utf8.c_str(), utf8.size(), &advance, &h);
    run->advance = advance;
    SDL_Surface* rendered = TTF_RenderText_Blended(face->font, utf8.c_str(), utf8.size(), SDL_Color{255, 255, 255, 255});
    if (rendered) {
        SDL_Surface* argb = SDL_ConvertSurface(rendered, SDL_PIXELFORMAT_ARGB8888);
        SDL_DestroySurface(rendered);
        if (argb) {
            run->width = argb->w;
            run->height = argb->h;
            run->alpha.resize(static_cast<std::size_t>(argb->w) * argb->h);
            for (int y = 0; y < argb->h; ++y) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(argb->pixels) + y * argb->pitch);
                for (int x = 0; x < argb->w; ++x) {
                    std::uint8_t a = static_cast<std::uint8_t>(row[x] >> 24);
                    if (!face->antialias) a = a >= 128 ? 255 : 0;
                    run->alpha[static_cast<std::size_t>(y) * argb->w + x] = a;
                }
            }
            SDL_DestroySurface(argb);
        }
    }
    if (run->height == 0) run->height = face->height;
    cache.order.emplace_front(key, run);
    cache.index[key] = cache.order.begin();
    while (cache.order.size() > 4096) {
        cache.index.erase(cache.order.back().first);
        cache.order.pop_back();
    }
    return run;
}

int deviceFontHeight(Dc& dc, Font* font) {
    const int h = font->log.lfHeight;
    if (dc.state.mapMode == MM_TEXT) return h;
    const int scaled = dc.scaleY(h);
    return scaled == 0 ? (h < 0 ? -1 : 1) : (h < 0 ? -std::abs(scaled) : std::abs(scaled));
}
} // namespace

Font* currentFont(Dc& dc) {
    Font* font = lookup<Font>(dc.state.font, Kind::Font);
    return font ? font : lookup<Font>(stockObject(SYSTEM_FONT), Kind::Font);
}
FontMetrics fontMetrics(Font* font) {
    FontMetrics m;
    auto face = faceFor(font, font ? font->log.lfHeight : 0);
    if (!face) return m;
    m.height = face->height; m.ascent = face->ascent; m.descent = face->descent;
    m.internalLeading = std::max(0, face->height - face->emPixels);
    m.aveCharWidth = face->aveCharWidth; m.maxCharWidth = face->maxCharWidth; m.weight = face->weight;
    return m;
}
SIZE measureText(Font* font, std::wstring_view text) {
    auto face = faceFor(font, font ? font->log.lfHeight : 0);
    if (!face || !face->font) return {0, 0};
    const std::wstring clean = sanitize(text);
    int w = 0, h = 0;
    if (!clean.empty()) {
        std::lock_guard guard(ttfLock());
        const std::string utf8 = toUtf8(clean);
        TTF_GetStringSize(face->font, utf8.c_str(), utf8.size(), &w, &h);
    }
    return {w, face->height};
}
std::shared_ptr<const TextRun> renderText(Font* font, std::wstring_view text) {
    return renderWithFace(faceFor(font, font ? font->log.lfHeight : 0), text);
}
bool fontHasGlyph(Font* font, char32_t ch) {
    auto face = faceFor(font, font ? font->log.lfHeight : 0);
    if (!face || !face->font) return false;
    std::lock_guard guard(ttfLock());
    if (TTF_FontHasGlyph(face->font, ch)) return true;
    for (TTF_Font* fallback : face->fallbacks) if (TTF_FontHasGlyph(fallback, ch)) return true;
    return false;
}

namespace {
void blendCoverage(Dc& dc, const TextRun& run, int left, int top, std::uint32_t color, const Region& clip) {
    const Surface s = dc.surface();
    if (!s.valid() || run.alpha.empty()) return;
    const RECT area{left, top, left + run.width, top + run.height};
    const unsigned cr = (color >> 16) & 0xFF, cg = (color >> 8) & 0xFF, cb = color & 0xFF;
    clip.forEachRect([&](int cl, int ct, int crr, int cbb) {
        const int x0 = std::max<int>(area.left, cl), x1 = std::min<int>(area.right, crr);
        const int y0 = std::max<int>(area.top, ct), y1 = std::min<int>(area.bottom, cbb);
        for (int y = y0; y < y1; ++y) {
            std::uint32_t* out = s.row(y);
            const std::uint8_t* a = run.alpha.data() + static_cast<std::size_t>(y - top) * run.width;
            for (int x = x0; x < x1; ++x) {
                const unsigned alpha = a[x - left];
                if (alpha == 0) continue;
                if (alpha == 255) { out[x] = color; continue; }
                const std::uint32_t d = out[x];
                const unsigned r = (cr * alpha + ((d >> 16) & 0xFF) * (255 - alpha) + 127) / 255;
                const unsigned g = (cg * alpha + ((d >> 8) & 0xFF) * (255 - alpha) + 127) / 255;
                const unsigned b = (cb * alpha + (d & 0xFF) * (255 - alpha) + 127) / 255;
                out[x] = (r << 16) | (g << 8) | b;
            }
        }
    });
}
} // namespace

void drawTextRun(Dc& dc, int x, int y, std::wstring_view text, const RECT* clipRect, UINT options, const RECT* opaqueRect) {
    Font* font = currentFont(dc);
    auto face = faceFor(font, deviceFontHeight(dc, font));
    if (!face) return;
    const POINT origin = dc.deviceOrigin();
    Region clip = dc.effectiveClip();
    if (options & ETO_OPAQUE && opaqueRect) {
        const POINT a = dc.toDevice(opaqueRect->left, opaqueRect->top), b = dc.toDevice(opaqueRect->right, opaqueRect->bottom);
        fillRectDevice(dc, {a.x, a.y, b.x, b.y}, dc.state.bkColor);
    }
    if ((options & ETO_CLIPPED) && clipRect) {
        const POINT a = dc.toDevice(clipRect->left, clipRect->top), b = dc.toDevice(clipRect->right, clipRect->bottom);
        clip = Region::combine(clip, Region::fromRect(a.x + origin.x, a.y + origin.y, b.x + origin.x, b.y + origin.y), RGN_AND);
    }
    const bool updateCp = (dc.state.textAlign & TA_UPDATECP) != 0;
    POINT p = dc.toDevice(updateCp ? dc.state.current.x : x, updateCp ? dc.state.current.y : y);
    auto run = renderWithFace(face, text);
    const UINT horizontal = dc.state.textAlign & (TA_LEFT | TA_RIGHT | TA_CENTER);
    const UINT vertical = dc.state.textAlign & (TA_TOP | TA_BOTTOM | TA_BASELINE);
    int left = p.x;
    if (horizontal == TA_CENTER) left -= run->advance / 2;
    else if (horizontal == TA_RIGHT) left -= run->advance;
    int top = p.y;
    if (vertical == TA_BASELINE) top -= face->ascent;
    else if (vertical == TA_BOTTOM) top -= face->height;
    if (dc.state.bkMode == OPAQUE && !(options & ETO_OPAQUE)) {
        const Region box = Region::combine(clip, Region::fromRect(left + origin.x, top + origin.y,
            left + origin.x + run->advance, top + origin.y + face->height), RGN_AND);
        Region device = box; device.offset(-origin.x, -origin.y);
        fillRegionSolid(dc, device, dc.state.bkColor);
    }
    blendCoverage(dc, *run, left + origin.x, top + origin.y, pixelFromColor(dc.state.textColor), clip);
    if (updateCp) {
        const int advanceLogical = dc.state.mapMode == MM_TEXT ? run->advance : static_cast<int>(std::lround(
            static_cast<double>(run->advance) * dc.state.windowExt.cx / std::max<LONG>(1, dc.state.viewportExt.cx)));
        if (horizontal == TA_RIGHT) dc.state.current.x -= advanceLogical;
        else if (horizontal != TA_CENTER) dc.state.current.x += advanceLogical;
    }
}

} // namespace w32

using namespace w32;

BOOL ExtTextOutW(HDC handle, int x, int y, UINT options, const RECT* rect, LPCWSTR text, UINT count, const INT* dx) {
    Dc* dc = dcFrom(handle);
    if (!dc) return FALSE;
    std::wstring_view view = text ? std::wstring_view(text, count) : std::wstring_view();
    if (!dx || view.empty()) {
        drawTextRun(*dc, x, y, view, rect, options, rect);
        return TRUE;
    }
    // Explicit advances: draw character by character.
    if ((options & ETO_OPAQUE) && rect) drawTextRun(*dc, x, y, std::wstring_view(), rect, ETO_OPAQUE, rect);
    const UINT align = dc->state.textAlign;
    int total = 0;
    for (UINT i = 0; i < count; ++i) total += dx[i];
    int penX = x;
    if ((align & TA_CENTER) == TA_CENTER) penX -= total / 2;
    else if (align & TA_RIGHT) penX -= total;
    dc->state.textAlign = (align & ~(TA_RIGHT | TA_CENTER | TA_UPDATECP)) | TA_LEFT;
    for (UINT i = 0; i < count; ++i) {
        drawTextRun(*dc, penX, y, view.substr(i, 1), rect, options & ~ETO_OPAQUE, nullptr);
        penX += dx[i];
    }
    dc->state.textAlign = align;
    return TRUE;
}
BOOL ExtTextOutA(HDC dc, int x, int y, UINT options, const RECT* rect, LPCSTR text, UINT count, const INT* dx) {
    const std::wstring wide = fromAnsi(text, static_cast<int>(count));
    return ExtTextOutW(dc, x, y, options, rect, wide.c_str(), static_cast<UINT>(wide.size()), dx ? nullptr : nullptr);
}
BOOL TextOutW(HDC dc, int x, int y, LPCWSTR text, int count) {
    if (!text) return FALSE;
    return ExtTextOutW(dc, x, y, 0, nullptr, text, static_cast<UINT>(count < 0 ? std::wcslen(text) : count), nullptr);
}
BOOL TextOutA(HDC dc, int x, int y, LPCSTR text, int count) {
    const std::wstring wide = fromAnsi(text, count);
    return TextOutW(dc, x, y, wide.c_str(), static_cast<int>(wide.size()));
}
BOOL GetTextExtentPoint32W(HDC handle, LPCWSTR text, int count, LPSIZE size) {
    Dc* dc = dcFrom(handle);
    if (!dc || !size) return FALSE;
    Font* font = currentFont(*dc);
    *size = measureText(font, text ? std::wstring_view(text, static_cast<std::size_t>(std::max(0, count))) : std::wstring_view());
    if (dc->state.mapMode != MM_TEXT && dc->state.viewportExt.cx && dc->state.viewportExt.cy) {
        size->cx = static_cast<LONG>(std::lround(static_cast<double>(size->cx) * dc->state.windowExt.cx / dc->state.viewportExt.cx));
        size->cy = static_cast<LONG>(std::lround(static_cast<double>(size->cy) * dc->state.windowExt.cy / dc->state.viewportExt.cy));
    }
    return TRUE;
}
BOOL GetTextExtentPoint32A(HDC dc, LPCSTR text, int count, LPSIZE size) {
    const std::wstring wide = fromAnsi(text, count);
    return GetTextExtentPoint32W(dc, wide.c_str(), static_cast<int>(wide.size()), size);
}
BOOL GetTextMetricsW(HDC handle, TEXTMETRICW* metrics) {
    Dc* dc = dcFrom(handle);
    if (!dc || !metrics) return FALSE;
    Font* font = currentFont(*dc);
    const FontMetrics m = fontMetrics(font);
    *metrics = {};
    metrics->tmHeight = m.height; metrics->tmAscent = m.ascent; metrics->tmDescent = m.descent;
    metrics->tmInternalLeading = m.internalLeading; metrics->tmAveCharWidth = m.aveCharWidth;
    metrics->tmMaxCharWidth = m.maxCharWidth; metrics->tmWeight = m.weight;
    metrics->tmDigitizedAspectX = metrics->tmDigitizedAspectY = 96;
    metrics->tmFirstChar = 0x20; metrics->tmLastChar = 0xFFFF; metrics->tmDefaultChar = 0x25A1; metrics->tmBreakChar = 0x20;
    metrics->tmItalic = font->log.lfItalic; metrics->tmUnderlined = font->log.lfUnderline; metrics->tmStruckOut = font->log.lfStrikeOut;
    metrics->tmPitchAndFamily = 0x06; metrics->tmCharSet = font->log.lfCharSet;
    return TRUE;
}
DWORD GetGlyphIndicesW(HDC handle, LPCWSTR text, int count, LPWORD indices, DWORD flags) {
    Dc* dc = dcFrom(handle);
    if (!dc || !text || !indices || count < 0) return GDI_ERROR;
    Font* font = currentFont(*dc);
    for (int i = 0; i < count; ++i) {
        const bool present = fontHasGlyph(font, static_cast<char32_t>(text[i]));
        indices[i] = present ? static_cast<WORD>(std::max<int>(1, static_cast<int>(text[i]) & 0xFFFF))
                             : ((flags & GGI_MARK_NONEXISTING_GLYPHS) ? 0xFFFF : 0);
    }
    return static_cast<DWORD>(count);
}
int GetTextFaceW(HDC handle, int count, LPWSTR name) {
    Dc* dc = dcFrom(handle);
    if (!dc) return 0;
    Font* font = currentFont(*dc);
    const int length = static_cast<int>(std::wcslen(font->log.lfFaceName));
    if (!name) return length + 1;
    const int copy = std::min(length, count - 1);
    if (copy < 0) return 0;
    std::wmemcpy(name, font->log.lfFaceName, static_cast<std::size_t>(copy));
    name[copy] = 0;
    return copy;
}
HFONT CreateFontIndirectW(const LOGFONTW* log) {
    if (!log) return nullptr;
    auto* font = new Font;
    font->log = *log;
    font->log.lfFaceName[LF_FACESIZE - 1] = 0;
    registerHandle(font);
    return reinterpret_cast<HFONT>(font);
}
HFONT CreateFontW(int height, int width, int escapement, int orientation, int weight, DWORD italic, DWORD underline,
    DWORD strikeOut, DWORD charSet, DWORD outPrecision, DWORD clipPrecision, DWORD quality, DWORD pitchAndFamily, LPCWSTR faceName) {
    LOGFONTW log{};
    log.lfHeight = height; log.lfWidth = width; log.lfEscapement = escapement; log.lfOrientation = orientation;
    log.lfWeight = weight; log.lfItalic = static_cast<BYTE>(italic); log.lfUnderline = static_cast<BYTE>(underline);
    log.lfStrikeOut = static_cast<BYTE>(strikeOut); log.lfCharSet = static_cast<BYTE>(charSet);
    log.lfOutPrecision = static_cast<BYTE>(outPrecision); log.lfClipPrecision = static_cast<BYTE>(clipPrecision);
    log.lfQuality = static_cast<BYTE>(quality); log.lfPitchAndFamily = static_cast<BYTE>(pitchAndFamily);
    if (faceName) std::wcsncpy(log.lfFaceName, faceName, LF_FACESIZE - 1);
    return CreateFontIndirectW(&log);
}

// ------------------------------------------------------------------ DrawText
namespace {
bool isBreakableCjk(wchar_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x3000 && c <= 0x303F);
}
std::wstring stripPrefix(std::wstring_view text, bool noPrefix) {
    if (noPrefix) return std::wstring(text);
    std::wstring out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'&') {
            if (i + 1 < text.size() && text[i + 1] == L'&') { out.push_back(L'&'); ++i; }
            continue;
        }
        out.push_back(text[i]);
    }
    return out;
}
std::vector<std::wstring> wrapLines(Font* font, const std::wstring& text, int width, UINT format) {
    std::vector<std::wstring> lines;
    const bool single = (format & DT_SINGLELINE) != 0;
    const bool wrap = (format & DT_WORDBREAK) != 0 && !single;
    std::vector<std::wstring> paragraphs;
    if (single) {
        std::wstring flat;
        for (wchar_t c : text) if (c != L'\r' && c != L'\n') flat.push_back(c);
        paragraphs.push_back(flat);
    } else {
        std::wstring current;
        for (std::size_t i = 0; i < text.size(); ++i) {
            if (text[i] == L'\r') { if (i + 1 < text.size() && text[i + 1] == L'\n') ++i; paragraphs.push_back(current); current.clear(); }
            else if (text[i] == L'\n') { paragraphs.push_back(current); current.clear(); }
            else current.push_back(text[i]);
        }
        paragraphs.push_back(current);
    }
    for (const std::wstring& paragraph : paragraphs) {
        if (!wrap || width <= 0) { lines.push_back(paragraph); continue; }
        std::size_t start = 0;
        while (start < paragraph.size()) {
            std::size_t end = start, lastBreak = std::wstring::npos;
            while (end < paragraph.size()) {
                const SIZE size = measureText(font, std::wstring_view(paragraph).substr(start, end - start + 1));
                if (size.cx > width && end > start) break;
                if (paragraph[end] == L' ') lastBreak = end;
                else if (isBreakableCjk(paragraph[end])) lastBreak = end + 1 <= paragraph.size() ? end : lastBreak;
                ++end;
            }
            if (end >= paragraph.size()) { lines.push_back(paragraph.substr(start)); break; }
            std::size_t cut = end;
            if (lastBreak != std::wstring::npos && lastBreak > start) cut = paragraph[lastBreak] == L' ' ? lastBreak : lastBreak;
            if (cut <= start) cut = std::max(start + 1, end);
            std::wstring line = paragraph.substr(start, cut - start);
            while (!line.empty() && line.back() == L' ') line.pop_back();
            lines.push_back(line);
            start = cut;
            while (start < paragraph.size() && paragraph[start] == L' ') ++start;
        }
        if (paragraph.empty()) { /* keep empty line */ if (lines.empty() || true) {} }
        if (paragraph.empty()) lines.push_back(L"");
    }
    return lines;
}
std::wstring ellipsize(Font* font, const std::wstring& line, int width) {
    if (measureText(font, line).cx <= width) return line;
    std::wstring out = line;
    while (!out.empty() && measureText(font, out + L"...").cx > width) out.pop_back();
    return out + L"...";
}
} // namespace

int DrawTextW(HDC handle, LPCWSTR text, int count, LPRECT rect, UINT format) {
    Dc* dc = dcFrom(handle);
    if (!dc || !text || !rect) return 0;
    const std::wstring_view raw = count < 0 ? std::wstring_view(text) : std::wstring_view(text, static_cast<std::size_t>(count));
    Font* font = currentFont(*dc);
    const std::wstring clean = stripPrefix(raw, (format & DT_NOPREFIX) != 0);
    const int width = rect->right - rect->left;
    std::vector<std::wstring> lines = wrapLines(font, clean, width, format);
    const int lineHeight = std::max<int>(1, measureText(font, L"Ag").cy);
    if (format & (DT_END_ELLIPSIS | DT_WORD_ELLIPSIS | DT_PATH_ELLIPSIS))
        for (auto& line : lines) line = ellipsize(font, line, width);
    const int totalHeight = lineHeight * static_cast<int>(lines.size());
    if (format & DT_CALCRECT) {
        int widest = 0;
        for (const auto& line : lines) widest = std::max<int>(widest, measureText(font, line).cx);
        if (!(format & DT_WORDBREAK) || (format & DT_SINGLELINE)) rect->right = rect->left + widest;
        else rect->right = rect->left + std::max(widest, 0) + 0;
        rect->bottom = rect->top + totalHeight;
        return totalHeight;
    }
    int y = rect->top;
    if (format & DT_SINGLELINE) {
        if (format & DT_VCENTER) y = rect->top + ((rect->bottom - rect->top) - lineHeight) / 2;
        else if (format & DT_BOTTOM) y = rect->bottom - lineHeight;
    }
    const UINT savedAlign = dc->state.textAlign;
    dc->state.textAlign = TA_LEFT | TA_TOP;
    const bool clip = !(format & DT_NOCLIP);
    for (const auto& line : lines) {
        const int lineWidth = measureText(font, line).cx;
        int x = rect->left;
        if (format & DT_CENTER) x = rect->left + (width - lineWidth) / 2;
        else if (format & DT_RIGHT) x = rect->right - lineWidth;
        drawTextRun(*dc, x, y, line, clip ? rect : nullptr, clip ? ETO_CLIPPED : 0, nullptr);
        y += lineHeight;
    }
    dc->state.textAlign = savedAlign;
    return totalHeight > 0 ? totalHeight : lineHeight;
}
int DrawTextA(HDC dc, LPCSTR text, int count, LPRECT rect, UINT format) {
    const std::wstring wide = fromAnsi(text, count);
    return DrawTextW(dc, wide.c_str(), static_cast<int>(wide.size()), rect, format);
}
