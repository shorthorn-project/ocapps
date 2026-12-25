#ifdef _WIN32
#include "internal.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace ocapps::gui {

    namespace {

        constexpr const wchar_t* kDetailsClass = L"OCAppsDetailsView";
        constexpr const wchar_t* kCanvasClass = L"OCAppsScreenshotCanvas";
        constexpr const wchar_t* kLightboxClass = L"OCAppsScreenshotLightbox";

        bool is_themed_ui() {
            HMODULE uxt = LoadLibraryW(L"uxtheme.dll");
            if (!uxt) return false;
            using Fn = BOOL(WINAPI*)();
            auto fn = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(uxt, "IsAppThemed")));
            const bool res = fn ? (fn() != FALSE) : false;
            FreeLibrary(uxt);
            return res;
        }

        COLORREF panel_bg_color() {
            static const bool themed = is_themed_ui();
            return GetSysColor(themed ? COLOR_WINDOW : COLOR_BTNFACE);
        }

        HBRUSH panel_bg_brush() {
            static const bool themed = is_themed_ui();
            return GetSysColorBrush(themed ? COLOR_WINDOW : COLOR_BTNFACE);
        }

        struct DetailsState {
            AppState* app = nullptr;
            CatalogRow row;
            bool has_row = false;
            size_t ss_index = 0;

            HBITMAP icon_bmp = nullptr;
            std::string icon_bmp_src;
            HICON fallback_icon = nullptr;

            HBITMAP ss_bmp = nullptr;
            std::string ss_bmp_src;
            int ss_bmp_w = 0;
            int ss_bmp_h = 0;
            int ss_draw_w = 0;
            int ss_draw_h = 0;

            HWND lightbox = nullptr;
            HFONT title_font = nullptr;
        };

        void free_cached_bitmaps(DetailsState& ds) {
            if (ds.icon_bmp) {
                DeleteObject(ds.icon_bmp);
                ds.icon_bmp = nullptr;
                ds.icon_bmp_src.clear();
            }
            if (ds.ss_bmp) {
                DeleteObject(ds.ss_bmp);
                ds.ss_bmp = nullptr;
                ds.ss_bmp_src.clear();
                ds.ss_bmp_w = 0;
                ds.ss_bmp_h = 0;
            }
        }

        void rebuild_icon_bitmap(DetailsState& ds) {
            if (!ds.app || !ds.has_row) return;
            const std::string& src = ds.row.raw.icon;
            if (!src.empty()) {
                if (auto img = ds.app->media_cache.get_image(src)) {
                    if (ds.icon_bmp && ds.icon_bmp_src == src) return;
                    if (ds.icon_bmp) DeleteObject(ds.icon_bmp);
                    ds.icon_bmp = media::create_dib_scaled(*img, 64, 64, panel_bg_color());
                    ds.icon_bmp_src = src;
                    return;
                }
                ds.app->media_cache.request_image(src, true, 64);
            }
            if (ds.icon_bmp) {
                DeleteObject(ds.icon_bmp);
                ds.icon_bmp = nullptr;
                ds.icon_bmp_src.clear();
            }
            const auto inst_opt = ds.app->state_db.get(ds.row.pkg_id);
            ds.fallback_icon =
                ds.app->media_cache
                    .get_or_build_pkg_icons(ds.row.key, src, ds.row.resolved.effective,
                                            inst_opt ? &(*inst_opt) : nullptr)
                    .large_icon;
        }

        void update_carousel_controls(HWND panel, DetailsState& ds) {
            const size_t n = ds.has_row ? ds.row.raw.screenshots.size() : 0;
            const bool show = (n > 0);
            const int sw = show ? SW_SHOW : SW_HIDE;
            ShowWindow(GetDlgItem(panel, IDC_DET_SS_GRP), sw);
            ShowWindow(GetDlgItem(panel, IDC_DET_SS_CANVAS), sw);
            ShowWindow(GetDlgItem(panel, IDC_DET_SS_PREV), sw);
            ShowWindow(GetDlgItem(panel, IDC_DET_SS_NEXT), sw);
            ShowWindow(GetDlgItem(panel, IDC_DET_SS_COUNTER), sw);
            ShowWindow(GetDlgItem(panel, IDC_DET_SS_ZOOM), sw);
            if (!show) return;

            if (ds.ss_index >= n) ds.ss_index = 0;
            EnableWindow(GetDlgItem(panel, IDC_DET_SS_PREV), n > 1 ? TRUE : FALSE);
            EnableWindow(GetDlgItem(panel, IDC_DET_SS_NEXT), n > 1 ? TRUE : FALSE);

            const std::string& cur_src = ds.row.raw.screenshots[ds.ss_index];
            const bool loaded = ds.app && ds.app->media_cache.get_image(cur_src) != nullptr;
            EnableWindow(GetDlgItem(panel, IDC_DET_SS_ZOOM), loaded ? TRUE : FALSE);

            std::wstring counter = std::to_wstring(ds.ss_index + 1) + L" / " + std::to_wstring(n);
            if (loaded) {
                counter += L" - " + i18n::tr(IDS_DET_SS_HINT);
            }
            SetWindowTextW(GetDlgItem(panel, IDC_DET_SS_COUNTER), counter.c_str());

            if (ds.app && !loaded && !ds.app->media_cache.has_failed(cur_src)) {
                ds.app->media_cache.request_image(cur_src, true, 0);
            }
            if (ds.app && n > 1) {
                const std::string& next_src = ds.row.raw.screenshots[(ds.ss_index + 1) % n];
                ds.app->media_cache.request_image(next_src, false, 0);
            }
            InvalidateRect(GetDlgItem(panel, IDC_DET_SS_CANVAS), nullptr, TRUE);
        }

        struct LightboxData {
            DetailsState* ds = nullptr;
            HBITMAP bmp = nullptr;
            int bmp_w = 0;
            int bmp_h = 0;
            std::string cur_src;
        };

        void lightbox_load_current(HWND hwnd, LightboxData& lb) {
            if (!lb.ds || !lb.ds->app || !lb.ds->has_row || lb.ds->row.raw.screenshots.empty()) return;
            const std::string& src = lb.ds->row.raw.screenshots[lb.ds->ss_index];
            auto img = lb.ds->app->media_cache.get_image(src);
            if (!img) return;
            if (lb.bmp && lb.cur_src == src) return;
            if (lb.bmp) {
                DeleteObject(lb.bmp);
                lb.bmp = nullptr;
            }

            const int max_w = std::max(320, GetSystemMetrics(SM_CXSCREEN) - 96);
            const int max_h = std::max(240, GetSystemMetrics(SM_CYSCREEN) - 120);
            double scale = 1.0;
            if (img->width > max_w || img->height > max_h) {
                scale = std::min(static_cast<double>(max_w) / img->width, static_cast<double>(max_h) / img->height);
            }
            lb.bmp_w = std::max(1, static_cast<int>(img->width * scale));
            lb.bmp_h = std::max(1, static_cast<int>(img->height * scale));
            lb.bmp = media::create_dib_scaled(*img, lb.bmp_w, lb.bmp_h, RGB(24, 24, 24));
            lb.cur_src = src;

            RECT wr{0, 0, lb.bmp_w, lb.bmp_h};
            AdjustWindowRectEx(&wr, static_cast<DWORD>(GetWindowLongW(hwnd, GWL_STYLE)), FALSE,
                               static_cast<DWORD>(GetWindowLongW(hwnd, GWL_EXSTYLE)));
            const int ww = wr.right - wr.left;
            const int wh = wr.bottom - wr.top;
            const int wx = std::max(0, (GetSystemMetrics(SM_CXSCREEN) - ww) / 2);
            const int wy = std::max(0, (GetSystemMetrics(SM_CYSCREEN) - wh) / 2);
            SetWindowPos(hwnd, HWND_TOP, wx, wy, ww, wh, SWP_SHOWWINDOW);

            const std::wstring title = i18n::utf8_to_wide(lb.ds->row.raw.name) + L" - " +
                std::to_wstring(lb.ds->ss_index + 1) + L" / " + std::to_wstring(lb.ds->row.raw.screenshots.size());
            SetWindowTextW(hwnd, title.c_str());
            InvalidateRect(hwnd, nullptr, TRUE);
        }

        LRESULT CALLBACK lightbox_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* lb = reinterpret_cast<LightboxData*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                HBRUSH bg = CreateSolidBrush(RGB(24, 24, 24));
                FillRect(hdc, &rc, bg);
                DeleteObject(bg);
                if (lb && lb->bmp) {
                    HDC mem = CreateCompatibleDC(hdc);
                    HGDIOBJ old = SelectObject(mem, lb->bmp);
                    const int ox = std::max(0, (static_cast<int>(rc.right) - lb->bmp_w) / 2);
                    const int oy = std::max(0, (static_cast<int>(rc.bottom) - lb->bmp_h) / 2);
                    BitBlt(hdc, ox, oy, lb->bmp_w, lb->bmp_h, mem, 0, 0, SRCCOPY);
                    SelectObject(mem, old);
                    DeleteDC(mem);
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_LBUTTONDOWN:
                DestroyWindow(hwnd);
                return 0;
            case WM_KEYDOWN:
                if (wParam == VK_ESCAPE) {
                    DestroyWindow(hwnd);
                    return 0;
                }
                if (lb && lb->ds && lb->ds->row.raw.screenshots.size() > 1) {
                    const size_t n = lb->ds->row.raw.screenshots.size();
                    if (wParam == VK_LEFT) {
                        lb->ds->ss_index = (lb->ds->ss_index + n - 1) % n;
                        lightbox_load_current(hwnd, *lb);
                        return 0;
                    }
                    if (wParam == VK_RIGHT) {
                        lb->ds->ss_index = (lb->ds->ss_index + 1) % n;
                        lightbox_load_current(hwnd, *lb);
                        return 0;
                    }
                }
                break;
            case WM_DESTROY:
                if (lb) {
                    if (lb->bmp) DeleteObject(lb->bmp);
                    if (lb->ds) {
                        lb->ds->lightbox = nullptr;
                        if (lb->ds->app && lb->ds->app->details_hwnd) {
                            update_carousel_controls(lb->ds->app->details_hwnd, *lb->ds);
                        }
                    }
                    delete lb;
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                }
                return 0;
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        void open_lightbox(DetailsState& ds) {
            if (!ds.app || !ds.has_row || ds.row.raw.screenshots.empty()) return;
            const std::string& src = ds.row.raw.screenshots[ds.ss_index];
            if (!ds.app->media_cache.get_image(src)) return;

            static bool reg = false;
            if (!reg) {
                WNDCLASSEXW wc{};
                wc.cbSize = sizeof(wc);
                wc.lpfnWndProc = lightbox_proc;
                wc.hInstance = ds.app->hinst;
                wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                wc.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
                wc.lpszClassName = kLightboxClass;
                RegisterClassExW(&wc);
                reg = true;
            }
            if (ds.lightbox && IsWindow(ds.lightbox)) {
                DestroyWindow(ds.lightbox);
            }
            auto* lb = new LightboxData();
            lb->ds = &ds;
            HWND hwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kLightboxClass, L"",
                                        WS_POPUP | WS_CAPTION | WS_SYSMENU, 100, 100, 640, 480, ds.app->main_hwnd,
                                        nullptr, ds.app->hinst, nullptr);
            if (!hwnd) {
                delete lb;
                return;
            }
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(lb));
            ds.lightbox = hwnd;
            lightbox_load_current(hwnd, *lb);
        }

        LRESULT CALLBACK canvas_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_SETCURSOR:
                if (ds && ds->app && ds->has_row && !ds->row.raw.screenshots.empty()) {
                    const std::string& src = ds->row.raw.screenshots[ds->ss_index];
                    if (ds->app->media_cache.get_image(src)) {
                        SetCursor(LoadCursorW(nullptr, IDC_HAND));
                        return TRUE;
                    }
                }
                break;
            case WM_LBUTTONDOWN:
                if (ds) open_lightbox(*ds);
                return 0;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int w = std::max(1, static_cast<int>(rc.right - rc.left));
                const int h = std::max(1, static_cast<int>(rc.bottom - rc.top));

                HDC mem = CreateCompatibleDC(hdc);
                HBITMAP back = CreateCompatibleBitmap(hdc, w, h);
                HGDIOBJ old_back = SelectObject(mem, back);

                const COLORREF bg_col = RGB(242, 244, 247);
                HBRUSH bg = CreateSolidBrush(bg_col);
                FillRect(mem, &rc, bg);
                DeleteObject(bg);

                if (ds && ds->app && ds->has_row && ds->ss_index < ds->row.raw.screenshots.size()) {
                    const std::string& src = ds->row.raw.screenshots[ds->ss_index];
                    auto img = ds->app->media_cache.get_image(src);
                    if (img) {
                        const int pad = 6;
                        const int avail_w = std::max(1, w - 2 * pad);
                        const int avail_h = std::max(1, h - 2 * pad);
                        const double scale = std::min(1.0, std::min(static_cast<double>(avail_w) / img->width,
                                                                    static_cast<double>(avail_h) / img->height));
                        const int dw = std::max(1, static_cast<int>(img->width * scale));
                        const int dh = std::max(1, static_cast<int>(img->height * scale));
                        if (!ds->ss_bmp || ds->ss_bmp_src != src || ds->ss_bmp_w != dw || ds->ss_bmp_h != dh) {
                            if (ds->ss_bmp) DeleteObject(ds->ss_bmp);
                            ds->ss_bmp = media::create_dib_scaled(*img, dw, dh, bg_col);
                            ds->ss_bmp_src = src;
                            ds->ss_bmp_w = dw;
                            ds->ss_bmp_h = dh;
                        }
                        if (ds->ss_bmp) {
                            HDC img_dc = CreateCompatibleDC(mem);
                            HGDIOBJ old_i = SelectObject(img_dc, ds->ss_bmp);
                            const int ox = (w - dw) / 2;
                            const int oy = (h - dh) / 2;
                            BitBlt(mem, ox, oy, dw, dh, img_dc, 0, 0, SRCCOPY);
                            HPEN frame = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_3DSHADOW));
                            HGDIOBJ old_p = SelectObject(mem, frame);
                            HGDIOBJ old_b = SelectObject(mem, GetStockObject(NULL_BRUSH));
                            Rectangle(mem, ox - 1, oy - 1, ox + dw + 1, oy + dh + 1);
                            SelectObject(mem, old_b);
                            SelectObject(mem, old_p);
                            DeleteObject(frame);
                            SelectObject(img_dc, old_i);
                            DeleteDC(img_dc);
                        }
                    } else {
                        SetBkMode(mem, TRANSPARENT);
                        SetTextColor(mem, GetSysColor(COLOR_GRAYTEXT));
                        HGDIOBJ old_f = SelectObject(mem, ds->app->ui_font);
                        const std::wstring msg_w = ds->app->media_cache.has_failed(src)
                            ? i18n::tr(IDS_DET_SS_FAILED)
                            : i18n::tr(IDS_DET_SS_LOADING);
                        DrawTextW(mem, msg_w.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                        SelectObject(mem, old_f);
                    }
                }

                BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old_back);
                DeleteObject(back);
                DeleteDC(mem);
                EndPaint(hwnd, &ps);
                return 0;
            }
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        void exclude_opaque_det(HWND parent, HDC hdc) {
            for (HWND ch = GetWindow(parent, GW_CHILD); ch; ch = GetWindow(ch, GW_HWNDNEXT)) {
                if (!IsWindowVisible(ch)) continue;
                wchar_t cls[32]{};
                GetClassNameW(ch, cls, 32);
                const DWORD style = static_cast<DWORD>(GetWindowLongW(ch, GWL_STYLE));
                if (_wcsicmp(cls, L"Static") == 0) continue;
                if (_wcsicmp(cls, L"Button") == 0 && (style & BS_TYPEMASK) == BS_GROUPBOX) continue;
                RECT r{};
                GetWindowRect(ch, &r);
                MapWindowPoints(nullptr, parent, reinterpret_cast<LPPOINT>(&r), 2);
                ExcludeClipRect(hdc, r.left, r.top, r.right, r.bottom);
            }
        }

        LRESULT CALLBACK details_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
            auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            switch (msg) {
            case WM_ERASEBKGND: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                RECT rc{};
                GetClientRect(hwnd, &rc);
                const int saved = SaveDC(hdc);
                exclude_opaque_det(hwnd, hdc);
                FillRect(hdc, &rc, panel_bg_brush());
                RestoreDC(hdc, saved);
                return 1;
            }
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                if (ds && ds->has_row) {
                    const int ix = 12;
                    const int iy = 42;
                    if (ds->icon_bmp) {
                        HDC mem = CreateCompatibleDC(hdc);
                        HGDIOBJ old = SelectObject(mem, ds->icon_bmp);
                        BitBlt(hdc, ix, iy, 64, 64, mem, 0, 0, SRCCOPY);
                        SelectObject(mem, old);
                        DeleteDC(mem);
                    } else if (ds->fallback_icon) {
                        DrawIconEx(hdc, ix + 8, iy + 8, ds->fallback_icon, 48, 48, 0, nullptr, DI_NORMAL);
                    }
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN: {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                HWND ctl = reinterpret_cast<HWND>(lParam);
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, panel_bg_color());
                if (ds && ctl) {
                    const int cid = GetDlgCtrlID(ctl);
                    if (cid == IDC_DET_REPO_LBL || cid == IDC_DET_SUBTITLE || cid == IDC_DET_META_LINE ||
                        cid == IDC_DET_SS_COUNTER) {
                        SetTextColor(hdc, GetSysColor(COLOR_GRAYTEXT));
                    } else if (cid == IDC_DET_STATUS && ds->has_row) {
                        if (!ds->row.compat.compatible) SetTextColor(hdc, RGB(180, 24, 24));
                        else if (ds->row.has_update) SetTextColor(hdc, RGB(0, 70, 180));
                        else if (ds->row.installed) SetTextColor(hdc, RGB(0, 128, 0));
                        else SetTextColor(hdc, GetSysColor(COLOR_GRAYTEXT));
                    }
                }
                return reinterpret_cast<LRESULT>(panel_bg_brush());
            }
            case WM_COMMAND:
                if (ds && ds->app) {
                    AppState& st = *ds->app;
                    switch (LOWORD(wParam)) {
                    case IDC_DET_BACK:
                        catalog_close_details(st);
                        return 0;
                    case IDC_DET_INSTALL:
                        if (ds->has_row) run_install_flow(st, {ds->row.raw});
                        return 0;
                    case IDC_DET_DOWNLOAD:
                        if (ds->has_row) run_download_flow(st, {ds->row.raw});
                        return 0;
                    case IDC_DET_UNINSTALL:
                        if (ds->has_row && ds->row.installed) {
                            if (needs_vista_uac(st)) {
                                prompt_relaunch_elevated(st);
                                return 0;
                            }
                            const auto msg_w = i18n::tr_fmt(
                                IDS_CONFIRM_UNINSTALL,
                                {i18n::utf8_to_wide(ds->row.raw.name),
                                 i18n::utf8_to_wide(st.state_db.get_version(ds->row.pkg_id))});
                            if (MessageBoxW(st.main_hwnd, msg_w.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                                            MB_YESNO | MB_ICONQUESTION) == IDYES) {
                                const auto res = installer::uninstall_package(ds->row.pkg_id, st.state_db);
                                if (!res.ok) {
                                    const auto err = i18n::tr_fmt(
                                        IDS_UNINSTALL_FAIL,
                                        {i18n::utf8_to_wide(ds->row.raw.name), i18n::utf8_to_wide(res.error)});
                                    MessageBoxW(st.main_hwnd, err.c_str(), i18n::tr(IDS_APP_TITLE).c_str(),
                                                MB_ICONERROR | MB_OK);
                                }
                                refresh_all_tabs(st);
                            }
                        }
                        return 0;
                    case IDC_DET_SS_PREV:
                        if (ds->has_row && ds->row.raw.screenshots.size() > 1) {
                            const size_t n = ds->row.raw.screenshots.size();
                            ds->ss_index = (ds->ss_index + n - 1) % n;
                            update_carousel_controls(hwnd, *ds);
                        }
                        return 0;
                    case IDC_DET_SS_NEXT:
                        if (ds->has_row && ds->row.raw.screenshots.size() > 1) {
                            ds->ss_index = (ds->ss_index + 1) % ds->row.raw.screenshots.size();
                            update_carousel_controls(hwnd, *ds);
                        }
                        return 0;
                    case IDC_DET_SS_ZOOM:
                        open_lightbox(*ds);
                        return 0;
                    default:
                        break;
                    }
                }
                break;
            case WM_NCDESTROY:
                if (ds) {
                    if (ds->lightbox && IsWindow(ds->lightbox)) DestroyWindow(ds->lightbox);
                    free_cached_bitmaps(*ds);
                    if (ds->title_font) DeleteObject(ds->title_font);
                    delete ds;
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                }
                return 0;
            default:
                break;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

    } // namespace

    HWND details_view_create(AppState& st, HWND parent) {
        static bool reg = false;
        if (!reg) {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = details_wnd_proc;
            wc.hInstance = st.hinst;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            wc.lpszClassName = kDetailsClass;
            RegisterClassExW(&wc);

            WNDCLASSEXW cc{};
            cc.cbSize = sizeof(cc);
            cc.lpfnWndProc = canvas_proc;
            cc.hInstance = st.hinst;
            cc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            cc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
            cc.lpszClassName = kCanvasClass;
            RegisterClassExW(&cc);
            reg = true;
        }

        auto* ds = new DetailsState();
        ds->app = &st;

        LOGFONTW lf{};
        if (st.bold_font && GetObjectW(st.bold_font, sizeof(lf), &lf) > 0) {
            lf.lfHeight = (lf.lfHeight < 0) ? (lf.lfHeight - 4) : (lf.lfHeight + 4);
            lf.lfWeight = FW_BOLD;
            ds->title_font = CreateFontIndirectW(&lf);
        }

        HWND panel = CreateWindowExW(WS_EX_CONTROLPARENT, kDetailsClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 100, 100,
                                     parent, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_DET_PANEL)), st.hinst,
                                     nullptr);
        if (!panel) {
            if (ds->title_font) DeleteObject(ds->title_font);
            delete ds;
            return nullptr;
        }
        SetWindowLongPtrW(panel, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ds));
        enable_tab_theme(panel);

        auto mk = [&](const wchar_t* cls, DWORD style, DWORD ex, UINT id, HFONT font = nullptr) {
            HWND h = CreateWindowExW(ex, cls, L"", WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, panel,
                                     reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), st.hinst, nullptr);
            apply_font(h, font ? font : st.ui_font);
            return h;
        };

        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DET_BACK);
        mk(L"STATIC", SS_NOPREFIX | SS_CENTERIMAGE | SS_ENDELLIPSIS, 0, IDC_DET_REPO_LBL);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_DET_NAME, ds->title_font ? ds->title_font : st.bold_font);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_DET_SUBTITLE);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_DET_STATUS, st.bold_font);

        mk(L"BUTTON", WS_TABSTOP | BS_DEFPUSHBUTTON, 0, IDC_DET_INSTALL);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DET_DOWNLOAD);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DET_UNINSTALL);

        HWND g_desc = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_DET_DESC_GRP);
        mk(L"STATIC", SS_NOPREFIX, 0, IDC_DET_DESC);
        mk(L"STATIC", SS_NOPREFIX | SS_ENDELLIPSIS, 0, IDC_DET_META_LINE);

        HWND g_ss = mk(L"BUTTON", BS_GROUPBOX, 0, IDC_DET_SS_GRP);
        HWND canvas = CreateWindowExW(WS_EX_CLIENTEDGE, kCanvasClass, L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, panel,
                                      reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_DET_SS_CANVAS)), st.hinst,
                                      nullptr);
        SetWindowLongPtrW(canvas, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ds));
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DET_SS_PREV);
        mk(L"STATIC", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX, 0, IDC_DET_SS_COUNTER);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DET_SS_NEXT);
        mk(L"BUTTON", WS_TABSTOP | BS_PUSHBUTTON, 0, IDC_DET_SS_ZOOM);

        SetWindowPos(g_desc, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        SetWindowPos(g_ss, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);

        st.details_hwnd = panel;
        details_view_retranslate(st);
        return panel;
    }

    void details_view_layout(AppState& st, int w, int h) {
        HWND p = st.details_hwnd;
        if (!p) return;
        auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(p, GWLP_USERDATA));
        const bool has_ss = (ds && ds->has_row && !ds->row.raw.screenshots.empty());
        const bool has_uninst = (ds && ds->has_row && ds->row.installed);

        const int pad = 10;
        const int inner_w = std::max(200, w - 2 * pad);
        const int btn_w = 112;
        const int right_x = w - pad - btn_w;
        const int hdr_text_x = 12 + 64 + 14;
        const int hdr_text_w = std::max(120, right_x - hdr_text_x - 12);

        const int y_hdr = 42;
        const int y_desc = y_hdr + 72;
        const int desc_h = has_ss ? 104 : std::max(120, h - y_desc - pad);
        const int y_ss = y_desc + desc_h + 8;
        const int ss_h = std::max(130, h - y_ss - pad);

        HDWP hdwp = BeginDeferWindowPos(16);
        if (hdwp) {
            constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_BACK), nullptr, pad, 8, 140, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_REPO_LBL), nullptr, pad + 150, 8,
                                  std::max(100, inner_w - 150), 24, flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_NAME), nullptr, hdr_text_x, y_hdr, hdr_text_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SUBTITLE), nullptr, hdr_text_x, y_hdr + 26, hdr_text_w,
                                  18, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_STATUS), nullptr, hdr_text_x, y_hdr + 46, hdr_text_w, 18,
                                  flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_INSTALL), nullptr, right_x, y_hdr, btn_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_DOWNLOAD), nullptr, right_x, y_hdr + 28, btn_w, 24, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_UNINSTALL), nullptr, right_x, y_hdr + 56, btn_w, 22,
                                  flags);

            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_DESC_GRP), nullptr, pad, y_desc, inner_w, desc_h, flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_DESC), nullptr, pad + 12, y_desc + 20, inner_w - 24,
                                  std::max(36, desc_h - 48), flags);
            hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_META_LINE), nullptr, pad + 12, y_desc + desc_h - 24,
                                  inner_w - 24, 18, flags);

            if (has_ss) {
                hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SS_GRP), nullptr, pad, y_ss, inner_w, ss_h, flags);
                const int bar_h = 24;
                const int bar_y = y_ss + ss_h - 10 - bar_h;
                const int canvas_y = y_ss + 20;
                const int canvas_h = std::max(60, bar_y - canvas_y - 8);
                hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SS_CANVAS), nullptr, pad + 12, canvas_y,
                                      inner_w - 24, canvas_h, flags);
                const int nav_w = 78;
                const int zoom_w = 96;
                hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SS_PREV), nullptr, pad + 12, bar_y, nav_w, bar_h,
                                      flags);
                hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SS_NEXT), nullptr, pad + 12 + nav_w + 6, bar_y, nav_w,
                                      bar_h, flags);
                hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SS_ZOOM), nullptr, pad + inner_w - 12 - zoom_w, bar_y,
                                      zoom_w, bar_h, flags);
                const int cnt_x = pad + 12 + 2 * nav_w + 14;
                const int cnt_w = std::max(80, (pad + inner_w - 12 - zoom_w - 8) - cnt_x);
                hdwp = DeferWindowPos(hdwp, GetDlgItem(p, IDC_DET_SS_COUNTER), nullptr, cnt_x, bar_y, cnt_w, bar_h,
                                      flags);
            }
            EndDeferWindowPos(hdwp);
        }

        ShowWindow(GetDlgItem(p, IDC_DET_UNINSTALL), has_uninst ? SW_SHOW : SW_HIDE);
        InvalidateRect(p, nullptr, TRUE);
    }

    void details_view_retranslate(AppState& st) {
        HWND p = st.details_hwnd;
        if (!p) return;
        SetWindowTextW(GetDlgItem(p, IDC_DET_BACK), i18n::tr(IDS_BTN_BACK_CATALOG).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_INSTALL), i18n::tr(IDS_MENU_ACT_INSTALL).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_DOWNLOAD), i18n::tr(IDS_BTN_DOWNLOAD_ONLY).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_UNINSTALL), i18n::tr(IDS_BTN_UNINSTALL).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_DESC_GRP), i18n::tr(IDS_DET_GRP_INFO).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_SS_GRP), i18n::tr(IDS_DET_GRP_SCREENSHOTS).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_SS_PREV), i18n::tr(IDS_DET_SS_PREV).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_SS_NEXT), i18n::tr(IDS_DET_SS_NEXT).c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_SS_ZOOM), i18n::tr(IDS_DET_SS_FULLSIZE).c_str());

        auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(p, GWLP_USERDATA));
        if (ds && ds->has_row) {
            details_view_show(st, ds->row);
        }
    }

    void details_view_show(AppState& st, const CatalogRow& row) {
        HWND p = st.details_hwnd;
        if (!p) return;
        auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(p, GWLP_USERDATA));
        if (!ds) return;

        const bool same_pkg = (ds->has_row && ds->row.key == row.key);
        ds->row = row;
        ds->has_row = true;
        if (!same_pkg) {
            ds->ss_index = 0;
            free_cached_bitmaps(*ds);
        }

        const model::Package& eff = row.resolved.effective;
        std::wstring repo_lbl = L"Repository: " + i18n::utf8_to_wide(row.repo_id) + L"   |   ID: " +
            i18n::utf8_to_wide(row.pkg_id);
        SetWindowTextW(GetDlgItem(p, IDC_DET_REPO_LBL), repo_lbl.c_str());
        SetWindowTextW(GetDlgItem(p, IDC_DET_NAME), i18n::utf8_to_wide(eff.name).c_str());

        std::wstring sub;
        if (!eff.version.empty()) sub += L"Version " + i18n::utf8_to_wide(eff.version);
        sub += L"   |   Arch: " + i18n::utf8_to_wide(model::arch_to_string(row.resolved.selected_arch));
        sub += L"   |   Type: " + i18n::utf8_to_wide(model::package_type_to_string(eff.type));
        SetWindowTextW(GetDlgItem(p, IDC_DET_SUBTITLE), sub.c_str());

        std::wstring status_w;
        if (!row.compat.compatible) {
            status_w = L"! " + i18n::tr(IDS_STATUS_INCOMPAT);
            if (!row.compat.reasons.empty()) {
                status_w += L": " + i18n::utf8_to_wide(row.compat.reasons.front());
            }
        } else if (row.has_update) {
            status_w = i18n::tr(IDS_STATUS_UPDATE) + L" (" + i18n::utf8_to_wide(st.state_db.get_version(row.pkg_id)) +
                L" -> " + i18n::utf8_to_wide(eff.version) + L")";
        } else if (row.installed) {
            status_w = i18n::tr(IDS_STATUS_INSTALLED) + L" (v" +
                i18n::utf8_to_wide(st.state_db.get_version(row.pkg_id)) + L")";
        } else {
            status_w = i18n::tr(IDS_STATUS_READY_PKG);
        }
        SetWindowTextW(GetDlgItem(p, IDC_DET_STATUS), status_w.c_str());

        SetWindowTextW(GetDlgItem(p, IDC_DET_DESC),
                       eff.description.empty() ? i18n::tr(IDS_DETAILS_NONE).c_str()
                                               : i18n::utf8_to_wide(eff.description).c_str());

        std::wstring meta;
        if (!eff.requires_sys.min_oca.empty()) {
            if (eff.requires_sys.min_oca == "installed" || eff.requires_sys.min_oca == "any") {
                meta += L"OCA required";
            } else {
                meta += L"OCA >= " + i18n::utf8_to_wide(eff.requires_sys.min_oca);
            }
        }
        if (eff.requires_sys.min_cpu != model::CpuLevel::Auto) {
            if (!meta.empty()) meta += L" | ";
            meta += L"CPU >= " + i18n::utf8_to_wide(model::cpu_to_display_string(eff.requires_sys.min_cpu));
        }
        if (!eff.deps.empty()) {
            if (!meta.empty()) meta += L" | ";
            meta += L"Deps: ";
            for (size_t i = 0; i < eff.deps.size(); ++i) {
                if (i > 0) meta += L", ";
                meta += i18n::utf8_to_wide(eff.deps[i].id);
            }
        }
        if (!eff.oca.spoof.empty() || eff.oca.wined3d || !eff.oca.layers.empty()) {
            if (!meta.empty()) meta += L" | ";
            meta += L"OCA: ";
            bool first = true;
            if (!eff.oca.spoof.empty()) {
                meta += i18n::utf8_to_wide(eff.oca.spoof);
                first = false;
            }
            if (eff.oca.wined3d) {
                if (!first) meta += L" + ";
                meta += L"WineD3D";
                first = false;
            }
            if (!eff.oca.layers.empty()) {
                if (!first) meta += L" + ";
                meta += L"Layers";
            }
        }
        SetWindowTextW(GetDlgItem(p, IDC_DET_META_LINE), meta.c_str());
        set_button_shield(GetDlgItem(p, IDC_DET_INSTALL), needs_vista_uac(st));

        rebuild_icon_bitmap(*ds);
        update_carousel_controls(p, *ds);

        RECT rc{};
        GetClientRect(st.pages[kTabCatalog], &rc);
        SetWindowPos(p, HWND_TOP, 0, 0, rc.right, rc.bottom, SWP_NOACTIVATE);
        details_view_layout(st, rc.right, rc.bottom);
    }

    void details_view_on_media_ready(AppState& st, const std::string& source) {
        HWND p = st.details_hwnd;
        if (!p) return;
        auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(p, GWLP_USERDATA));
        if (!ds || !ds->has_row) return;

        if (!ds->row.raw.icon.empty() && ds->row.raw.icon == source) {
            rebuild_icon_bitmap(*ds);
            RECT r{12, 42, 76, 106};
            InvalidateRect(p, &r, TRUE);
        }
        if (ds->ss_index < ds->row.raw.screenshots.size() && ds->row.raw.screenshots[ds->ss_index] == source) {
            update_carousel_controls(p, *ds);
        }
    }

    bool details_view_handle_escape(AppState& st) {
        if (!st.details_hwnd) return false;
        auto* ds = reinterpret_cast<DetailsState*>(GetWindowLongPtrW(st.details_hwnd, GWLP_USERDATA));
        if (ds && ds->lightbox && IsWindow(ds->lightbox)) {
            DestroyWindow(ds->lightbox);
            return true;
        }
        if (st.details_open) {
            catalog_close_details(st);
            return true;
        }
        return false;
    }

} // namespace ocapps::gui
#endif
