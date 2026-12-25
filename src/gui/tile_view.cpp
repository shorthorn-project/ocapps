#ifdef _WIN32
#include "internal.hpp"

#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace ocapps::gui {

    namespace {

        constexpr const wchar_t* kTileViewClass = L"OCAppsTileView";
        constexpr int kTilePad = 8;
        constexpr int kTileGap = 8;
        constexpr int kTileH = 76;
        constexpr int kMinTileW = 240;

        struct TileCtrl {
            AppState* app = nullptr;
            int scroll_y = 0;
            int cols = 1;
            int tile_w = kMinTileW;
            int content_h = 0;
            HPEN pen_border = nullptr;
            HPEN pen_sel = nullptr;
            HBRUSH br_tile = nullptr;
            HBRUSH br_sel = nullptr;
            std::wstring lbl_incompat;
            std::wstring lbl_update;
            std::wstring lbl_installed;
            std::wstring lbl_ready;

            void init_gdi() {
                pen_border = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DSHADOW));
                pen_sel = CreatePen(PS_SOLID, 2, GetSysColor(COLOR_HIGHLIGHT));
                br_tile = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
                br_sel = CreateSolidBrush(RGB(232, 242, 254));
                refresh_labels();
            }
            void refresh_labels() {
                lbl_incompat = i18n::tr(IDS_STATUS_INCOMPAT);
                lbl_update = i18n::tr(IDS_STATUS_UPDATE);
                lbl_installed = i18n::tr(IDS_STATUS_INSTALLED);
                lbl_ready = i18n::tr(IDS_STATUS_READY_PKG);
            }
            ~TileCtrl() {
                if (br_sel) DeleteObject(br_sel);
                if (br_tile) DeleteObject(br_tile);
                if (pen_sel) DeleteObject(pen_sel);
                if (pen_border) DeleteObject(pen_border);
            }
        };

        void recompute_grid(HWND hwnd, TileCtrl& tc) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = std::max(1, static_cast<int>(rc.right - rc.left));
            const int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
            const int usable = std::max(kMinTileW, w - 2 * kTilePad);
            tc.cols = std::max(1, (usable + kTileGap) / (kMinTileW + kTileGap));
            tc.tile_w = std::max(180, (usable - (tc.cols - 1) * kTileGap) / tc.cols);

            const int count = tc.app ? static_cast<int>(tc.app->catalog_rows.size()) : 0;
            const int rows = (count + tc.cols - 1) / tc.cols;
            tc.content_h = (rows > 0) ? (2 * kTilePad + rows * kTileH + (rows - 1) * kTileGap) : 0;

            const int max_scroll = std::max(0, tc.content_h - h);
            tc.scroll_y = std::clamp(tc.scroll_y, 0, max_scroll);

            SCROLLINFO si{};
            si.cbSize = sizeof(si);
            si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
            si.nMin = 0;
            si.nMax = std::max(0, tc.content_h - 1);
            si.nPage = static_cast<UINT>(h);
            si.nPos = tc.scroll_y;
            SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
        }

        RECT tile_rect(const TileCtrl& tc, int idx) {
            const int row = idx / tc.cols;
            const int col = idx % tc.cols;
            const int x = kTilePad + col * (tc.tile_w + kTileGap);
            const int y = kTilePad + row * (kTileH + kTileGap) - tc.scroll_y;
            return RECT{x, y, x + tc.tile_w, y + kTileH};
        }

        RECT checkbox_rect(const RECT& tr) {
            const int cx = tr.left + 8;
            const int cy = tr.top + (kTileH - 14) / 2;
            return RECT{cx, cy, cx + 14, cy + 14};
        }

        int hit_test_tile(const TileCtrl& tc, int mx, int my, bool* on_checkbox = nullptr) {
            if (!tc.app) return -1;
            const int count = static_cast<int>(tc.app->catalog_rows.size());
            const int abs_y = my + tc.scroll_y - kTilePad;
            if (abs_y < 0) return -1;
            const int row = abs_y / (kTileH + kTileGap);
            if (abs_y % (kTileH + kTileGap) >= kTileH) return -1;
            const int rel_x = mx - kTilePad;
            if (rel_x < 0) return -1;
            const int col = rel_x / (tc.tile_w + kTileGap);
            if (col >= tc.cols || rel_x % (tc.tile_w + kTileGap) >= tc.tile_w) return -1;
            const int idx = row * tc.cols + col;
            if (idx < 0 || idx >= count) return -1;
            if (on_checkbox) {
                RECT cb = checkbox_rect(tile_rect(tc, idx));
                InflateRect(&cb, 4, 4);
                POINT pt{mx, my};
                *on_checkbox = PtInRect(&cb, pt) != FALSE;
            }
            return idx;
        }

        void ensure_visible(HWND hwnd, TileCtrl& tc, int idx) {
            if (idx < 0) return;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
            const int row = idx / tc.cols;
            const int top = kTilePad + row * (kTileH + kTileGap);
            const int bot = top + kTileH + kTilePad;
            if (top < tc.scroll_y) tc.scroll_y = std::max(0, top - kTilePad);
            else if (bot > tc.scroll_y + h) tc.scroll_y = std::max(0, bot - h);
            recompute_grid(hwnd, tc);
            InvalidateRect(hwnd, nullptr, FALSE);
        }

        void paint_tiles(HWND hwnd, TileCtrl& tc) {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            const int w = std::max(1, static_cast<int>(rc.right - rc.left));
            const int h = std::max(1, static_cast<int>(rc.bottom - rc.top));

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old_bmp = SelectObject(mem, bmp);

            FillRect(mem, &rc, GetSysColorBrush(COLOR_WINDOW));
            SetBkMode(mem, TRANSPARENT);

            if (tc.app) {
                AppState& st = *tc.app;
                const int count = static_cast<int>(st.catalog_rows.size());
                const bool focused = (GetFocus() == hwnd);

                for (int i = 0; i < count; ++i) {
                    const RECT tr = tile_rect(tc, i);
                    if (tr.bottom < 0 || tr.top > h) continue;

                    const auto& row = st.catalog_rows[static_cast<size_t>(i)];
                    const bool is_sel = (i == st.catalog_focused_row);
                    const bool is_chk = st.selected_keys.count(row.key) != 0;

                    FillRect(mem, &tr, is_sel ? tc.br_sel : tc.br_tile);
                    HGDIOBJ old_pen = SelectObject(mem, is_sel ? tc.pen_sel : tc.pen_border);
                    HGDIOBJ old_br = SelectObject(mem, GetStockObject(NULL_BRUSH));
                    Rectangle(mem, tr.left, tr.top, tr.right, tr.bottom);
                    SelectObject(mem, old_br);
                    SelectObject(mem, old_pen);

                    RECT cb = checkbox_rect(tr);
                    DrawFrameControl(mem, &cb, DFC_BUTTON,
                                     DFCS_BUTTONCHECK | (is_chk ? DFCS_CHECKED : 0) |
                                         (!row.compat.compatible ? DFCS_INACTIVE : 0));

                    const auto inst_opt = st.state_db.get(row.pkg_id);
                    const auto icons = st.media_cache.get_or_build_pkg_icons(
                        row.key, row.raw.icon, row.resolved.effective, inst_opt ? &(*inst_opt) : nullptr);
                    const int ix = cb.right + 8;
                    const int iy = tr.top + (kTileH - 48) / 2;
                    if (icons.large_icon) {
                        DrawIconEx(mem, ix, iy, icons.large_icon, 48, 48, 0, nullptr, DI_NORMAL);
                    }

                    const int tx = ix + 48 + 10;
                    const int tw = std::max(40, static_cast<int>(tr.right) - tx - 8);

                    HGDIOBJ old_font = SelectObject(mem, st.bold_font);
                    SetTextColor(mem, row.compat.compatible ? GetSysColor(COLOR_WINDOWTEXT) : GetSysColor(COLOR_GRAYTEXT));
                    RECT r_name{tx, tr.top + 8, tx + tw, tr.top + 26};
                    const std::wstring name_w = i18n::utf8_to_wide(row.raw.name);
                    DrawTextW(mem, name_w.c_str(), -1, &r_name, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                    SelectObject(mem, st.ui_font);
                    std::wstring ver_w = row.raw.version.empty() ? L"" : (L"v" + i18n::utf8_to_wide(row.raw.version));
                    const std::wstring arch_w = i18n::utf8_to_wide(model::arch_to_string(row.resolved.selected_arch));
                    if (!ver_w.empty()) ver_w += L" ";
                    ver_w += L"[" + arch_w + L"]";

                    const std::wstring* status_w = &tc.lbl_ready;
                    COLORREF status_col = GetSysColor(COLOR_GRAYTEXT);
                    bool status_bold = false;
                    if (!row.compat.compatible) {
                        status_w = &tc.lbl_incompat;
                        status_col = RGB(180, 24, 24);
                    } else if (row.has_update) {
                        status_w = &tc.lbl_update;
                        status_col = RGB(0, 70, 180);
                        status_bold = true;
                    } else if (row.installed) {
                        status_w = &tc.lbl_installed;
                        status_col = RGB(0, 128, 0);
                    }

                    RECT r_ver{tx, tr.top + 27, tx + tw / 2 + 12, tr.top + 44};
                    SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
                    DrawTextW(mem, ver_w.c_str(), -1, &r_ver, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                    if (status_bold) SelectObject(mem, st.bold_font);
                    SetTextColor(mem, status_col);
                    RECT r_st{r_ver.right + 4, tr.top + 27, tx + tw, tr.top + 44};
                    DrawTextW(mem, status_w->c_str(), -1, &r_st, DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                    SelectObject(mem, st.ui_font);
                    SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
                    const std::wstring desc_w =
                        i18n::utf8_to_wide(row.raw.description.empty() ? row.repo_id : row.raw.description);
                    RECT r_desc{tx, tr.top + 47, tx + tw, tr.top + 66};
                    DrawTextW(mem, desc_w.c_str(), -1, &r_desc, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                    if (is_sel && focused) {
                        RECT fr = tr;
                        InflateRect(&fr, -3, -3);
                        DrawFocusRect(mem, &fr);
                    }
                    SelectObject(mem, old_font);
                }
            }

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
        }

        LRESULT CALLBACK tile_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* tc = reinterpret_cast<TileCtrl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_GETDLGCODE:
                return DLGC_WANTARROWS | DLGC_WANTCHARS |
                    (lParam && reinterpret_cast<const MSG*>(lParam)->wParam == VK_RETURN ? DLGC_WANTMESSAGE : 0);
            case WM_ERASEBKGND:
                return 1;
            case WM_SIZE:
                if (tc) {
                    recompute_grid(hwnd, *tc);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_PAINT:
                if (tc) paint_tiles(hwnd, *tc);
                return 0;
            case WM_VSCROLL:
                if (tc) {
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    const int page = std::max(1, static_cast<int>(rc.bottom - rc.top));
                    const int max_scroll = std::max(0, tc->content_h - page);
                    int next = tc->scroll_y;
                    switch (LOWORD(wParam)) {
                    case SB_LINEUP: next -= 32; break;
                    case SB_LINEDOWN: next += 32; break;
                    case SB_PAGEUP: next -= page; break;
                    case SB_PAGEDOWN: next += page; break;
                    case SB_THUMBTRACK:
                    case SB_THUMBPOSITION: {
                        SCROLLINFO si{};
                        si.cbSize = sizeof(si);
                        si.fMask = SIF_TRACKPOS;
                        GetScrollInfo(hwnd, SB_VERT, &si);
                        next = si.nTrackPos;
                        break;
                    }
                    default: break;
                    }
                    tc->scroll_y = std::clamp(next, 0, max_scroll);
                    recompute_grid(hwnd, *tc);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_MOUSEWHEEL:
                if (tc) {
                    const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    const int max_scroll = std::max(0, tc->content_h - static_cast<int>(rc.bottom - rc.top));
                    tc->scroll_y = std::clamp(tc->scroll_y - (delta / WHEEL_DELTA) * 48, 0, max_scroll);
                    recompute_grid(hwnd, *tc);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case WM_LBUTTONDOWN:
                if (tc && tc->app) {
                    SetFocus(hwnd);
                    bool on_cb = false;
                    const int idx = hit_test_tile(*tc, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &on_cb);
                    if (idx >= 0) {
                        catalog_on_tile_event(*tc->app, idx, on_cb, false);
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                return 0;
            case WM_LBUTTONDBLCLK:
                if (tc && tc->app) {
                    bool on_cb = false;
                    const int idx = hit_test_tile(*tc, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), &on_cb);
                    if (idx >= 0 && !on_cb) {
                        catalog_on_tile_event(*tc->app, idx, false, true);
                    }
                }
                return 0;
            case WM_RBUTTONDOWN:
                if (tc && tc->app) {
                    SetFocus(hwnd);
                    const int idx = hit_test_tile(*tc, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                    if (idx >= 0) {
                        catalog_on_tile_event(*tc->app, idx, false, false);
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                return 0;
            case WM_CONTEXTMENU:
                if (tc && tc->app) {
                    catalog_on_context_menu(*tc->app, hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                }
                return 0;
            case WM_KEYDOWN:
                if (tc && tc->app && !tc->app->catalog_rows.empty()) {
                    const int count = static_cast<int>(tc->app->catalog_rows.size());
                    int cur = tc->app->catalog_focused_row;
                    if (cur < 0 || cur >= count) cur = 0;
                    if (wParam == VK_RIGHT) cur = std::min(count - 1, cur + 1);
                    else if (wParam == VK_LEFT) cur = std::max(0, cur - 1);
                    else if (wParam == VK_DOWN) cur = std::min(count - 1, cur + tc->cols);
                    else if (wParam == VK_UP) cur = std::max(0, cur - tc->cols);
                    else if (wParam == VK_SPACE) {
                        catalog_on_tile_event(*tc->app, cur, true, false);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    } else if (wParam == VK_RETURN) {
                        catalog_on_tile_event(*tc->app, cur, false, true);
                        return 0;
                    } else {
                        break;
                    }
                    catalog_on_tile_event(*tc->app, cur, false, false);
                    ensure_visible(hwnd, *tc, cur);
                    return 0;
                }
                break;
            case WM_SETFOCUS:
            case WM_KILLFOCUS:
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_NCDESTROY:
                delete tc;
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                return 0;
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

    } // namespace

    HWND tile_view_create(AppState& st, HWND parent, UINT id) {
        static bool reg = false;
        if (!reg) {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_DBLCLKS;
            wc.lpfnWndProc = tile_wnd_proc;
            wc.hInstance = st.hinst;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
            wc.lpszClassName = kTileViewClass;
            RegisterClassExW(&wc);
            reg = true;
        }
        auto* tc = new TileCtrl();
        tc->app = &st;
        tc->init_gdi();
        HWND hwnd = CreateWindowExW(WS_EX_CLIENTEDGE, kTileViewClass, L"",
                                    WS_CHILD | WS_TABSTOP | WS_VSCROLL, 0, 0, 100, 100, parent,
                                    reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), st.hinst, nullptr);
        if (hwnd) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(tc));
        } else {
            delete tc;
        }
        return hwnd;
    }

    void tile_view_refresh(AppState& st) {
        if (!st.tile_hwnd) return;
        auto* tc = reinterpret_cast<TileCtrl*>(GetWindowLongPtrW(st.tile_hwnd, GWLP_USERDATA));
        if (tc) {
            recompute_grid(st.tile_hwnd, *tc);
            InvalidateRect(st.tile_hwnd, nullptr, FALSE);
        }
    }

    void tile_view_retranslate(AppState& st) {
        if (!st.tile_hwnd) return;
        auto* tc = reinterpret_cast<TileCtrl*>(GetWindowLongPtrW(st.tile_hwnd, GWLP_USERDATA));
        if (tc) {
            tc->refresh_labels();
            InvalidateRect(st.tile_hwnd, nullptr, FALSE);
        }
    }

} // namespace ocapps::gui
#endif
