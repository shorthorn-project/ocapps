#pragma once

#ifdef _WIN32
#include <windows.h>
#include <commctrl.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "ocapps/core/icon_extract.hpp"
#include "ocapps/core/inspect.hpp"
#include "ocapps/core/model.hpp"
#include "ocapps/core/net.hpp"
#include "ocapps/core/pe.hpp"
#include "ocapps/gui/win32_util.hpp"

namespace ocapps::repo_gui {

    constexpr UINT WM_APP_FETCH_PROGRESS = WM_APP + 10;
    constexpr UINT WM_APP_FETCH_DONE     = WM_APP + 11;
    constexpr UINT WM_APP_INSPECT_DONE   = WM_APP + 12;
    constexpr UINT WM_APP_VERIFY_ROW     = WM_APP + 13;
    constexpr UINT WM_APP_VERIFY_DONE    = WM_APP + 14;
    constexpr UINT WM_APP_OCA_LATEST_DONE = WM_APP + 15;

    enum ControlId : int {
        IDC_MAIN_TAB = 1001,
        IDC_STATUS_BAR = 1002,

        IDC_PKG_FILTER = 1101,
        IDC_PKG_TREE = 1102,
        IDC_PKG_BTN_ADD_CAT = 1103,
        IDC_PKG_BTN_ADD_PKG = 1104,
        IDC_PKG_BTN_DEL = 1105,

        IDC_PKG_GRP_IDENT = 1110,
        IDC_PKG_ICON_BOX = 1111,
        IDC_PKG_BTN_EXTRACT_ICON = 1112,
        IDC_PKG_BTN_CLEAR_ICON = 1113,
        IDC_PKG_LBL_ID = 1114,
        IDC_PKG_EDIT_ID = 1115,
        IDC_PKG_LBL_VER = 1116,
        IDC_PKG_EDIT_VER = 1117,
        IDC_PKG_LBL_NAME = 1118,
        IDC_PKG_EDIT_NAME = 1119,
        IDC_PKG_LBL_CAT = 1120,
        IDC_PKG_CMB_CAT = 1121,
        IDC_PKG_LBL_DESC = 1122,
        IDC_PKG_EDIT_DESC = 1123,

        IDC_PKG_SUBTAB = 1130,

        IDC_BLD_RAD_ANY = 1140,
        IDC_BLD_RAD_MULTI = 1141,
        IDC_BLD_BTN_X64 = 1142,
        IDC_BLD_BTN_X86 = 1143,
        IDC_BLD_BTN_ADD_ARCH = 1144,
        IDC_BLD_BTN_REM_ARCH = 1145,
        IDC_BLD_DROP_LBL = 1146,
        IDC_BLD_BTN_BROWSE = 1147,
        IDC_BLD_LBL_URL = 1148,
        IDC_BLD_EDIT_URL = 1149,
        IDC_BLD_BTN_FETCH = 1150,
        IDC_BLD_LBL_SHA = 1151,
        IDC_BLD_EDIT_SHA = 1152,
        IDC_BLD_BTN_HASH = 1153,
        IDC_BLD_LBL_TYPE = 1154,
        IDC_BLD_CMB_TYPE = 1155,
        IDC_BLD_LBL_DETECTED = 1156,
        IDC_BLD_LBL_OPTS = 1157,
        IDC_BLD_EDIT_OPTS = 1158,
        IDC_BLD_LBL_CPU = 1159,
        IDC_BLD_CMB_CPU = 1160,
        IDC_BLD_LBL_INSTDIR = 1161,
        IDC_BLD_EDIT_INSTDIR = 1162,
        IDC_BLD_LBL_DREG = 1163,
        IDC_BLD_EDIT_DREG = 1164,
        IDC_BLD_LBL_DFILE = 1165,
        IDC_BLD_EDIT_DFILE = 1166,
        IDC_BLD_CHK_REBOOT = 1167,

        IDC_DEP_LBL_MIN_OCA = 1180,
        IDC_DEP_CMB_MIN_OCA = 1181,
        IDC_DEP_BTN_LATEST = 1182,
        IDC_DEP_LBL_REQ = 1183,
        IDC_DEP_LIST_REQ = 1184,
        IDC_DEP_BTN_REQ_ADD = 1185,
        IDC_DEP_BTN_REQ_REM = 1186,
        IDC_DEP_LBL_OPT = 1187,
        IDC_DEP_LIST_OPT = 1188,
        IDC_DEP_BTN_OPT_ADD = 1189,
        IDC_DEP_BTN_OPT_REM = 1190,

