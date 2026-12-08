// ConcordRTS Win32 compatibility layer: the standard controls the game's
// menus use (BUTTON, STATIC, EDIT, LISTBOX), drawn with our own GDI.
#include "internal.h"
#include <algorithm>
#include <cwctype>
#include <wchar.h>

namespace w32 {
void registerBuiltinClass(const wchar_t* name, WNDPROC proc, UINT style);

namespace {
constexpr UINT_PTR kCaretTimer = 0xCA7E;

HFONT controlFont(Window* w) {
    return w->font ? w->font : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
}
HWND parentOf(Window* w) { return w->isChild() ? handleOf(w->parent) : nullptr; }
void notifyParent(Window* w, WORD code) {
    if (HWND parent = parentOf(w))
        SendMessageW(parent, WM_COMMAND, MAKEWPARAM(static_cast<WORD>(w->id), code), reinterpret_cast<LPARAM>(handleOf(w)));
}
// Asks the parent for colours; returns the background brush.
HBRUSH controlColor(Window* w, UINT message, HDC dc, int defaultSysColor) {
    SetTextColor(dc, GetSysColor(IsWindowEnabled(handleOf(w)) ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT));
    SetBkColor(dc, GetSysColor(defaultSysColor));
    HBRUSH brush = nullptr;
    if (HWND parent = parentOf(w)) brush = reinterpret_cast<HBRUSH>(SendMessageW(parent, message, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(handleOf(w))));
    if (!brush) brush = GetSysColorBrush(defaultSysColor);
    return brush;
}
void frame3d(HDC dc, RECT r, COLORREF topLeft, COLORREF bottomRight) {
    HPEN light = CreatePen(PS_SOLID, 1, topLeft), dark = CreatePen(PS_SOLID, 1, bottomRight);
    HGDIOBJ old = SelectObject(dc, light);
    MoveToEx(dc, r.left, r.bottom - 1, nullptr); LineTo(dc, r.left, r.top); LineTo(dc, r.right - 1, r.top);
    SelectObject(dc, dark);
    MoveToEx(dc, r.right - 1, r.top, nullptr); LineTo(dc, r.right - 1, r.bottom - 1); LineTo(dc, r.left - 1, r.bottom - 1);
    SelectObject(dc, old);
    DeleteObject(light); DeleteObject(dark);
}
int textWidth(HDC dc, std::wstring_view text) {
    SIZE size{};
    GetTextExtentPoint32W(dc, text.data(), static_cast<int>(text.size()), &size);
    return size.cx;
}
int lineHeight(HDC dc) {
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    return std::max<int>(1, tm.tmHeight);
}

// ====================================================================== BUTTON
struct ButtonState final : ControlState {
    int check = BST_UNCHECKED;
    bool pushed = false, tracking = false, focused = false;
};
ButtonState& buttonState(Window* w) {
    if (!w->control) w->control = std::make_unique<ButtonState>();
    return static_cast<ButtonState&>(*w->control);
}
UINT buttonType(Window* w) { return w->style & BS_TYPEMASK; }
bool isCheckBox(UINT type) { return type == BS_CHECKBOX || type == BS_AUTOCHECKBOX || type == BS_3STATE || type == BS_AUTO3STATE; }
bool isRadio(UINT type) { return type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON; }

void paintButton(Window* w, HDC dc) {
    ButtonState& st = buttonState(w);
    const HWND hwnd = handleOf(w);
    RECT r{0, 0, w->clientWidth(), w->clientHeight()};
    const UINT type = buttonType(w);
    const bool enabled = IsWindowEnabled(hwnd) != FALSE;
    if (type == BS_OWNERDRAW) {
        DRAWITEMSTRUCT item{};
        item.CtlType = ODT_BUTTON;
        item.CtlID = static_cast<UINT>(w->id);
        item.itemAction = ODA_DRAWENTIRE;
        item.itemState = (st.pushed ? ODS_SELECTED : 0) | (st.focused ? ODS_FOCUS : 0) | (enabled ? 0 : ODS_DISABLED);
        item.hwndItem = hwnd;
        item.hDC = dc;
        item.rcItem = r;
        if (HWND parent = parentOf(w)) SendMessageW(parent, WM_DRAWITEM, item.CtlID, reinterpret_cast<LPARAM>(&item));
        return;
    }
    HGDIOBJ oldFont = SelectObject(dc, controlFont(w));
    if (isCheckBox(type) || isRadio(type)) {
        HBRUSH background = controlColor(w, WM_CTLCOLORSTATIC, dc, COLOR_BTNFACE);
        FillRect(dc, &r, background);
        const int box = std::min<int>(13, r.bottom - r.top);
        RECT boxRect{r.left, r.top + (r.bottom - r.top - box) / 2, r.left + box, r.top + (r.bottom - r.top - box) / 2 + box};
        FillRect(dc, &boxRect, GetSysColorBrush(enabled ? COLOR_WINDOW : COLOR_BTNFACE));
        frame3d(dc, boxRect, RGB(105, 105, 105), RGB(227, 227, 227));
        if (st.check) {
            HPEN pen = CreatePen(PS_SOLID, 2, GetSysColor(enabled ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT));
            HGDIOBJ oldPen = SelectObject(dc, pen);
            MoveToEx(dc, boxRect.left + 3, boxRect.top + box / 2, nullptr);
            LineTo(dc, boxRect.left + box / 2 - 1, boxRect.bottom - 4);
            LineTo(dc, boxRect.right - 3, boxRect.top + 3);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
        }
        RECT textRect{boxRect.right + 4, r.top, r.right, r.bottom};
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, w->text.c_str(), static_cast<int>(w->text.size()), &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (st.focused) { RECT focus = textRect; InflateRect(&focus, 1, 0); DrawFocusRect(dc, &focus); }
    } else {
        HBRUSH background = controlColor(w, WM_CTLCOLORBTN, dc, COLOR_BTNFACE);
        (void)background;
        FillRect(dc, &r, GetSysColorBrush(COLOR_BTNFACE));
        const bool isDefault = type == BS_DEFPUSHBUTTON;
        if (isDefault) { HBRUSH black = CreateSolidBrush(RGB(0, 0, 0)); FrameRect(dc, &r, black); DeleteObject(black); InflateRect(&r, -1, -1); }
        if (st.pushed) frame3d(dc, r, RGB(105, 105, 105), RGB(255, 255, 255));
        else frame3d(dc, r, RGB(255, 255, 255), RGB(105, 105, 105));
        RECT textRect = r;
        if (st.pushed) OffsetRect(&textRect, 1, 1);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
        DrawTextW(dc, w->text.c_str(), static_cast<int>(w->text.size()), &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (st.focused) { RECT focus = r; InflateRect(&focus, -3, -3); DrawFocusRect(dc, &focus); }
    }
    SelectObject(dc, oldFont);
}
void clickButton(Window* w) {
    ButtonState& st = buttonState(w);
    const UINT type = buttonType(w);
    if (type == BS_AUTOCHECKBOX) st.check = st.check ? BST_UNCHECKED : BST_CHECKED;
    else if (type == BS_AUTO3STATE) st.check = (st.check + 1) % 3;
    else if (type == BS_AUTORADIOBUTTON) st.check = BST_CHECKED;
    InvalidateRect(handleOf(w), nullptr, TRUE);
    notifyParent(w, BN_CLICKED);
}
} // namespace

LRESULT CALLBACK buttonProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    ButtonState& st = buttonState(w);
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paintButton(w, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(hwnd);
        SetCapture(hwnd);
        st.tracking = true;
        st.pushed = true;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE:
        if (st.tracking) {
            const POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const bool inside = p.x >= 0 && p.y >= 0 && p.x < w->clientWidth() && p.y < w->clientHeight();
            if (inside != st.pushed) { st.pushed = inside; InvalidateRect(hwnd, nullptr, FALSE); }
        }
        return 0;
    case WM_LBUTTONUP:
        if (st.tracking) {
            const bool click = st.pushed;
            st.tracking = false;
            st.pushed = false;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (click) clickButton(w);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (st.tracking && reinterpret_cast<HWND>(lParam) != hwnd) { st.tracking = false; st.pushed = false; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_SPACE) { st.pushed = true; InvalidateRect(hwnd, nullptr, FALSE); }
        else if (wParam == VK_RETURN) clickButton(w);
        return 0;
    case WM_KEYUP:
        if (wParam == VK_SPACE && st.pushed) { st.pushed = false; InvalidateRect(hwnd, nullptr, FALSE); clickButton(w); }
        return 0;
    case WM_SETFOCUS: st.focused = true; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_KILLFOCUS: st.focused = false; st.pushed = false; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_ENABLE: InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case WM_SETTEXT: DefWindowProcW(hwnd, message, wParam, lParam); InvalidateRect(hwnd, nullptr, TRUE); return TRUE;
    case BM_GETCHECK: return st.check;
    case BM_SETCHECK: st.check = static_cast<int>(wParam); InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case BM_GETSTATE: return st.check | (st.pushed ? BST_PUSHED : 0) | (st.focused ? BST_FOCUS : 0);
    case BM_SETSTATE: st.pushed = wParam != 0; InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case BM_CLICK: if (IsWindowEnabled(hwnd)) clickButton(w); return 0;
    case WM_GETDLGCODE: return buttonType(w) == BS_DEFPUSHBUTTON ? DLGC_DEFPUSHBUTTON : DLGC_BUTTON;
    default: return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

// ====================================================================== STATIC
LRESULT CALLBACK staticProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    switch (message) {
    case WM_NCHITTEST: return (w->style & SS_NOTIFY) ? HTCLIENT : HTTRANSPARENT;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT r{0, 0, w->clientWidth(), w->clientHeight()};
        HGDIOBJ oldFont = SelectObject(dc, controlFont(w));
        HBRUSH background = controlColor(w, WM_CTLCOLORSTATIC, dc, COLOR_BTNFACE);
        FillRect(dc, &r, background);
        const UINT kind = w->style & SS_TYPEMASK;
        UINT format = DT_EXPANDTABS;
        if (kind == SS_CENTER) format |= DT_CENTER | DT_WORDBREAK;
        else if (kind == SS_RIGHT) format |= DT_RIGHT | DT_WORDBREAK;
        else if (kind == SS_LEFTNOWORDWRAP) format |= DT_LEFT | DT_SINGLELINE;
        else format |= DT_LEFT | DT_WORDBREAK;
        if (w->style & SS_CENTERIMAGE) format = (format & ~DT_WORDBREAK) | DT_SINGLELINE | DT_VCENTER;
        if (w->style & SS_NOPREFIX) format |= DT_NOPREFIX;
        if (w->style & SS_ENDELLIPSIS) format |= DT_END_ELLIPSIS;
        if (!IsWindowEnabled(hwnd)) SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        if (kind <= SS_LEFTNOWORDWRAP || kind == SS_SIMPLE) {
            SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, w->text.c_str(), static_cast<int>(w->text.size()), &r, format);
        }
        SelectObject(dc, oldFont);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETTEXT: DefWindowProcW(hwnd, message, wParam, lParam); InvalidateRect(hwnd, nullptr, TRUE); return TRUE;
    case WM_ENABLE: InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case WM_LBUTTONDOWN:
        if (w->style & SS_NOTIFY) notifyParent(w, STN_CLICKED);
        return 0;
    case WM_LBUTTONDBLCLK:
        if (w->style & SS_NOTIFY) notifyParent(w, STN_DBLCLK);
        return 0;
    default: return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

// ====================================================================== EDIT
namespace {
struct EditState final : ControlState {
    std::size_t caret = 0, anchor = 0;
    int scrollX = 0;     // single-line horizontal scroll in pixels
    int scrollLine = 0;  // multi-line first visible line
    std::size_t limit = 30000;
    wchar_t password = 0;
    bool focused = false, caretOn = false, selecting = false;
};
EditState& editState(Window* w) {
    if (!w->control) {
        auto st = std::make_unique<EditState>();
        if (w->style & ES_PASSWORD) st->password = L'*';
        w->control = std::move(st);
    }
    return static_cast<EditState&>(*w->control);
}
bool multiline(Window* w) { return (w->style & ES_MULTILINE) != 0; }
bool readOnly(Window* w) { return (w->style & ES_READONLY) != 0; }
std::size_t selStart(const EditState& st) { return std::min(st.caret, st.anchor); }
std::size_t selEnd(const EditState& st) { return std::max(st.caret, st.anchor); }
std::wstring displayText(Window* w, const EditState& st) {
    return st.password && !multiline(w) ? std::wstring(w->text.size(), st.password) : w->text;
}
struct Line { std::size_t start, end; }; // [start,end) without the newline
std::vector<Line> splitLines(const std::wstring& text) {
    std::vector<Line> lines;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n') {
            std::size_t end = i;
            if (end > start && text[end - 1] == L'\r') --end;
            lines.push_back({start, end});
            start = i + 1;
        }
    }
    lines.push_back({start, text.size()});
    return lines;
}
std::size_t lineOf(const std::vector<Line>& lines, std::size_t pos) {
    for (std::size_t i = 0; i < lines.size(); ++i) if (pos <= lines[i].end || i + 1 == lines.size()) return i;
    return lines.size() - 1;
}
constexpr int kEditMargin = 2;

// Uses a memory DC with the control font for measuring.
struct Measure {
    HDC dc;
    HGDIOBJ old;
    explicit Measure(Window* w) : dc(CreateCompatibleDC(nullptr)), old(SelectObject(dc, controlFont(w))) {}
    ~Measure() { SelectObject(dc, old); DeleteDC(dc); }
};
std::size_t hitColumn(HDC dc, const std::wstring& text, std::size_t start, std::size_t end, int x) {
    if (x <= 0) return start;
    int previous = 0;
    for (std::size_t i = start; i < end; ++i) {
        const int width = textWidth(dc, std::wstring_view(text).substr(start, i + 1 - start));
        if (x < (previous + width) / 2 + (width - previous) / 2 - (width - previous) / 2 && false) return i;
        if (x < previous + (width - previous) / 2) return i;
        previous = width;
    }
    return end;
}
void ensureCaretVisible(Window* w) {
    EditState& st = editState(w);
    Measure m(w);
    const std::wstring shown = displayText(w, st);
    const int visibleWidth = std::max(1, w->clientWidth() - 2 * kEditMargin);
    if (multiline(w)) {
        const auto lines = splitLines(shown);
        const int lh = lineHeight(m.dc);
        const int visibleLines = std::max(1, (w->clientHeight() - 2 * kEditMargin) / lh);
        const int caretLine = static_cast<int>(lineOf(lines, st.caret));
        if (caretLine < st.scrollLine) st.scrollLine = caretLine;
        if (caretLine >= st.scrollLine + visibleLines) st.scrollLine = caretLine - visibleLines + 1;
        const Line& line = lines[static_cast<std::size_t>(caretLine)];
        const int caretX = textWidth(m.dc, std::wstring_view(shown).substr(line.start, st.caret - line.start));
        if (caretX - st.scrollX > visibleWidth) st.scrollX = caretX - visibleWidth + visibleWidth / 4;
        if (caretX < st.scrollX) st.scrollX = std::max(0, caretX - visibleWidth / 4);
        return;
    }
    const int caretX = textWidth(m.dc, std::wstring_view(shown).substr(0, st.caret));
    if (caretX - st.scrollX > visibleWidth) st.scrollX = caretX - visibleWidth + visibleWidth / 4;
    if (caretX < st.scrollX) st.scrollX = std::max(0, caretX - visibleWidth / 4);
    const int total = textWidth(m.dc, shown);
    if (total - st.scrollX < visibleWidth) st.scrollX = std::max(0, total - visibleWidth);
}
std::size_t positionFromPoint(Window* w, POINT p) {
    EditState& st = editState(w);
    Measure m(w);
    const std::wstring shown = displayText(w, st);
    const int x = p.x - kEditMargin + st.scrollX;
    if (multiline(w)) {
        const auto lines = splitLines(shown);
        const int lh = lineHeight(m.dc);
        int index = st.scrollLine + (p.y - kEditMargin) / lh;
        index = std::clamp(index, 0, static_cast<int>(lines.size()) - 1);
        const Line& line = lines[static_cast<std::size_t>(index)];
        return hitColumn(m.dc, shown, line.start, line.end, x);
    }
    return hitColumn(m.dc, shown, 0, shown.size(), x);
}
void editChanged(Window* w) {
    ensureCaretVisible(w);
    InvalidateRect(handleOf(w), nullptr, TRUE);
    notifyParent(w, EN_UPDATE);
    notifyParent(w, EN_CHANGE);
}
void replaceSelection(Window* w, std::wstring_view insert, bool notify) {
    EditState& st = editState(w);
    std::wstring filtered;
    for (wchar_t c : insert) {
        if ((w->style & ES_NUMBER) && !(c >= L'0' && c <= L'9')) { MessageBeep(0); continue; }
        if (!multiline(w) && (c == L'\r' || c == L'\n')) continue;
        if (w->style & ES_UPPERCASE) c = static_cast<wchar_t>(std::towupper(c));
        if (w->style & ES_LOWERCASE) c = static_cast<wchar_t>(std::towlower(c));
        filtered += c;
    }
    const std::size_t a = selStart(st), b = selEnd(st);
    const std::size_t room = st.limit > w->text.size() - (b - a) ? st.limit - (w->text.size() - (b - a)) : 0;
    if (filtered.size() > room) filtered.resize(room);
    if (filtered.empty() && a == b) return;
    w->text.replace(a, b - a, filtered);
    st.caret = st.anchor = a + filtered.size();
    if (notify) editChanged(w);
    else { ensureCaretVisible(w); InvalidateRect(handleOf(w), nullptr, TRUE); }
}
void moveCaret(Window* w, std::size_t pos, bool extend) {
    EditState& st = editState(w);
    st.caret = std::min(pos, w->text.size());
    if (!extend) st.anchor = st.caret;
    st.caretOn = true;
    ensureCaretVisible(w);
    InvalidateRect(handleOf(w), nullptr, FALSE);
}
bool isWordChar(wchar_t c) { return std::iswalnum(c) || c == L'_' || c > 0x2E80; }

void paintEdit(Window* w, HDC dc) {
    EditState& st = editState(w);
    const HWND hwnd = handleOf(w);
    RECT r{0, 0, w->clientWidth(), w->clientHeight()};
    HGDIOBJ oldFont = SelectObject(dc, controlFont(w));
    const bool enabled = IsWindowEnabled(hwnd) != FALSE;
    const bool staticLook = readOnly(w) || !enabled;
    HBRUSH background = controlColor(w, staticLook ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT, dc, staticLook ? COLOR_BTNFACE : COLOR_WINDOW);
    const COLORREF textColor = GetTextColor(dc);
    FillRect(dc, &r, background);
    if (w->style & WS_BORDER) { HBRUSH border = CreateSolidBrush(RGB(122, 122, 122)); FrameRect(dc, &r, border); DeleteObject(border); }
    const std::wstring shown = displayText(w, st);
    const int lh = lineHeight(dc);
    const auto lines = multiline(w) ? splitLines(shown) : std::vector<Line>{{0, shown.size()}};
    const int visibleLines = multiline(w) ? std::max(1, (r.bottom - 2 * kEditMargin) / lh + 1) : 1;
    const int firstLine = multiline(w) ? st.scrollLine : 0;
    RECT clip{kEditMargin - 1, 1, r.right - kEditMargin + 1, r.bottom - 1};
    const std::size_t a = selStart(st), b = selEnd(st);
    SetBkMode(dc, TRANSPARENT);
    for (int i = 0; i < visibleLines && firstLine + i < static_cast<int>(lines.size()); ++i) {
        const Line& line = lines[static_cast<std::size_t>(firstLine + i)];
        const int y = multiline(w) ? kEditMargin + i * lh : (r.bottom - lh) / 2;
        const int x0 = kEditMargin - st.scrollX;
        const std::wstring_view text = std::wstring_view(shown).substr(line.start, line.end - line.start);
        SetTextColor(dc, textColor);
        ExtTextOutW(dc, x0, y, ETO_CLIPPED, &clip, text.data(), static_cast<UINT>(text.size()), nullptr);
        // Selection highlight, only while focused (no ES_NOHIDESEL support needed).
        if (st.focused && a != b) {
            const std::size_t s = std::clamp(a, line.start, line.end), e = std::clamp(b, line.start, line.end);
            if (s < e) {
                const int sx = x0 + textWidth(dc, std::wstring_view(shown).substr(line.start, s - line.start));
                const int ex = x0 + textWidth(dc, std::wstring_view(shown).substr(line.start, e - line.start));
                RECT sel{std::max<int>(sx, clip.left), y, std::min<int>(ex, clip.right), y + lh};
                if (sel.right > sel.left) {
                    FillRect(dc, &sel, GetSysColorBrush(COLOR_HIGHLIGHT));
                    SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
                    const std::wstring_view part = std::wstring_view(shown).substr(s, e - s);
                    ExtTextOutW(dc, sx, y, ETO_CLIPPED, &sel, part.data(), static_cast<UINT>(part.size()), nullptr);
                }
            }
        }
        if (st.focused && st.caretOn && !readOnly(w) && st.caret >= line.start && st.caret <= line.end) {
            const int cx = x0 + textWidth(dc, std::wstring_view(shown).substr(line.start, st.caret - line.start));
            if (cx >= clip.left && cx < clip.right) {
                RECT caret{cx, y, cx + 1, y + lh};
                HBRUSH brush = CreateSolidBrush(textColor);
                FillRect(dc, &caret, brush);
                DeleteObject(brush);
            }
        }
    }
    SelectObject(dc, oldFont);
}
void copySelection(Window* w) {
    EditState& st = editState(w);
    if (st.password || selStart(st) == selEnd(st)) return;
    SDL_SetClipboardText(toUtf8(w->text.substr(selStart(st), selEnd(st) - selStart(st))).c_str());
}
void pasteClipboard(Window* w) {
    if (readOnly(w)) return;
    char* text = SDL_GetClipboardText();
    if (!text) return;
    std::wstring wide = fromUtf8(text);
    SDL_free(text);
    if (!multiline(w)) {
        const std::size_t cut = wide.find_first_of(L"\r\n");
        if (cut != std::wstring::npos) wide.resize(cut);
    }
    replaceSelection(w, wide, true);
}
} // namespace

LRESULT CALLBACK editProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    EditState& st = editState(w);
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    switch (message) {
    case WM_CREATE:
        st.caret = st.anchor = w->text.size();
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paintEdit(w, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) { SetCursor(LoadCursorW(nullptr, IDC_IBEAM)); return TRUE; }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    case WM_SETFOCUS:
        st.focused = true;
        st.caretOn = true;
        SetTimer(hwnd, kCaretTimer, 530, nullptr);
        if (w->style & ES_READONLY) {} // no caret
        InvalidateRect(hwnd, nullptr, FALSE);
        notifyParent(w, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        st.focused = false;
        st.caretOn = false;
        st.selecting = false;
        KillTimer(hwnd, kCaretTimer);
        InvalidateRect(hwnd, nullptr, FALSE);
        notifyParent(w, EN_KILLFOCUS);
        return 0;
    case WM_TIMER:
        if (wParam == kCaretTimer) { st.caretOn = !st.caretOn; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        const std::size_t pos = positionFromPoint(w, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        moveCaret(w, pos, shift);
        st.selecting = true;
        SetCapture(hwnd);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        std::size_t a = st.caret, b = st.caret;
        while (a > 0 && isWordChar(w->text[a - 1])) --a;
        while (b < w->text.size() && isWordChar(w->text[b])) ++b;
        st.anchor = a; st.caret = b;
        ensureCaretVisible(w);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (st.selecting) moveCaret(w, positionFromPoint(w, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}), true);
        return 0;
    case WM_LBUTTONUP:
        if (st.selecting) { st.selecting = false; ReleaseCapture(); }
        return 0;
    case WM_CAPTURECHANGED: st.selecting = false; return 0;
    case WM_KEYDOWN: {
        const auto lines = splitLines(w->text);
        switch (wParam) {
        case VK_LEFT:
            if (!shift && st.caret != st.anchor) moveCaret(w, selStart(st), false);
            else if (ctrl) { std::size_t p = st.caret; while (p > 0 && !isWordChar(w->text[p - 1])) --p; while (p > 0 && isWordChar(w->text[p - 1])) --p; moveCaret(w, p, shift); }
            else moveCaret(w, st.caret > 0 ? st.caret - 1 - (st.caret >= 2 && w->text[st.caret - 1] == L'\n' && w->text[st.caret - 2] == L'\r') : 0, shift);
            return 0;
        case VK_RIGHT:
            if (!shift && st.caret != st.anchor) moveCaret(w, selEnd(st), false);
            else if (ctrl) { std::size_t p = st.caret; while (p < w->text.size() && isWordChar(w->text[p])) ++p; while (p < w->text.size() && !isWordChar(w->text[p])) ++p; moveCaret(w, p, shift); }
            else moveCaret(w, std::min(w->text.size(), st.caret + 1 + (st.caret + 1 < w->text.size() && w->text[st.caret] == L'\r' && w->text[st.caret + 1] == L'\n')), shift);
            return 0;
        case VK_HOME:
            moveCaret(w, ctrl || !multiline(w) ? 0 : lines[lineOf(lines, st.caret)].start, shift);
            return 0;
        case VK_END:
            moveCaret(w, ctrl || !multiline(w) ? w->text.size() : lines[lineOf(lines, st.caret)].end, shift);
            return 0;
        case VK_UP: case VK_DOWN:
            if (multiline(w)) {
                const std::size_t index = lineOf(lines, st.caret);
                const std::size_t column = st.caret - lines[index].start;
                if (wParam == VK_UP && index > 0) moveCaret(w, std::min(lines[index - 1].start + column, lines[index - 1].end), shift);
                if (wParam == VK_DOWN && index + 1 < lines.size()) moveCaret(w, std::min(lines[index + 1].start + column, lines[index + 1].end), shift);
            }
            return 0;
        case VK_DELETE:
            if (readOnly(w)) return 0;
            if (st.caret == st.anchor) {
                if (st.caret >= w->text.size()) return 0;
                st.anchor = st.caret + ((w->text[st.caret] == L'\r' && st.caret + 1 < w->text.size() && w->text[st.caret + 1] == L'\n') ? 2 : 1);
            }
            if (shift) copySelection(w);
            replaceSelection(w, L"", true);
            return 0;
        case VK_INSERT:
            if (ctrl) copySelection(w);
            else if (shift) pasteClipboard(w);
            return 0;
        default:
            return 0;
        }
    }
    case WM_CHAR: {
        const wchar_t c = static_cast<wchar_t>(wParam);
        switch (c) {
        case 1: st.anchor = 0; st.caret = w->text.size(); ensureCaretVisible(w); InvalidateRect(hwnd, nullptr, FALSE); return 0; // Ctrl+A
        case 3: copySelection(w); return 0; // Ctrl+C
        case 22: pasteClipboard(w); return 0; // Ctrl+V
        case 24: if (!readOnly(w)) { copySelection(w); replaceSelection(w, L"", true); } return 0; // Ctrl+X
        case 26: return 0; // Ctrl+Z (no undo buffer)
        case 8: // Backspace
            if (readOnly(w)) return 0;
            if (st.caret == st.anchor) {
                if (st.caret == 0) return 0;
                st.anchor = st.caret - ((st.caret >= 2 && w->text[st.caret - 1] == L'\n' && w->text[st.caret - 2] == L'\r') ? 2 : 1);
            }
            replaceSelection(w, L"", true);
            return 0;
        case 13:
            if (multiline(w) && !readOnly(w) && (w->style & ES_WANTRETURN)) replaceSelection(w, L"\r\n", true);
            return 0;
        case 9: case 27: return 0;
        default:
            if (c < 32 || readOnly(w)) return 0;
            replaceSelection(w, std::wstring_view(&c, 1), true);
            return 0;
        }
    }
    case WM_SETTEXT: {
        w->text = lParam ? reinterpret_cast<LPCWSTR>(lParam) : L"";
        if (w->text.size() > st.limit) w->text.resize(st.limit);
        st.caret = st.anchor = 0;
        st.scrollX = 0; st.scrollLine = 0;
        InvalidateRect(hwnd, nullptr, TRUE);
        notifyParent(w, EN_CHANGE);
        return TRUE;
    }
    case WM_GETDLGCODE: return DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS | (multiline(w) ? DLGC_WANTALLKEYS : 0);
    case WM_ENABLE: InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case WM_SIZE: ensureCaretVisible(w); return 0;
    case EM_SETLIMITTEXT: st.limit = wParam ? static_cast<std::size_t>(wParam) : 0x7FFFFFFE; return 0;
    case EM_GETLIMITTEXT: return static_cast<LRESULT>(st.limit);
    case EM_GETSEL: {
        if (wParam) *reinterpret_cast<DWORD*>(wParam) = static_cast<DWORD>(selStart(st));
        if (lParam) *reinterpret_cast<DWORD*>(lParam) = static_cast<DWORD>(selEnd(st));
        return MAKELRESULT(static_cast<WORD>(selStart(st)), static_cast<WORD>(selEnd(st)));
    }
    case EM_SETSEL: {
        const auto start = static_cast<long long>(static_cast<int>(wParam));
        const auto end = static_cast<long long>(static_cast<int>(lParam));
        const std::size_t size = w->text.size();
        if (start < 0) { st.anchor = st.caret = selEnd(st); }
        else {
            st.anchor = std::min<std::size_t>(static_cast<std::size_t>(start), size);
            st.caret = end < 0 ? size : std::min<std::size_t>(static_cast<std::size_t>(end), size);
        }
        ensureCaretVisible(w);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case EM_REPLACESEL:
        replaceSelection(w, lParam ? std::wstring_view(reinterpret_cast<LPCWSTR>(lParam)) : std::wstring_view(), false);
        return 0;
    case EM_SETREADONLY:
        if (wParam) w->style |= ES_READONLY; else w->style &= ~static_cast<DWORD>(ES_READONLY);
        InvalidateRect(hwnd, nullptr, TRUE);
        return TRUE;
    case EM_SETPASSWORDCHAR: st.password = static_cast<wchar_t>(wParam); InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case EM_GETPASSWORDCHAR: return st.password;
    case EM_GETLINECOUNT: return static_cast<LRESULT>(splitLines(w->text).size());
    case EM_LINESCROLL:
        if (multiline(w)) { st.scrollLine = std::max(0, st.scrollLine + static_cast<int>(lParam)); InvalidateRect(hwnd, nullptr, TRUE); }
        return TRUE;
    case EM_SCROLLCARET: ensureCaretVisible(w); InvalidateRect(hwnd, nullptr, FALSE); return TRUE;
    case WM_MOUSEWHEEL:
        if (multiline(w)) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const auto count = static_cast<int>(splitLines(w->text).size());
            st.scrollLine = std::clamp(st.scrollLine - delta / WHEEL_DELTA * 3, 0, std::max(0, count - 1));
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    default: return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

// ====================================================================== LISTBOX
namespace {
struct ListItem { std::wstring text; LPARAM data = 0; };
struct ListState final : ControlState {
    std::vector<ListItem> items;
    int selected = -1;
    int top = 0;
    int itemHeight = 0;
    bool focused = false, tracking = false, scrollDrag = false;
    int scrollDragOffset = 0;
};
ListState& listState(Window* w) {
    if (!w->control) w->control = std::make_unique<ListState>();
    return static_cast<ListState&>(*w->control);
}
constexpr int kScrollWidth = 15;
int itemHeight(Window* w) {
    ListState& st = listState(w);
    if (st.itemHeight > 0) return st.itemHeight;
    Measure m(w);
    return lineHeight(m.dc);
}
int visibleCount(Window* w) { return std::max(1, w->clientHeight() / std::max(1, itemHeight(w))); }
bool hasScroll(Window* w) {
    return (w->style & WS_VSCROLL) && static_cast<int>(listState(w).items.size()) > visibleCount(w);
}
int maxTop(Window* w) { return std::max(0, static_cast<int>(listState(w).items.size()) - visibleCount(w)); }
void setTop(Window* w, int top) {
    ListState& st = listState(w);
    const int clamped = std::clamp(top, 0, maxTop(w));
    if (clamped != st.top) { st.top = clamped; InvalidateRect(handleOf(w), nullptr, TRUE); }
}
void ensureVisible(Window* w, int index) {
    ListState& st = listState(w);
    if (index < 0) return;
    if (index < st.top) setTop(w, index);
    else if (index >= st.top + visibleCount(w)) setTop(w, index - visibleCount(w) + 1);
}
RECT thumbRect(Window* w) {
    ListState& st = listState(w);
    const int height = w->clientHeight();
    const int total = static_cast<int>(st.items.size());
    const int visible = visibleCount(w);
    const int thumb = std::max(16, height * visible / std::max(1, total));
    const int range = std::max(1, maxTop(w));
    const int y = (height - thumb) * st.top / range;
    return {w->clientWidth() - kScrollWidth, y, w->clientWidth(), y + thumb};
}
void select(Window* w, int index, bool notify) {
    ListState& st = listState(w);
    if (index >= static_cast<int>(st.items.size())) index = static_cast<int>(st.items.size()) - 1;
    if (index == st.selected) return;
    st.selected = index;
    ensureVisible(w, index);
    InvalidateRect(handleOf(w), nullptr, TRUE);
    if (notify && (w->style & LBS_NOTIFY)) notifyParent(w, LBN_SELCHANGE);
}
int indexFromPoint(Window* w, POINT p) {
    ListState& st = listState(w);
    const int index = st.top + p.y / std::max(1, itemHeight(w));
    return (index >= 0 && index < static_cast<int>(st.items.size()) && p.y >= 0) ? index : -1;
}
void paintList(Window* w, HDC dc) {
    ListState& st = listState(w);
    RECT r{0, 0, w->clientWidth(), w->clientHeight()};
    HGDIOBJ oldFont = SelectObject(dc, controlFont(w));
    HBRUSH background = controlColor(w, WM_CTLCOLORLISTBOX, dc, COLOR_WINDOW);
    const COLORREF textColor = GetTextColor(dc);
    FillRect(dc, &r, background);
    const bool scroll = hasScroll(w);
    const int width = r.right - (scroll ? kScrollWidth : 0);
    const int ih = itemHeight(w);
    SetBkMode(dc, TRANSPARENT);
    const bool enabled = IsWindowEnabled(handleOf(w)) != FALSE;
    for (int i = st.top, y = 0; i < static_cast<int>(st.items.size()) && y < r.bottom; ++i, y += ih) {
        RECT row{0, y, width, y + ih};
        const bool selected = i == st.selected;
        if (selected) {
            FillRect(dc, &row, GetSysColorBrush(COLOR_HIGHLIGHT));
            SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
        } else {
            SetTextColor(dc, enabled ? textColor : GetSysColor(COLOR_GRAYTEXT));
        }
        RECT text = row;
        text.left += 2;
        DrawTextW(dc, st.items[static_cast<std::size_t>(i)].text.c_str(), -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (selected && st.focused) DrawFocusRect(dc, &row);
    }
    if (scroll) {
        RECT track{r.right - kScrollWidth, 0, r.right, r.bottom};
        HBRUSH trackBrush = CreateSolidBrush(RGB(232, 232, 232));
        FillRect(dc, &track, trackBrush);
        DeleteObject(trackBrush);
        RECT thumb = thumbRect(w);
        InflateRect(&thumb, -3, -1);
        HBRUSH thumbBrush = CreateSolidBrush(RGB(160, 160, 160));
        FillRect(dc, &thumb, thumbBrush);
        DeleteObject(thumbBrush);
    }
    if (w->style & WS_BORDER) { HBRUSH border = CreateSolidBrush(RGB(122, 122, 122)); FrameRect(dc, &r, border); DeleteObject(border); }
    SelectObject(dc, oldFont);
}
} // namespace

LRESULT CALLBACK listBoxProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Window* w = windowFrom(hwnd);
    if (!w) return 0;
    ListState& st = listState(w);
    const int count = static_cast<int>(st.items.size());
    const auto validIndex = [&](WPARAM index) { return static_cast<int>(index) >= 0 && static_cast<int>(index) < count; };
    switch (message) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        paintList(w, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETFOCUS: st.focused = true; InvalidateRect(hwnd, nullptr, FALSE); if (w->style & LBS_NOTIFY) notifyParent(w, LBN_SETFOCUS); return 0;
    case WM_KILLFOCUS: st.focused = false; InvalidateRect(hwnd, nullptr, FALSE); if (w->style & LBS_NOTIFY) notifyParent(w, LBN_KILLFOCUS); return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        SetFocus(hwnd);
        const POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (hasScroll(w) && p.x >= w->clientWidth() - kScrollWidth) {
            const RECT thumb = thumbRect(w);
            if (p.y < thumb.top) setTop(w, st.top - visibleCount(w));
            else if (p.y >= thumb.bottom) setTop(w, st.top + visibleCount(w));
            else { st.scrollDrag = true; st.scrollDragOffset = p.y - thumb.top; SetCapture(hwnd); }
            return 0;
        }
        const int index = indexFromPoint(w, p);
        if (index >= 0) {
            select(w, index, true);
            if (message == WM_LBUTTONDBLCLK && (w->style & LBS_NOTIFY)) notifyParent(w, LBN_DBLCLK);
            else { st.tracking = true; SetCapture(hwnd); }
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        const POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        if (st.scrollDrag) {
            const RECT thumb = thumbRect(w);
            const int travel = std::max(1, w->clientHeight() - static_cast<int>(thumb.bottom - thumb.top));
            setTop(w, (p.y - st.scrollDragOffset) * maxTop(w) / travel + (maxTop(w) > 0 ? 0 : 0));
        } else if (st.tracking) {
            const int ih = std::max(1, itemHeight(w));
            int index = st.top + (p.y < 0 ? -1 : p.y / ih);
            index = std::clamp(index, 0, count - 1);
            select(w, index, true);
        }
        return 0;
    }
    case WM_LBUTTONUP:
        if (st.tracking || st.scrollDrag) { st.tracking = false; st.scrollDrag = false; ReleaseCapture(); }
        return 0;
    case WM_CAPTURECHANGED: st.tracking = false; st.scrollDrag = false; return 0;
    case WM_MOUSEWHEEL: setTop(w, st.top - GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * 3); return 0;
    case WM_KEYDOWN: {
        int index = st.selected;
        switch (wParam) {
        case VK_UP: index = std::max(0, index - 1); break;
        case VK_DOWN: index = std::min(count - 1, index + 1); break;
        case VK_PRIOR: index = std::max(0, index - visibleCount(w)); break;
        case VK_NEXT: index = std::min(count - 1, index + visibleCount(w)); break;
        case VK_HOME: index = 0; break;
        case VK_END: index = count - 1; break;
        default: return 0;
        }
        if (count > 0) select(w, index, true);
        return 0;
    }
    case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_ENABLE: case WM_SIZE: InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case LB_ADDSTRING:
    case LB_INSERTSTRING: {
        ListItem item{lParam ? reinterpret_cast<LPCWSTR>(lParam) : L"", 0};
        int index = message == LB_ADDSTRING ? count : static_cast<int>(wParam);
        if (index < 0 || index > count) index = count;
        if (message == LB_ADDSTRING && (w->style & LBS_SORT)) {
            index = 0;
            while (index < count && wcscasecmp(st.items[static_cast<std::size_t>(index)].text.c_str(), item.text.c_str()) <= 0) ++index;
        }
        st.items.insert(st.items.begin() + index, std::move(item));
        if (st.selected >= index) ++st.selected;
        InvalidateRect(hwnd, nullptr, TRUE);
        return index;
    }
    case LB_DELETESTRING:
        if (!validIndex(wParam)) return LB_ERR;
        st.items.erase(st.items.begin() + static_cast<std::ptrdiff_t>(wParam));
        if (st.selected == static_cast<int>(wParam)) st.selected = -1;
        else if (st.selected > static_cast<int>(wParam)) --st.selected;
        setTop(w, st.top);
        InvalidateRect(hwnd, nullptr, TRUE);
        return static_cast<LRESULT>(st.items.size());
    case LB_RESETCONTENT:
        st.items.clear(); st.selected = -1; st.top = 0;
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case LB_GETCOUNT: return count;
    case LB_GETCURSEL: return st.selected;
    case LB_SETCURSEL:
        if (static_cast<int>(wParam) < -1 || static_cast<int>(wParam) >= count) { select(w, -1, false); return LB_ERR; }
        select(w, static_cast<int>(wParam), false);
        return st.selected;
    case LB_GETTEXTLEN: return validIndex(wParam) ? static_cast<LRESULT>(st.items[wParam].text.size()) : LB_ERR;
    case LB_GETTEXT: {
        if (!validIndex(wParam) || !lParam) return LB_ERR;
        const std::wstring& text = st.items[wParam].text;
        std::wmemcpy(reinterpret_cast<LPWSTR>(lParam), text.c_str(), text.size() + 1);
        return static_cast<LRESULT>(text.size());
    }
    case LB_SETITEMDATA: if (!validIndex(wParam)) return LB_ERR; st.items[wParam].data = lParam; return TRUE;
    case LB_GETITEMDATA: return validIndex(wParam) ? st.items[wParam].data : LB_ERR;
    case LB_SETTOPINDEX: setTop(w, static_cast<int>(wParam)); return 0;
    case LB_GETTOPINDEX: return st.top;
    case LB_GETITEMHEIGHT: return itemHeight(w);
    case LB_SETITEMHEIGHT: st.itemHeight = static_cast<int>(LOWORD(lParam)); InvalidateRect(hwnd, nullptr, TRUE); return 0;
    case LB_FINDSTRINGEXACT: case LB_FINDSTRING: {
        if (!lParam) return LB_ERR;
        const std::wstring needle = reinterpret_cast<LPCWSTR>(lParam);
        const int start = static_cast<int>(wParam) < 0 ? 0 : static_cast<int>(wParam) + 1;
        for (int k = 0; k < count; ++k) {
            const int i = (start + k) % std::max(1, count);
            const std::wstring& text = st.items[static_cast<std::size_t>(i)].text;
            const bool match = message == LB_FINDSTRINGEXACT ? wcscasecmp(text.c_str(), needle.c_str()) == 0
                                                             : wcsncasecmp(text.c_str(), needle.c_str(), needle.size()) == 0;
            if (match) return i;
        }
        return LB_ERR;
    }
    case LB_GETITEMRECT: {
        if (!validIndex(wParam) || !lParam) return LB_ERR;
        const int ih = itemHeight(w);
        *reinterpret_cast<RECT*>(lParam) = {0, (static_cast<int>(wParam) - st.top) * ih, w->clientWidth(), (static_cast<int>(wParam) - st.top + 1) * ih};
        return 0;
    }
    default: return DefWindowProcW(hwnd, message, wParam, lParam);
    }
}

void registerBuiltinControlClasses() {
    registerBuiltinClass(L"BUTTON", buttonProc, CS_DBLCLKS | CS_PARENTDC);
    registerBuiltinClass(L"STATIC", staticProc, CS_DBLCLKS | CS_PARENTDC);
    registerBuiltinClass(L"EDIT", editProc, CS_DBLCLKS | CS_PARENTDC);
    registerBuiltinClass(L"LISTBOX", listBoxProc, CS_DBLCLKS | CS_PARENTDC);
}

} // namespace w32
