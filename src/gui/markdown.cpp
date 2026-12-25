#ifdef _WIN32
#include "ocapps/gui/markdown.hpp"

#include <richedit.h>
#include <shellapi.h>
#include <algorithm>
#include <cwctype>
#include <string>
#include "ocapps/gui/win32_util.hpp"

namespace ocapps::gui::markdown {

    namespace {

        HMODULE g_richedit = nullptr;

        std::wstring ui_face_name() {
            NONCLIENTMETRICSW ncm{};
            ncm.cbSize = sizeof(ncm);
            if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0) && ncm.lfMessageFont.lfFaceName[0]) {
                return ncm.lfMessageFont.lfFaceName;
            }
            return L"Tahoma";
        }

        CHARFORMAT2W make_cf(const std::wstring& face, LONG height_twips, DWORD effects, COLORREF color) {
            CHARFORMAT2W cf{};
            cf.cbSize = sizeof(cf);
            cf.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD | CFM_ITALIC | CFM_COLOR;
            cf.yHeight = height_twips;
            cf.dwEffects = effects;
            cf.crTextColor = color;
            wcsncpy(cf.szFaceName, face.c_str(), LF_FACESIZE - 1);
            return cf;
        }

        void append_span(HWND re, const std::wstring& text, const CHARFORMAT2W& cf) {
            if (text.empty()) return;
            const LRESULT len = SendMessageW(re, WM_GETTEXTLENGTH, 0, 0);
            SendMessageW(re, EM_SETSEL, len, len);
            SendMessageW(re, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
            SendMessageW(re, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
        }

        void set_para(HWND re, LONG start_indent, LONG offset, LONG space_after) {
            PARAFORMAT2 pf{};
            pf.cbSize = sizeof(pf);
            pf.dwMask = PFM_STARTINDENT | PFM_OFFSET | PFM_SPACEAFTER;
            pf.dxStartIndent = start_indent;
            pf.dxOffset = offset;
            pf.dySpaceAfter = space_after;
            SendMessageW(re, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&pf));
        }

        void append_inline(HWND re, std::wstring_view line, const CHARFORMAT2W& normal, const CHARFORMAT2W& bold,
                           const CHARFORMAT2W& italic, const CHARFORMAT2W& code) {
            std::wstring buf;
            auto flush = [&]() {
                if (!buf.empty()) {
                    append_span(re, buf, normal);
                    buf.clear();
                }
            };

            size_t i = 0;
            while (i < line.size()) {
                if (line[i] == L'`') {
                    const size_t end = line.find(L'`', i + 1);
                    if (end != std::wstring_view::npos && end > i + 1) {
                        flush();
                        append_span(re, std::wstring(line.substr(i + 1, end - i - 1)), code);
                        i = end + 1;
                        continue;
                    }
                }
                if (i + 1 < line.size() && line[i] == L'*' && line[i + 1] == L'*') {
                    const size_t end = line.find(L"**", i + 2);
                    if (end != std::wstring_view::npos && end > i + 2) {
                        flush();
                        append_span(re, std::wstring(line.substr(i + 2, end - i - 2)), bold);
                        i = end + 2;
                        continue;
                    }
                }
                if (line[i] == L'*' && (i + 1 < line.size() && line[i + 1] != L' ')) {
                    const size_t end = line.find(L'*', i + 1);
                    if (end != std::wstring_view::npos && end > i + 1) {
                        flush();
                        append_span(re, std::wstring(line.substr(i + 1, end - i - 1)), italic);
                        i = end + 1;
                        continue;
                    }
                }
                if (line[i] == L'_' && (i == 0 || !std::iswalnum(line[i - 1])) &&
                    (i + 1 < line.size() && line[i + 1] != L' ')) {
                    const size_t end = line.find(L'_', i + 1);
                    if (end != std::wstring_view::npos && end > i + 1 &&
                        (end + 1 == line.size() || !std::iswalnum(line[end + 1]))) {
                        flush();
                        append_span(re, std::wstring(line.substr(i + 1, end - i - 1)), italic);
                        i = end + 1;
                        continue;
                    }
                }
                if (line[i] == L'[') {
                    const size_t rb = line.find(L']', i + 1);
                    if (rb != std::wstring_view::npos && rb + 1 < line.size() && line[rb + 1] == L'(') {
                        const size_t rp = line.find(L')', rb + 2);
                        if (rp != std::wstring_view::npos) {
                            flush();
                            const std::wstring_view lbl = line.substr(i + 1, rb - i - 1);
                            const std::wstring_view url = line.substr(rb + 2, rp - rb - 2);
                            if (lbl == url) {
                                append_span(re, std::wstring(url), normal);
                            } else {
                                append_span(re, std::wstring(lbl) + L" (" + std::wstring(url) + L")", normal);
                            }
                            i = rp + 1;
                            continue;
                        }
                    }
                }
                buf.push_back(line[i++]);
            }
            flush();
        }

        bool is_section_heading(std::wstring_view s) {
            if (s.size() < 4 || s.size() > 48 || s.back() != L':') return false;
            return s.find(L"http") == std::wstring_view::npos;
        }

        std::wstring_view trim_sv(std::wstring_view s) {
            while (!s.empty() && (s.front() == L' ' || s.front() == L'\t' || s.front() == L'\r')) s.remove_prefix(1);
            while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'\r')) s.remove_suffix(1);
            return s;
        }

        bool contains_ci(std::wstring_view hay, std::wstring_view needle) {
            if (needle.empty() || hay.size() < needle.size()) return false;
            for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
                bool ok = true;
                for (size_t j = 0; j < needle.size(); ++j) {
                    if (std::towlower(hay[i + j]) != std::towlower(needle[j])) {
                        ok = false;
                        break;
                    }
                }
                if (ok) return true;
            }
            return false;
        }

    } // namespace

    bool ensure_loaded() {
        if (!g_richedit) {
            g_richedit = LoadLibraryW(L"riched20.dll");
        }
        return g_richedit != nullptr;
    }

    HWND create_view(HWND parent, HINSTANCE hinst, UINT id) {
        const wchar_t* cls = ensure_loaded() ? L"RichEdit20W" : L"EDIT";
        HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, cls, L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY |
                                     ES_AUTOVSCROLL,
                                 0, 0, 10, 10, parent, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), hinst,
                                 nullptr);
        if (h && g_richedit) {
            SendMessageW(h, EM_SETEVENTMASK, 0, ENM_LINK);
            SendMessageW(h, EM_AUTOURLDETECT, TRUE, 0);
            SendMessageW(h, EM_SETBKGNDCOLOR, 0, GetSysColor(COLOR_WINDOW));
            SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(8, 8));
        }
        return h;
    }

    void set_document(HWND re, std::wstring_view title, std::wstring_view md, std::wstring_view footer_url) {
        if (!re) return;
        if (!g_richedit) {
            std::wstring plain;
            if (!title.empty()) {
                plain += std::wstring(title) + L"\r\n\r\n";
            }
            plain += std::wstring(md);
            if (!footer_url.empty()) {
                plain += L"\r\n\r\n" + std::wstring(footer_url);
            }
            SetWindowTextW(re, plain.c_str());
            return;
        }

        const std::wstring face = ui_face_name();
        const COLORREF text_col = GetSysColor(COLOR_WINDOWTEXT);
        const CHARFORMAT2W cf_title = make_cf(face, 220, CFE_BOLD, RGB(16, 53, 120));
        const CHARFORMAT2W cf_h2 = make_cf(face, 190, CFE_BOLD, RGB(16, 53, 120));
        const CHARFORMAT2W cf_warn_h2 = make_cf(face, 190, CFE_BOLD, RGB(165, 36, 20));
        const CHARFORMAT2W cf_norm = make_cf(face, 170, 0, text_col);
        const CHARFORMAT2W cf_bold = make_cf(face, 170, CFE_BOLD, text_col);
        const CHARFORMAT2W cf_ital = make_cf(face, 170, CFE_ITALIC, text_col);
        const CHARFORMAT2W cf_code = make_cf(L"Courier New", 165, 0, RGB(24, 64, 128));

        SendMessageW(re, WM_SETREDRAW, FALSE, 0);
        SetWindowTextW(re, L"");

        if (!title.empty()) {
            set_para(re, 0, 0, 100);
            append_span(re, std::wstring(title) + L"\r\n", cf_title);
        }

        size_t pos = 0;
        bool prev_blank = true;
        while (pos < md.size()) {
            size_t nl = md.find(L'\n', pos);
            if (nl == std::wstring_view::npos) nl = md.size();
            std::wstring_view raw_line = md.substr(pos, nl - pos);
            pos = (nl < md.size()) ? (nl + 1) : md.size();
            std::wstring_view line = trim_sv(raw_line);

            if (line.empty()) {
                if (!prev_blank) {
                    set_para(re, 0, 0, 60);
                    append_span(re, L"\r\n", cf_norm);
                    prev_blank = true;
                }
                continue;
            }
            prev_blank = false;

            if (line[0] == L'#') {
                size_t hashes = 0;
                while (hashes < line.size() && line[hashes] == L'#') ++hashes;
                std::wstring_view hdr = trim_sv(line.substr(hashes));
                set_para(re, 0, 0, 80);
                const bool is_issue = contains_ci(hdr, L"issue") || contains_ci(hdr, L"warning") ||
                    contains_ci(hdr, L"known");
                append_span(re, std::wstring(hdr) + L"\r\n", is_issue ? cf_warn_h2 : cf_h2);
                continue;
            }

            if (is_section_heading(line)) {
                set_para(re, 0, 0, 70);
                const bool is_issue = contains_ci(line, L"issue") || contains_ci(line, L"warning") ||
                    contains_ci(line, L"known");
                append_span(re, std::wstring(line) + L"\r\n", is_issue ? cf_warn_h2 : cf_h2);
                continue;
            }

            if (line.size() >= 2 && (line[0] == L'-' || line[0] == L'*') && line[1] == L' ') {
                set_para(re, 260, -180, 50);
                append_span(re, L"\x2022  ", cf_bold);
                append_inline(re, trim_sv(line.substr(2)), cf_norm, cf_bold, cf_ital, cf_code);
                append_span(re, L"\r\n", cf_norm);
                continue;
            }

            set_para(re, 0, 0, 70);
            append_inline(re, line, cf_norm, cf_bold, cf_ital, cf_code);
            append_span(re, L"\r\n", cf_norm);
        }

        if (!footer_url.empty()) {
            set_para(re, 0, 0, 40);
            append_span(re, L"\r\n", cf_norm);
            append_span(re, std::wstring(footer_url), cf_norm);
        }

        SendMessageW(re, EM_SETSEL, 0, 0);
        SendMessageW(re, EM_SCROLLCARET, 0, 0);
        SendMessageW(re, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(re, nullptr, TRUE);
    }

    bool handle_notify(HWND owner, NMHDR* hdr) {
        if (!hdr || hdr->code != EN_LINK) return false;
        const auto* link = reinterpret_cast<const ENLINK*>(hdr);
        if (link->msg != WM_LBUTTONDOWN) return false;

        const LONG len = link->chrg.cpMax - link->chrg.cpMin;
        if (len <= 0 || len > 1024) return true;
        std::wstring url(static_cast<size_t>(len) + 1, L'\0');
        TEXTRANGEW tr{};
        tr.chrg = link->chrg;
        tr.lpstrText = url.data();
        SendMessageW(hdr->hwndFrom, EM_GETTEXTRANGE, 0, reinterpret_cast<LPARAM>(&tr));
        url.resize(wcslen(url.c_str()));
        if (win32::is_safe_http_url_w(url)) {
            ShellExecuteW(owner, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        return true;
    }

} // namespace ocapps::gui::markdown
#endif