        IDC_OCA_LBL_ISPOOF = 1191,
        IDC_OCA_CMB_ISPOOF = 1192,
        IDC_OCA_LBL_RSPOOF = 1193,
        IDC_OCA_CMB_RSPOOF = 1194,
        IDC_OCA_CHK_WINED3D = 1195,
        IDC_OCA_LBL_LAYERS = 1196,
        IDC_OCA_LIST_LAYERS = 1197,
        IDC_OCA_CMB_LAYER = 1198,
        IDC_OCA_BTN_LAYER_ADD = 1199,
        IDC_OCA_BTN_LAYER_REM = 1200,
        IDC_OCA_LBL_TARGETS = 1201,
        IDC_OCA_LIST_TARGETS = 1202,
        IDC_OCA_BTN_TGT_ADD = 1203,
        IDC_OCA_BTN_TGT_BROWSE = 1204,
        IDC_OCA_BTN_TGT_REM = 1205,
        IDC_OCA_LBL_TGT_HINT = 1206,

        IDC_SS_LIST = 1210,
        IDC_SS_PREVIEW = 1211,
        IDC_SS_BTN_ADD_FILE = 1212,
        IDC_SS_BTN_ADD_URL = 1213,
        IDC_SS_BTN_UP = 1214,
        IDC_SS_BTN_DOWN = 1215,
        IDC_SS_BTN_REMOVE = 1216,
        IDC_SS_BTN_TOML = 1217,

        IDC_PKG_BTN_REVERT = 1230,
        IDC_PKG_BTN_SAVE = 1231,

        IDC_INSP_LBL_PATH = 1301,
        IDC_INSP_EDIT_PATH = 1302,
        IDC_INSP_BTN_BROWSE = 1303,
        IDC_INSP_BTN_RUN = 1304,
        IDC_INSP_LBL_TIP = 1305,
        IDC_INSP_GRP_SUM = 1306,
        IDC_INSP_ICON_BOX = 1307,
        IDC_INSP_BTN_SAVE_PNG = 1308,
        IDC_INSP_LBL_DIM = 1309,
        IDC_INSP_LBL_K_PE = 1310,
        IDC_INSP_LBL_V_PE = 1311,
        IDC_INSP_LBL_K_ARCH = 1312,
        IDC_INSP_LBL_V_ARCH = 1313,
        IDC_INSP_LBL_K_INST = 1314,
        IDC_INSP_LBL_V_INST = 1315,
        IDC_INSP_LBL_K_ARGS = 1316,
        IDC_INSP_LBL_V_ARGS = 1317,
        IDC_INSP_LBL_K_MCPU = 1318,
        IDC_INSP_LBL_V_MCPU = 1319,
        IDC_INSP_LBL_K_XCPU = 1320,
        IDC_INSP_LBL_V_XCPU = 1321,
        IDC_INSP_LBL_K_CPUID = 1322,
        IDC_INSP_LBL_V_CPUID = 1323,
        IDC_INSP_LBL_K_SHA = 1324,
        IDC_INSP_EDIT_V_SHA = 1325,
        IDC_INSP_BTN_COPY_SHA = 1326,
        IDC_INSP_GRP_IMP = 1327,
        IDC_INSP_LBL_K_DEPS = 1328,
        IDC_INSP_LBL_V_DEPS = 1329,
        IDC_INSP_LIST_DLL = 1330,
        IDC_INSP_BTN_CREATE = 1331,

        IDC_REPO_GRP_META = 1401,
        IDC_REPO_LBL_NAME = 1402,
        IDC_REPO_EDIT_NAME = 1403,
        IDC_REPO_LBL_AUTHOR = 1404,
        IDC_REPO_EDIT_AUTHOR = 1405,
        IDC_REPO_LBL_REV = 1406,
        IDC_REPO_EDIT_REV = 1407,
        IDC_REPO_LBL_DIR = 1408,
        IDC_REPO_EDIT_DIR = 1409,
        IDC_REPO_BTN_OPEN_DIR = 1410,
        IDC_REPO_BTN_SAVE_META = 1411,
        IDC_REPO_BTN_REINDEX = 1412,
        IDC_REPO_GRP_CATS = 1413,
        IDC_REPO_LIST_CATS = 1414,
        IDC_REPO_BTN_ADD_CAT = 1415,
        IDC_REPO_BTN_REN_CAT = 1416,
        IDC_REPO_BTN_DEL_CAT = 1417,
        IDC_REPO_BTN_VIEW_TOML = 1418,
        IDC_REPO_GRP_URL = 1419,
        IDC_REPO_BTN_VERIFY = 1420,
        IDC_REPO_PROG_VERIFY = 1421,
        IDC_REPO_LBL_VERIFY = 1422,
        IDC_REPO_LIST_URLS = 1423
    };

