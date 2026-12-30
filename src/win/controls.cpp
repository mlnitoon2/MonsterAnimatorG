#include "editor_internal.hpp"

namespace magwin {
std::wstring wide(const std::string& str) {
    if (str.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.data(),
                                      static_cast<int>(str.size()), nullptr, 0);
    if (!n) {
        throw std::runtime_error("Invalid UTF-8 name.");
    }
    std::wstring out(n, L' ');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str.data(), static_cast<int>(str.size()),
                        out.data(), n);
    return out;
}
std::string utf8(const std::wstring& str) {
    if (str.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, str.data(),
                                      static_cast<int>(str.size()), nullptr, 0, nullptr, nullptr);
    if (!n) {
        throw std::runtime_error("Invalid Unicode name.");
    }
    std::string out(n, ' ');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, str.data(), static_cast<int>(str.size()),
                        out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring textOf(int id) {
    HWND c = GetDlgItem(mainWindow, id);
    std::wstring out(GetWindowTextLengthW(c) + 1, L'\0');
    int n = GetWindowTextW(c, out.data(), static_cast<int>(out.size()));
    out.resize(n);
    return out;
}
void set(int id, const std::wstring& text) {
    if (textOf(id) != text) {
        SetDlgItemTextW(mainWindow, id, text.c_str());
    }
}
void status(const std::wstring& text) {
    set(Status, text);
}
COLORREF uiBackground() {
    return darkTheme ? RGB(29, 32, 39) : GetSysColor(COLOR_BTNFACE);
}
COLORREF uiText(bool enabled) {
    return darkTheme ? (enabled ? RGB(226, 232, 240) : RGB(144, 154, 169))
                     : GetSysColor(enabled ? COLOR_BTNTEXT : COLOR_GRAYTEXT);
}
void paintControl(HDC dc, RECT r, const std::wstring& text, UINT state, bool checkbox,
                  bool checked) {
    bool disabled = state & ODS_DISABLED, selected = state & ODS_SELECTED,
         active = state & controlActive, primary = state & controlPrimary, tab = state & controlTab,
         hover = state & ODS_HOTLIGHT;
    COLORREF bg = uiBackground(), fg = uiText(!disabled);
    if (darkTheme) {
        if (!checkbox) {
            bg = disabled            ? RGB(36, 40, 48)
                 : selected          ? RGB(28, 85, 96)
                 : active && tab     ? RGB(36, 68, 80)
                 : active || primary ? (hover ? RGB(33, 124, 135) : RGB(27, 102, 115))
                 : hover             ? RGB(58, 65, 77)
                 : tab               ? RGB(36, 40, 48)
                                     : RGB(43, 48, 58);
            if ((active || primary) && !disabled) {
                fg = RGB(235, 250, 252);
            }
        }
    } else if (!checkbox) {
        bg = active || primary   ? RGB(207, 234, 239)
             : selected || hover ? RGB(225, 231, 239)
                                 : RGB(241, 244, 248);
        fg = uiText(!disabled);
    }
    HBRUSH brush = CreateSolidBrush(bg);
    FillRect(dc, &r, brush);
    DeleteObject(brush);
    if (!checkbox && !tab && !disabled) {
        brush = CreateSolidBrush(darkTheme ? RGB(61, 68, 81) : RGB(206, 213, 222));
        FrameRect(dc, &r, brush);
        DeleteObject(brush);
    }
    if (tab && active) {
        RECT line{r.left, r.bottom - 2, r.right, r.bottom};
        brush = CreateSolidBrush(darkTheme ? RGB(91, 211, 219) : RGB(12, 115, 128));
        FillRect(dc, &line, brush);
        DeleteObject(brush);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    if (checkbox) {
        RECT box{r.left + 3, r.top + (r.bottom - r.top - 14) / 2, r.left + 17,
                 r.top + (r.bottom - r.top - 14) / 2 + 14};
        brush = CreateSolidBrush(checked ? RGB(56, 160, 177) : RGB(69, 78, 91));
        FillRect(dc, &box, brush);
        DeleteObject(brush);
        if (checked) {
            SetTextColor(dc, RGB(245, 252, 255));
            DrawTextW(dc, L"\u2713", 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        r.left += 22;
        SetTextColor(dc, fg);
    } else {
        InflateRect(&r, -4, 0);
    }
    DrawTextW(dc, text.c_str(), -1, &r,
              (checkbox ? DT_LEFT : DT_CENTER) | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                  DT_NOPREFIX);
    if ((state & ODS_FOCUS) && !(state & ODS_NOFOCUSRECT)) {
        InflateRect(&r, -2, -3);
        DrawFocusRect(dc, &r);
    }
}
LRESULT CALLBACK hoverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_MOUSEMOVE) {
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, w, 0};
        if (TrackMouseEvent(&t)) {
            InvalidateRect(w, nullptr, FALSE);
        }
    }
    if (msg == WM_MOUSELEAVE || msg == WM_ENABLE) {
        InvalidateRect(w, nullptr, FALSE);
    }
    return DefSubclassProc(w, msg, wp, lp);
}
LRESULT CALLBACK checkProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT && darkTheme) {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(w, &ps);
        RECT r{};
        GetClientRect(w, &r);
        wchar_t title[256]{};
        GetWindowTextW(w, title, 256);
        SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)));
        paintControl(dc, r, title,
                     (IsWindowEnabled(w) ? 0 : ODS_DISABLED) | (GetFocus() == w ? ODS_FOCUS : 0),
                     true, SendMessageW(w, BM_GETCHECK, 0, 0) == BST_CHECKED);
        EndPaint(w, &ps);
        return 0;
    }
    auto result = DefSubclassProc(w, msg, wp, lp);
    if (msg == BM_SETCHECK || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_LBUTTONUP ||
        msg == WM_KEYUP || msg == WM_ENABLE) {
        InvalidateRect(w, nullptr, TRUE);
    }
    return result;
}
LRESULT CALLBACK darkSliderProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR kind) {
    if (darkTheme && msg == WM_ERASEBKGND) {
        return 1;
    }
    if (darkTheme && msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(w, &ps);
        RECT r{};
        GetClientRect(w, &r);
        auto fill = [&](RECT rect, COLORREF color) {
            auto b = CreateSolidBrush(color);
            FillRect(dc, &rect, b);
            DeleteObject(b);
        };
        fill(r, RGB(29, 32, 39));
        if (kind == 0) {
            RECT channel{}, thumb{};
            SendMessageW(w, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&channel));
            SendMessageW(w, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
            LONG y = (r.top + r.bottom) / 2;
            fill({channel.left, y - 2, channel.right, y + 2}, RGB(53, 61, 74));
            fill({channel.left, y - 2, (thumb.left + thumb.right) / 2, y + 2}, RGB(49, 117, 132));
            if (GetDlgCtrlID(w) == Timeline) {
                auto count = SendMessageW(w, TBM_GETNUMTICS, 0, 0);
                int stride = std::max(1, int(count) / std::max(1, int(r.right)));
                auto tickBrush = CreateSolidBrush(RGB(241, 182, 92));
                for (int i = 0; i < count - 2; i += stride) {
                    auto x = LONG(SendMessageW(w, TBM_GETTICPOS, i, 0));
                    if (x >= 0) {
                        RECT mark{x - 1, y + 4, x + 1, y + 8};
                        FillRect(dc, &mark, tickBrush);
                    }
                }
                DeleteObject(tickBrush);
            }
            InflateRect(&thumb, -2, -2);
            fill(thumb, IsWindowEnabled(w) ? RGB(100, 163, 174) : RGB(62, 70, 80));
        } else {
            bool vertical = kind == 2;
            SCROLLINFO si{sizeof(si), SIF_ALL};
            GetScrollInfo(w, SB_CTL, &si);
            int length = vertical ? r.bottom : r.right;
            int cross = vertical ? r.right : r.bottom;
            int arrow = std::min(cross, length / 2);
            int trackLength = std::max(0, length - 2 * arrow);
            int total = std::max(1, si.nMax - si.nMin + 1);
            int thumbLength =
                std::min(trackLength, std::max(12, int(double(trackLength) * si.nPage / total)));
            int maxPos = std::max(1, total - int(si.nPage));
            int pos = arrow + int(double(trackLength - thumbLength) * (si.nPos - si.nMin) / maxPos);
            auto segment = [&](int a, int b, COLORREF color) {
                fill(vertical ? RECT{2, a, cross - 2, b} : RECT{a, 2, b, cross - 2}, color);
            };
            segment(0, arrow, RGB(42, 48, 58));
            segment(length - arrow, length, RGB(42, 48, 58));
            segment(arrow, length - arrow, RGB(33, 38, 47));
            segment(pos, pos + thumbLength, RGB(74, 86, 102));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(165, 179, 193));
            RECT a = vertical ? RECT{0, 0, cross, arrow} : RECT{0, 0, arrow, cross};
            RECT b = vertical ? RECT{0, length - arrow, cross, length}
                              : RECT{length - arrow, 0, length, cross};
            DrawTextW(dc, vertical ? L"\u25B4" : L"\u25C2", 1, &a,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            DrawTextW(dc, vertical ? L"\u25BE" : L"\u25B8", 1, &b,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(w, &ps);
        return 0;
    }
    auto result = DefSubclassProc(w, msg, wp, lp);
    if (darkTheme && (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE ||
                      msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_ENABLE || msg == WM_SIZE ||
                      msg == SBM_SETSCROLLINFO || msg == SBM_SETPOS || msg == TBM_SETPOS ||
                      msg == TBM_SETRANGE || msg == TBM_SETRANGEMIN || msg == TBM_SETRANGEMAX)) {
        InvalidateRect(w, nullptr, FALSE);
    }
    return result;
}
void applyTheme() {
    BOOL dark = darkTheme ? TRUE : FALSE;
    DwmSetWindowAttribute(mainWindow, 20, &dark, sizeof(dark));
    for (int id = NewFile; id <= ExportMedia; ++id) {
        auto c = GetDlgItem(mainWindow, id);
        if (c) {
            SetWindowTheme(c, darkTheme ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        }
    }
    RedrawWindow(mainWindow, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
bool isWorkspaceTab(int id) {
    return id >= SceneTextures && id <= PanelBone;
}
bool isActiveTab(int id) {
    if (id >= SceneTextures && id <= SceneBones) {
        return id == SceneTextures + scenePage;
    }
    if (id >= PanelPose && id <= PanelBone) {
        return id == PanelPose + inspectorPage;
    }
    return false;
}
void refreshTabPaint() {
    for (int id = SceneTextures; id <= PanelBone; ++id) {
        auto c = GetDlgItem(mainWindow, id);
        if (c) {
            RedrawWindow(c, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        }
    }
}
void updateCanvasTitle() {
    const auto mode = SendDlgItemMessageW(mainWindow, GizmoMode, CB_GETCURSEL, 0, 0);
    set(RigTitle, boneMode       ? (autoConnectBones() ? L"Add bones  /  Ctrl-click for a new root"
                                                       : L"Add independent bones")
                  : ikMode       ? L"IK  /  Place target"
                  : rigOffsets() ? L"Rig offsets  /  Adjust joints and artwork"
                  : mode == 4    ? L"Move  /  Shift locks the axis"
                  : mode == 1    ? L"Rotate  /  Drag to turn"
                  : mode == 2    ? L"Scale  /  Drag to resize"
                                 : L"Pose  /  Drag limbs to rotate  /  Q + drag to move bones");
}
void repaint() {
    updateCanvasTitle();
    if (playing || dragTarget || scrubbingTimeline || meshDrag >= 0 || footDrag >= 0) {
        InvalidateRect(mainWindow, &rigView, FALSE);
        InvalidateRect(mainWindow, &dopeView, FALSE);
        if (waveView.bottom > waveView.top) {
            InvalidateRect(mainWindow, &waveView, FALSE);
        }
        return;
    }
    InvalidateRect(mainWindow, nullptr, FALSE);
    for (int id : {BoneTool, IKTool, PlaceTool}) {
        auto c = GetDlgItem(mainWindow, id);
        if (c) {
            InvalidateRect(c, nullptr, FALSE);
        }
    }
}
// Native single-line EDIT controls do not consistently implement Ctrl+A.
LRESULT CALLBACK editSelectAllProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    if (msg == WM_CHAR && wp == 1) {
        SendMessageW(w, EM_SETSEL, 0, -1);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(w, editSelectAllProc, id);
    }
    return DefSubclassProc(w, msg, wp, lp);
}
HWND add(int id, const wchar_t* cls, const wchar_t* title, DWORD style, DWORD ex) {
    if (lstrcmpiW(cls, L"COMBOBOX") == 0) {
        style |= CBS_OWNERDRAWFIXED | CBS_HASSTRINGS;
    }
    HWND c = CreateWindowExW(ex, cls, title, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, mainWindow,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT,
                 reinterpret_cast<WPARAM>(uiFont ? uiFont : GetStockObject(DEFAULT_GUI_FONT)),
                 TRUE);
    if (lstrcmpiW(cls, L"BUTTON") == 0 && (style & BS_TYPEMASK) == BS_OWNERDRAW) {
        SetWindowSubclass(c, hoverProc, 2, 0);
    }
    if (lstrcmpiW(cls, L"EDIT") == 0) {
        SetWindowSubclass(c, editSelectAllProc, 4, 0);
    }
    SetWindowTheme(c, darkTheme ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    if (lstrcmpiW(cls, L"BUTTON") == 0 && (style & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
        SetWindowSubclass(c, checkProc, 1, 0);
    }
    if (lstrcmpiW(cls, L"COMBOBOX") == 0) {
        SendMessageW(c, CB_SETITEMHEIGHT, 0, 25);
        SendMessageW(c, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), 22);
    }
    if (lstrcmpiW(cls, L"LISTBOX") == 0) {
        SendMessageW(c, LB_SETITEMHEIGHT, 0, 25);
    }
    if (lstrcmpiW(cls, TRACKBAR_CLASSW) == 0) {
        SetWindowSubclass(c, darkSliderProc, 3, 0);
    } else if (lstrcmpiW(cls, L"SCROLLBAR") == 0) {
        SetWindowSubclass(c, darkSliderProc, 3, (style & SBS_VERT) ? 2 : 1);
    }
    return c;
}
void move(int id, int x, int y, int w, int h) {
    MoveWindow(GetDlgItem(mainWindow, id), x, y, std::max(1, w), std::max(1, h), TRUE);
}
void label(int id, const wchar_t* text) {
    add(id, L"STATIC", text);
}
void button(int id, const wchar_t* text) {
    add(id, L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW);
}
void edit(int id, const wchar_t* text, bool numeric) {
    add(id, L"EDIT", text, WS_TABSTOP | ES_AUTOHSCROLL | (numeric ? ES_NUMBER : 0), 0);
    SendDlgItemMessageW(mainWindow, id, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                        MAKELPARAM(7, 7));
}
void list(int id) {
    add(id, L"LISTBOX", L"",
        WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED |
            LBS_HASSTRINGS | (id == SpriteList ? LBS_EXTENDEDSEL : 0),
        0);
}
void listAdd(int id, const std::wstring& s) {
    SendDlgItemMessageW(mainWindow, id, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
}
int selection(int id) {
    if (id == SpriteList) {
        auto list = GetDlgItem(mainWindow, id);
        const auto caret = SendMessageW(list, LB_GETCARETINDEX, 0, 0);
        if (caret >= 0 && SendMessageW(list, LB_GETSEL, caret, 0) > 0) {
            return static_cast<int>(caret);
        }
        const auto count = SendMessageW(list, LB_GETSELCOUNT, 0, 0);
        if (count > 0) {
            std::vector<int> rows(static_cast<std::size_t>(count));
            if (SendMessageW(list, LB_GETSELITEMS, count, reinterpret_cast<LPARAM>(rows.data())) >
                0) {
                return rows.front();
            }
        }
        return -1;
    }
    return static_cast<int>(SendDlgItemMessageW(mainWindow, id, LB_GETCURSEL, 0, 0));
}

std::vector<mag::Target> selectedSpriteTargets() {
    std::vector<mag::Target> targets;
    if (renameBone || spriteIndex < 0 || spriteIndex >= static_cast<int>(model.sprites.size())) {
        return targets;
    }
    auto list = GetDlgItem(mainWindow, SpriteList);
    const int primary = static_cast<int>(model.sprites.size()) - 1 - spriteIndex;
    if (SendMessageW(list, LB_GETCOUNT, 0, 0) == static_cast<LRESULT>(model.sprites.size()) &&
        SendMessageW(list, LB_GETSEL, primary, 0) > 0) {
        const auto count = SendMessageW(list, LB_GETSELCOUNT, 0, 0);
        if (count > 0) {
            std::vector<int> rows(static_cast<std::size_t>(count));
            const auto copied =
                SendMessageW(list, LB_GETSELITEMS, count, reinterpret_cast<LPARAM>(rows.data()));
            for (int i = 0; i < copied; ++i) {
                const int index = static_cast<int>(model.sprites.size()) - 1 - rows[i];
                if (index >= 0 && index < static_cast<int>(model.sprites.size())) {
                    targets.push_back({false, static_cast<std::uint32_t>(index)});
                }
            }
        }
    }
    if (targets.empty()) {
        targets.push_back({false, static_cast<std::uint32_t>(spriteIndex)});
    }
    return targets;
}
void updateList(int id, const std::vector<std::wstring>& entries, int selected, bool combo) {
    auto control = GetDlgItem(mainWindow, id);
    if (!control) {
        return;
    }
    const UINT count = combo ? CB_GETCOUNT : LB_GETCOUNT,
               length = combo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN,
               text = combo ? CB_GETLBTEXT : LB_GETTEXT,
               reset = combo ? CB_RESETCONTENT : LB_RESETCONTENT,
               add = combo ? CB_ADDSTRING : LB_ADDSTRING,
               select = combo ? CB_SETCURSEL : LB_SETCURSEL;
    bool same = SendMessageW(control, count, 0, 0) == static_cast<LRESULT>(entries.size());
    for (std::size_t i = 0; same && i < entries.size(); ++i) {
        auto n = SendMessageW(control, length, i, 0);
        if (n < 0 || n != static_cast<LRESULT>(entries[i].size())) {
            same = false;
            break;
        }
        std::wstring value(n + 1, L'\0');
        SendMessageW(control, text, i, reinterpret_cast<LPARAM>(value.data()));
        value.resize(n);
        same = value == entries[i];
    }
    const bool multi = id == SpriteList && !combo;
    auto selectRow = [&] {
        if (multi) {
            SendMessageW(control, LB_SETSEL, FALSE, -1);
            if (selected >= 0) {
                SendMessageW(control, LB_SETSEL, TRUE, selected);
                SendMessageW(control, LB_SETCARETINDEX, selected, FALSE);
                SendMessageW(control, LB_SETANCHORINDEX, selected, 0);
            }
        } else {
            SendMessageW(control, select, selected, 0);
        }
    };
    if (!same) {
        bool visible = (GetWindowLongPtrW(control, GWL_STYLE) & WS_VISIBLE) != 0;
        int scroll = combo ? 0 : static_cast<int>(SendMessageW(control, LB_GETTOPINDEX, 0, 0));
        if (visible) {
            SendMessageW(control, WM_SETREDRAW, FALSE, 0);
        }
        SendMessageW(control, reset, 0, 0);
        for (const auto& entry : entries) {
            SendMessageW(control, add, 0, reinterpret_cast<LPARAM>(entry.c_str()));
        }
        selectRow();
        if (!combo && scroll >= 0 && scroll < static_cast<int>(entries.size())) {
            SendMessageW(control, LB_SETTOPINDEX, scroll, 0);
        }
        if (visible) {
            SendMessageW(control, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(control, nullptr, FALSE);
        }
    } else if ((multi ? selection(id)
                      : SendMessageW(control, combo ? CB_GETCURSEL : LB_GETCURSEL, 0, 0)) !=
               selected) {
        selectRow();
    }
}
void refreshLists() {
    std::vector<std::wstring> textures, sprites, bones{L"(No parent / unbound)"},
        parents{L"Parent: None (root)"};
    for (std::size_t i = 0; i < model.atlases.size(); ++i) {
        const auto& a = model.atlases[i];
        auto name =
            std::to_wstring(a.width) + L"x" + std::to_wstring(a.height) + L"  " + wide(a.path);
        if (i >= sheets.size() || !sheets[i].bitmap) {
            name = L"[Missing] " + name;
        }
        textures.push_back(std::move(name));
    }
    for (auto it = model.sprites.rbegin(); it != model.sprites.rend(); ++it) {
        const auto& s = *it;
        sprites.push_back(wide(s.name) + (s.bone == mag::noBone
                                              ? L""
                                              : L"  ->  " + wide(model.bones[s.bone].name)));
    }
    int parentSelection = 0;
    for (std::size_t i = 0; i < model.bones.size(); ++i) {
        const auto& b = model.bones[i];
        int depth = 0;
        for (auto p = b.parent; p != mag::noBone; p = model.bones[p].parent) {
            ++depth;
        }
        bones.push_back(std::wstring(depth * 2, L' ') + wide(b.name));
        parents.push_back(L"Parent: " + wide(b.name));
        if (b.name == placementParent) {
            parentSelection = static_cast<int>(i) + 1;
        }
    }
    if (!parentSelection) {
        placementParent.clear();
    }
    updateList(AtlasList, textures, atlasIndex);
    updateList(SpriteList, sprites,
               spriteIndex < 0 ? -1 : static_cast<int>(model.sprites.size()) - 1 - spriteIndex);
    updateList(BoneList, bones, boneIndex + 1);
    updateList(BoneParentSelect, parents, parentSelection, true);
    EnableWindow(GetDlgItem(mainWindow, BoneParentSelect), autoConnectBones());
}

} // namespace magwin