    struct FetchResultMsg {
        uint64_t gen = 0;
        std::string target_cat;
        std::string target_pkg;
        model::Arch target_arch = model::Arch::X64;
        bool ok = false;
        bool cancelled = false;
        std::string url;
        std::string filename;
        int64_t file_size = -1;
        std::string sha256;
        std::string error;
        pe::InstallerType installer_type = pe::InstallerType::UNKNOWN;
        inspect::BinaryReport report;
        icon_extract::RgbaBitmap icon;
        bool has_icon = false;
    };

    struct OcaVersionEntry {
        std::string version;
        bool is_canary = false;
    };

    struct OcaLatestMsg {
        uint64_t gen = 0;
        std::string target_cat;
        std::string target_pkg;
        bool ok = false;
        bool select_latest = false;
        std::string latest_stable;
        std::vector<OcaVersionEntry> versions;
    };

    struct InspectResultMsg {
        uint64_t gen = 0;
        std::filesystem::path path;
        std::string sha256;
        inspect::BinaryReport report;
        icon_extract::RgbaBitmap icon;
        bool has_icon = false;
    };

    struct UrlVerifyRow {
        std::string pkg_id;
        std::string pkg_name;
        std::string arch;
        std::string url;
        bool ok = false;
        bool checked = false;
        long http_code = 0;
        int64_t size_bytes = -1;
        std::string status_text;
    };

    struct RepoGuiSettings {
        LANGID language = 0;
        bool auto_extract_icon = true;
        int tree_width = 240;
        std::vector<std::wstring> recent_repos;
    };

    struct RepoApp {
        HINSTANCE instance = nullptr;
        HWND hwnd = nullptr;
        HWND tab_ctrl = nullptr;
        HWND status_bar = nullptr;
        HFONT font = nullptr;
        HFONT font_bold = nullptr;
        HFONT font_mono = nullptr;
        HACCEL accel = nullptr;
        int active_tab = 0;

        RepoGuiSettings settings;
        std::filesystem::path ini_path;

        bool repo_loaded = false;
        std::filesystem::path repo_dir;
        model::RepoIndex index;
        std::vector<model::Category> categories;

        HWND page_packages = nullptr;
        HWND page_inspector = nullptr;
        HWND page_repository = nullptr;

        HIMAGELIST tree_icons = nullptr;
        int img_folder = 0;
        int img_pkg_default = 1;
        std::unordered_map<std::string, int> tree_icon_cache;
        std::wstring last_filter_text;
        int splitter_x = 248;
        int splitter_top = 8;
        int splitter_bot = 400;
        bool dragging_splitter = false;
        std::string sel_cat_id;
        std::string sel_pkg_id;
        bool has_edit_pkg = false;
        model::Package edit_pkg;
        std::string edit_orig_cat;
        std::string edit_orig_id;
        int edit_subtab = 0;
        model::Arch active_arch = model::Arch::X64;
        bool pkg_dirty = false;
        bool syncing_ui = false;
        HBITMAP pkg_icon_bmp = nullptr;
        HBITMAP ss_preview_bmp = nullptr;
        std::wstring detected_inst_text;
        std::wstring loaded_source_text;

        std::atomic<bool> fetch_running{false};
        std::atomic<bool> fetch_cancel{false};
        uint64_t fetch_gen = 0;
        std::thread fetch_thread;

        std::atomic<bool> oca_latest_running{false};
        std::atomic<bool> oca_latest_cancel{false};
        uint64_t oca_latest_gen = 0;
        bool oca_select_latest_pending = false;
        std::string oca_pending_cat;
        std::string oca_pending_pkg;
        std::thread oca_latest_thread;
        std::vector<OcaVersionEntry> oca_versions;

        std::filesystem::path insp_path;
        InspectResultMsg insp_last;
        bool insp_has_result = false;
        HBITMAP insp_icon_bmp = nullptr;
        std::atomic<bool> insp_running{false};
        uint64_t insp_gen = 0;
        std::thread insp_thread;

        std::vector<UrlVerifyRow> verify_rows;
        std::atomic<bool> verify_running{false};
        std::atomic<bool> verify_cancel{false};
        uint64_t verify_gen = 0;
        std::thread verify_thread;
        int verify_done_count = 0;
        int verify_broken_count = 0;

        void cancel_all_workers();
        void reset_tree_icon_cache();

        void load_settings();
        void save_settings();
        void add_recent_repo(const std::filesystem::path& dir);

        bool open_repo(const std::filesystem::path& dir);
        bool init_new_repo(const std::filesystem::path& dir, const std::string& name, const std::string& author);
        bool reindex_repo(bool force_bump);
        bool save_category_and_reindex(size_t cat_idx);
        model::Category* find_category(const std::string& cat_id);
        int find_category_index(const std::string& cat_id) const;
        model::Package* find_package(const std::string& cat_id, const std::string& pkg_id);

        void rebuild_menu();
        void refresh_all_texts();
        void update_title();
        void update_status_bar(const std::wstring& left_msg = {});
        void layout();
        void switch_tab(int idx);
    };

    HBITMAP create_checker_dib(const icon_extract::RgbaBitmap& bmp, int dst_w, int dst_h, bool checkerboard,
                               COLORREF bg_color);
    HICON create_hicon_from_rgba(const icon_extract::RgbaBitmap& bmp, int size);
    std::wstring format_bytes_human(int64_t bytes);
    std::string trim_copy(std::string_view s);
    bool is_valid_id(std::string_view id);
    std::string join_csv(const std::vector<std::string>& items);
    void pull_ui_into_edit_pkg(RepoApp& app);

    bool browse_folder_dialog(HWND owner, const std::wstring& title, std::filesystem::path& out);
    bool open_file_dialog(HWND owner, const wchar_t* filter, std::filesystem::path& out);
    bool save_file_dialog(HWND owner, const wchar_t* filter, const wchar_t* def_ext, const std::wstring& def_name,
                          std::filesystem::path& out);
    bool prompt_two_fields_dialog(HWND owner, const std::wstring& title, const std::wstring& lbl1,
                                  const std::wstring& lbl2, std::wstring& val1, std::wstring& val2,
                                  bool second_optional = false);
    bool prompt_one_field_dialog(HWND owner, const std::wstring& title, const std::wstring& lbl, std::wstring& val);
    bool prompt_dep_dialog(HWND owner, const std::vector<std::string>& known_ids, model::DepSpec& spec);
    void show_toml_preview_dialog(HWND owner, const std::wstring& title, const std::string& text);

    void create_packages_tab(RepoApp& app);
    void layout_packages_tab(RepoApp& app, int w, int h);
    void refresh_packages_texts(RepoApp& app);
    void refresh_packages_tree(RepoApp& app);
    void load_package_into_editor(RepoApp& app, const std::string& cat_id, const std::string& pkg_id);
    bool maybe_confirm_unsaved_pkg(RepoApp& app);
    bool save_current_package(RepoApp& app);
    void start_fetch_url(RepoApp& app);
    void apply_local_file_to_editor(RepoApp& app, const std::filesystem::path& file, bool icon_only);
    void apply_inspector_to_package(RepoApp& app, const InspectResultMsg& res);
    void handle_packages_drop(RepoApp& app, const std::filesystem::path& path, POINT screen_pt);
    void handle_packages_command(RepoApp& app, WORD id, WORD code, HWND ctrl);
    LRESULT handle_packages_notify(RepoApp& app, NMHDR* nm);
    void handle_packages_async(RepoApp& app, UINT msg, WPARAM wp, LPARAM lp);

    void create_inspector_tab(RepoApp& app);
    void layout_inspector_tab(RepoApp& app, int w, int h);
    void refresh_inspector_texts(RepoApp& app);
    void start_inspect_path(RepoApp& app, const std::filesystem::path& path);
    void handle_inspector_command(RepoApp& app, WORD id, WORD code);
    void handle_inspector_async(RepoApp& app, UINT msg, WPARAM wp, LPARAM lp);

    void create_repository_tab(RepoApp& app);
    void layout_repository_tab(RepoApp& app, int w, int h);
    void refresh_repository_texts(RepoApp& app);
    void refresh_repository_view(RepoApp& app);
    void start_verify_urls(RepoApp& app);
    void handle_repository_command(RepoApp& app, WORD id, WORD code);
    LRESULT handle_repository_notify(RepoApp& app, NMHDR* nm);
    void handle_repository_async(RepoApp& app, UINT msg, WPARAM wp, LPARAM lp);

} // namespace ocapps::repo_gui
#endif
