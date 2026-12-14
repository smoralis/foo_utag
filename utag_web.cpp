#include "utag_radio.h"
#include "utag_theme.h"

#include <wrl.h>
#include <WebView2.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

// The static WebView2 loader uses the registry and event tracing functions of advapi32.
#pragma comment(lib, "advapi32.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

// -----------------------------------------------------------------------------
// The Web tab: a web browser (Microsoft Edge WebView2) in the Search window and the Search
// panel, for browsing station directories that have no tab of their own.
//
// Two ways to turn what is on a page into a .utag file, both from the right-click menu
// of the page:
//
//   "Create utag from this link"
//       The address under the pointer: a link, or the source of an audio / video element.
//       A stream address is used as it is; a playlist (.pls, .m3u, .asx) is downloaded and
//       its first stream is used. The link's text names the station.
//
//   "Create utag from the stream that is playing"
//       The browser's network traffic is watched: the last audio stream the page opened
//       (an audio content type, or ICY headers) is remembered together with what the
//       server said about it (icy-name, icy-genre, icy-br, icy-url) and the content type.
//       The same action is on the button at the bottom of the tab.
//
// The file is made in the default utag folder and added to the Web playlist (see
// Preferences), like the other tabs do.
// -----------------------------------------------------------------------------

namespace
{
    constexpr int kIdWebBack = 1901;
    constexpr int kIdWebForward = 1902;
    constexpr int kIdWebReload = 1903;
    constexpr int kIdWebAddress = 1904;
    constexpr int kIdWebGo = 1905;
    constexpr int kIdWebCreate = 1906;
    constexpr int kIdWebStatus = 1907;
    constexpr int kIdWebSave = 1908;
    constexpr int kIdWebRemove = 1909;
    constexpr int kIdWebSaved = 1910;
    constexpr int kIdWebSavedLabel = 1911;
    constexpr int kIdWebMute = 1912;

    // Posted to the tab when a menu item was chosen (the work is not done inside the
    // browser's own event).
    constexpr UINT WM_WEB_CREATE = WM_APP + 0x1C5;

    // Timers of the tab. The browser is started a moment after the tab is made (while
    // foobar2000 starts the window may not be shown or sized yet), started again when it
    // failed, and its visibility and size are re-checked for a while after it started.
    constexpr UINT_PTR kTimerStart = 1;
    constexpr UINT_PTR kTimerRetry = 2;
    constexpr UINT_PTR kTimerSync = 3;
    constexpr UINT_PTR kTimerNavRetry = 4;
    constexpr UINT kStartDelayMs = 200;
    constexpr UINT kSyncIntervalMs = 500;
    constexpr int kSyncTicks = 40;      // 20 seconds
    constexpr int kMaxStartAttempts = 5;
    constexpr int kMaxNavRetries = 3;

    // The area of the tab the browser fills, in dialog units from the top / bottom.
    constexpr int kBrowserTop = 40;
    constexpr int kBrowserBottomMargin = 22;

    // ---- text helpers --------------------------------------------------------------

    std::string lower(std::string text)
    {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        return text;
    }

    std::string trimmed(const std::string& text)
    {
        const size_t first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return {};
        const size_t last = text.find_last_not_of(" \t\r\n");
        return text.substr(first, last - first + 1);
    }

    std::string take(LPWSTR text)
    {
        std::string out;
        if (text != nullptr)
        {
            out = wide_to_utf8(text);
            CoTaskMemFree(text);
        }
        return out;
    }

    bool is_http_url(const std::string& url)
    {
        const std::string head = lower(url.substr(0, 8));
        return head.rfind("http://", 0) == 0 || head.rfind("https://", 0) == 0;
    }

    // The path of a URL without the query or fragment, lower case.
    std::string url_path_lower(const std::string& url)
    {
        std::string path = url;
        const size_t scheme = path.find("://");
        if (scheme != std::string::npos)
            path = path.substr(scheme + 3);
        const size_t cut = path.find_first_of("?#");
        if (cut != std::string::npos)
            path.resize(cut);
        return lower(path);
    }

    bool path_ends_with(const std::string& path, const char* suffix)
    {
        const std::string s(suffix);
        return path.size() >= s.size() && path.compare(path.size() - s.size(), s.size(), s) == 0;
    }

    bool is_playlist_url(const std::string& url)
    {
        const std::string path = url_path_lower(url);
        return path_ends_with(path, ".pls") || path_ends_with(path, ".m3u") ||
            path_ends_with(path, ".asx");
    }

    std::string host_of(const std::string& url)
    {
        std::string rest = url;
        const size_t scheme = rest.find("://");
        if (scheme != std::string::npos)
            rest = rest.substr(scheme + 3);
        const size_t cut = rest.find_first_of("/?#:");
        if (cut != std::string::npos)
            rest.resize(cut);
        return rest;
    }

    // ---- what the page is playing -----------------------------------------------------

    struct stream_info
    {
        std::string url;
        std::string codec;     // "MP3", "AAC", ...
        std::string name;      // icy-name
        std::string genre;     // icy-genre
        std::string homepage;  // icy-url
        int bitrate = 0;       // icy-br, kbps
    };

    std::string codec_of(const std::string& contentType)
    {
        if (contentType == "audio/mpeg" || contentType == "audio/mp3" || contentType == "audio/x-mpeg")
            return "MP3";
        if (contentType == "audio/aac" || contentType == "audio/aacp" ||
            contentType == "audio/x-aac" || contentType == "audio/mp4")
            return "AAC";
        if (contentType == "audio/ogg" || contentType == "application/ogg")
            return "OGG";
        if (contentType == "audio/flac" || contentType == "audio/x-flac")
            return "FLAC";
        if (contentType == "audio/opus")
            return "OPUS";

        if (contentType.rfind("audio/", 0) == 0)
        {
            std::string subtype = contentType.substr(6);
            if (subtype.rfind("x-", 0) == 0)
                subtype = subtype.substr(2);
            for (char& c : subtype)
                if (c >= 'a' && c <= 'z')
                    c = static_cast<char>(c - 'a' + 'A');
            return subtype;
        }

        return {};
    }

    std::string describe(const stream_info& stream)
    {
        // The name; without one the server's name (a whole stream address is too long to read).
        std::string text = stream.name.empty() ? host_of(stream.url) : stream.name;
        std::string format = stream.codec;
        if (stream.bitrate > 0)
            format += (format.empty() ? "" : " ") + std::to_string(stream.bitrate) + " kbps";
        if (!format.empty())
            text += " (" + format + ")";
        return text;
    }

    // ---- saved directories (the drop-down) ----------------------------------------------

    struct bookmark
    {
        std::string name;
        std::string url;
    };

    // What the list holds until the user changes it.
    std::vector<bookmark> starter_bookmarks()
    {
        return {
            { "Radio Garden", "https://radio.garden/" },
            { "Internet-Radio.com", "https://www.internet-radio.com/" },
            { "radioko", "https://radioko.com/" },
            { "radoxo", "https://radoxo.com/" },
            { "fmstream.org", "https://fmstream.org/index.php" },
            { "SHOUTcast Directory", "https://directory.shoutcast.com/" },
            { "vTuner", "https://vtuner.com/setupapp/guide/asp/BrowseStations/startpage.asp" },
            { "Radio Browser", "https://www.radio-browser.info/" },
            { "TuneIn", "https://tunein.com/" },
            { "Icecast Directory", "https://dir.xiph.org/" },
            { "RCAST", "https://dir.rcast.net/" },
            { "Live365", "https://live365.com/" }
        };
    }

    std::vector<bookmark> load_bookmarks()
    {
        const std::string text = trimmed(g_cfg_web_bookmarks.get_ptr());
        if (text.empty())
            return starter_bookmarks();

        std::vector<bookmark> list;
        const json parsed = json::parse(text, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_array())
            return starter_bookmarks();

        for (const json& entry : parsed)
        {
            if (!entry.is_object())
                continue;

            bookmark item;
            const auto name = entry.find("name");
            const auto url = entry.find("url");
            if (name != entry.end() && name->is_string())
                item.name = name->get<std::string>();
            if (url != entry.end() && url->is_string())
                item.url = url->get<std::string>();

            if (!item.name.empty() && is_http_url(item.url))
                list.push_back(std::move(item));
        }

        return list;
    }

    void store_bookmarks(const std::vector<bookmark>& list)
    {
        json array = json::array();
        for (const bookmark& item : list)
            array.push_back({ { "name", item.name }, { "url", item.url } });

        // An empty list is written as "[]" (the starter list is only for "never saved").
        g_cfg_web_bookmarks.set_string(array.dump().c_str());
    }

    // The same page whether or not it ends in a slash or differs in case.
    std::string same_page_key(std::string url)
    {
        url = lower(trimmed(url));
        while (!url.empty() && url.back() == '/')
            url.pop_back();
        return url;
    }

    // ---- the tab's state ---------------------------------------------------------------

    std::string hr_text(HRESULT hr)
    {
        char text[16] = {};
        sprintf_s(text, "0x%08X", static_cast<unsigned>(hr));
        return text;
    }

    struct web_state;
    using state_ptr = std::shared_ptr<web_state>;

    struct web_state
    {
        HWND dlg = nullptr;
        bool alive = true;

        ComPtr<ICoreWebView2Environment> environment;
        ComPtr<ICoreWebView2Controller> controller;
        ComPtr<ICoreWebView2> view;

        std::string pageUri;
        std::string pageTitle;

        stream_info stream;
        bool hasStream = false;

        std::vector<bookmark> bookmarks; // the saved directories

        int startAttempts = 0;     // times the browser was asked to start
        int syncTicksLeft = 0;     // visibility / size re-checks still to do
        int navRetries = 0;        // the first page failed to load: times it was tried again
        bool firstPageDone = false;

        // What a menu item asked for, handled by the tab's own message.
        bool pendingFromStream = false;
        std::string pendingUrl;
        std::string pendingName;

        fb2k::CCoreDarkModeHooks darkHooks;
    };

    void set_status(const state_ptr& s, const std::string& text)
    {
        if (s->alive && IsWindow(s->dlg))
            SetDlgItemTextW(s->dlg, kIdWebStatus, utf8_to_wide(text).c_str());
    }

    // The folder for the browser's cookies and cache: <foobar2000 profile>\foo_utag\webview2.
    std::wstring user_data_folder()
    {
        std::wstring base;

        try
        {
            pfc::string8 native;
            filesystem::g_get_native_path(core_api::get_profile_path(), native);
            base = utf8_to_wide(native.get_ptr());
        }
        catch (...)
        {
        }

        if (base.empty())
        {
            wchar_t temp[MAX_PATH] = {};
            GetTempPathW(MAX_PATH, temp);
            base = temp;
        }

        while (!base.empty() && (base.back() == L'\\' || base.back() == L'/'))
            base.pop_back();

        const std::wstring parent = base + L"\\foo_utag";
        CreateDirectoryW(parent.c_str(), nullptr);

        const std::wstring folder = parent + L"\\webview2";
        CreateDirectoryW(folder.c_str(), nullptr);
        return folder;
    }

    // The tab lays out its own controls (the Search window and panel leave it alone, see
    // "utag_own_layout"): the address bar and the saved-directories list grow with the
    // tab, the buttons at the right edge stay there.
    void layout_controls(const state_ptr& s)
    {
        if (!IsWindow(s->dlg))
            return;

        RECT client = {};
        GetClientRect(s->dlg, &client);

        // Dialog units to pixels for this tab.
        RECT unit = { 0, 0, 1000, 1000 };
        MapDialogRect(s->dlg, &unit);
        const auto px = [&unit](int du, bool horizontal)
        {
            return MulDiv(du, horizontal ? unit.right : unit.bottom, 1000);
        };
        const auto place = [&](int id, int x, int y, int width, int height)
        {
            const HWND control = GetDlgItem(s->dlg, id);
            if (control != nullptr)
                SetWindowPos(control, nullptr, x, y, (std::max)(width, 1), (std::max)(height, 1),
                    SWP_NOZORDER | SWP_NOACTIVATE);
        };

        const int margin = px(8, true);
        const int gap = px(4, true);
        const int right = client.right - margin;

        // Row 1: navigation, address, Mute, Go.
        const int row1 = px(4, false);
        const int rowHeight = px(14, false);

        const int goWidth = px(58, true);
        const int muteWidth = px(46, true);
        const int goLeft = right - goWidth;
        const int muteLeft = goLeft - gap - muteWidth;
        const int addressLeft = px(96, true);

        place(kIdWebBack, margin, row1, px(22, true), rowHeight);
        place(kIdWebForward, margin + px(24, true), row1, px(22, true), rowHeight);
        place(kIdWebReload, margin + px(48, true), row1, px(36, true), rowHeight);
        place(kIdWebAddress, addressLeft, row1, muteLeft - gap - addressLeft, rowHeight);
        place(kIdWebMute, muteLeft, row1, muteWidth, rowHeight);
        place(kIdWebGo, goLeft, row1, goWidth, rowHeight);

        // Row 2: the saved directories (the combo's height is that of its drop-down list).
        const int row2 = px(22, false);
        const int removeWidth = px(50, true);
        const int saveWidth = px(60, true);
        const int removeLeft = right - removeWidth;
        const int saveLeft = removeLeft - gap - saveWidth;
        const int comboLeft = px(62, true);

        place(kIdWebSavedLabel, margin, row2 + px(3, false), px(52, true), px(10, false));
        place(kIdWebSaved, comboLeft, row2, saveLeft - gap - comboLeft, px(120, false));
        place(kIdWebSave, saveLeft, row2, saveWidth, rowHeight);
        place(kIdWebRemove, removeLeft, row2, removeWidth, rowHeight);

        // Bottom row.
        const int bottom = client.bottom - px(18, false);
        const int createWidth = px(160, true);
        place(kIdWebCreate, margin, bottom, createWidth, rowHeight);
        place(kIdWebStatus, margin + createWidth + px(6, true), bottom + px(3, false),
            right - (margin + createWidth + px(6, true)), px(10, false));
    }

    // Mute / unmute the page's audio (the Mute checkbox).
    void apply_mute(const state_ptr& s)
    {
        if (!s->view)
            return;

        ComPtr<ICoreWebView2_8> view8;
        if (SUCCEEDED(s->view.As(&view8)) && view8)
            view8->put_IsMuted(g_cfg_web_muted ? TRUE : FALSE);
    }

    // Where the browser goes inside the tab.
    void layout(const state_ptr& s)
    {
        if (!s->controller || !IsWindow(s->dlg))
            return;

        RECT client = {};
        GetClientRect(s->dlg, &client);

        RECT units = { 0, kBrowserTop, 0, kBrowserBottomMargin };
        MapDialogRect(s->dlg, &units);

        RECT bounds = { 0, units.top, client.right, client.bottom - units.bottom };
        if (bounds.bottom < bounds.top)
            bounds.bottom = bounds.top;

        s->controller->put_Bounds(bounds);
    }

    void update_buttons(const state_ptr& s)
    {
        if (!s->view || !IsWindow(s->dlg))
            return;

        BOOL canBack = FALSE;
        BOOL canForward = FALSE;
        s->view->get_CanGoBack(&canBack);
        s->view->get_CanGoForward(&canForward);

        EnableWindow(GetDlgItem(s->dlg, kIdWebBack), canBack);
        EnableWindow(GetDlgItem(s->dlg, kIdWebForward), canForward);
    }

    // The drop-down: a first entry that is shown when no saved directory is the page, then
    // the saved directories.
    void fill_bookmarks(const state_ptr& s)
    {
        const HWND combo = GetDlgItem(s->dlg, kIdWebSaved);
        if (combo == nullptr)
            return;

        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Saved directories..."));

        for (const bookmark& item : s->bookmarks)
            SendMessageW(combo, CB_ADDSTRING, 0,
                reinterpret_cast<LPARAM>(utf8_to_wide(item.name).c_str()));

        SendMessageW(combo, CB_SETCURSEL, 0, 0);
    }

    // Shows the saved directory that is the page now (else the first entry).
    void select_matching_bookmark(const state_ptr& s)
    {
        const HWND combo = GetDlgItem(s->dlg, kIdWebSaved);
        if (combo == nullptr)
            return;

        const std::string page = same_page_key(s->pageUri);
        int selected = 0;

        for (size_t i = 0; i < s->bookmarks.size(); ++i)
        {
            if (same_page_key(s->bookmarks[i].url) == page)
            {
                selected = static_cast<int>(i) + 1;
                break;
            }
        }

        SendMessageW(combo, CB_SETCURSEL, selected, 0);
    }

    // A small "Name:" prompt for a saved directory. `name` is the suggestion; it is replaced
    // by what was typed. False when cancelled.
    constexpr int kIdNamePrompt = 1001;

    struct name_prompt
    {
        std::wstring text;
        fb2k::CCoreDarkModeHooks darkHooks;
    };

    INT_PTR CALLBACK name_prompt_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* prompt = reinterpret_cast<name_prompt*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
            prompt = reinterpret_cast<name_prompt*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            utag_center_dialog(dlg);
            prompt->darkHooks.AddDialogWithControls(dlg);
            utag_theme_apply_font_to_dialog(dlg, utag_get_theme()); // the UI's font

            SetDlgItemTextW(dlg, kIdNamePrompt, prompt->text.c_str());
            SendDlgItemMessageW(dlg, kIdNamePrompt, EM_SETSEL, 0, -1);
            SetFocus(GetDlgItem(dlg, kIdNamePrompt));
            return FALSE; // focus set manually

        case WM_COMMAND:
            if (LOWORD(wp) == IDOK)
            {
                const std::wstring typed = trim_wide(read_dialog_text(dlg, kIdNamePrompt));
                if (typed.empty())
                {
                    MessageBeep(MB_ICONEXCLAMATION); // a name is needed
                    SetFocus(GetDlgItem(dlg, kIdNamePrompt));
                    return TRUE;
                }

                prompt->text = typed;
                EndDialog(dlg, IDOK);
                return TRUE;
            }

            if (LOWORD(wp) == IDCANCEL)
            {
                EndDialog(dlg, IDCANCEL);
                return TRUE;
            }
            break;

        default:
            break;
        }

        return FALSE;
    }

    bool ask_name(const state_ptr& s, std::string& name)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082;

        dialog_template t;
        t.begin(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
            0, 0, 260, 66, L"Save directory", L"Segoe UI", 8);
        t.item(kStatic, SS_LEFT, 8, 8, 244, 10, 0xFFFF, L"Name in the list:");
        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 20, 244, 13, kIdNamePrompt, L"");
        t.item(kButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 140, 44, 52, 14, IDOK, L"Save");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 200, 44, 52, 14, IDCANCEL, L"Cancel");

        name_prompt prompt;
        prompt.text = utf8_to_wide(name);

        const HWND owner = IsWindow(s->dlg) ? GetAncestor(s->dlg, GA_ROOT) : core_api::get_main_window();

        if (DialogBoxIndirectParamW(core_api::get_my_instance(), t.data(), owner,
            name_prompt_proc, reinterpret_cast<LPARAM>(&prompt)) != IDOK)
            return false;

        name = wide_to_utf8(prompt.text);
        return true;
    }

    void save_current_page(const state_ptr& s)
    {
        if (!is_http_url(s->pageUri))
        {
            set_status(s, "Open a web page first.");
            return;
        }

        const std::string key = same_page_key(s->pageUri);
        for (const bookmark& item : s->bookmarks)
        {
            if (same_page_key(item.url) == key)
            {
                set_status(s, "Already saved as \"" + item.name + "\".");
                select_matching_bookmark(s);
                return;
            }
        }

        std::string name = trimmed(s->pageTitle);
        if (name.size() > 60)
            name = trimmed(name.substr(0, 60)) + "...";
        if (name.empty())
            name = host_of(s->pageUri);

        // The page's title is suggested; the user can type another name.
        if (!ask_name(s, name))
        {
            set_status(s, "Cancelled.");
            return;
        }

        s->bookmarks.push_back({ name, s->pageUri });
        store_bookmarks(s->bookmarks);
        fill_bookmarks(s);
        select_matching_bookmark(s);
        set_status(s, "Saved \"" + name + "\".");
    }

    void remove_selected_bookmark(const state_ptr& s)
    {
        const HWND combo = GetDlgItem(s->dlg, kIdWebSaved);
        const int selected = combo != nullptr
            ? static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0)) : -1;

        if (selected < 1 || static_cast<size_t>(selected) > s->bookmarks.size())
        {
            set_status(s, "Choose a saved directory to remove.");
            return;
        }

        const std::string name = s->bookmarks[static_cast<size_t>(selected) - 1].name;
        s->bookmarks.erase(s->bookmarks.begin() + (selected - 1));
        store_bookmarks(s->bookmarks);
        fill_bookmarks(s);
        select_matching_bookmark(s);
        set_status(s, "Removed \"" + name + "\".");
    }

    void navigate(const state_ptr& s, std::string address)
    {
        address = trimmed(address);
        if (address.empty() || !s->view)
            return;

        if (address.find("://") == std::string::npos && lower(address).rfind("about:", 0) != 0)
            address = "https://" + address;

        s->view->Navigate(utf8_to_wide(address).c_str());
    }

    // ---- watching the network for the stream the page plays -------------------------------

    void consider_response(const state_ptr& s, const std::string& url, int status,
        const std::string& contentTypeHeader, const std::string& icyName,
        const std::string& icyGenre, const std::string& icyBr, const std::string& icyUrl)
    {
        if (status != 200 && status != 206)
            return;
        if (!is_http_url(url))
            return;

        std::string contentType = lower(trimmed(contentTypeHeader));
        const size_t semicolon = contentType.find(';');
        if (semicolon != std::string::npos)
            contentType.resize(semicolon);
        contentType = trimmed(contentType);

        const bool playlist = contentType == "audio/x-mpegurl" || contentType == "audio/mpegurl" ||
            contentType == "audio/x-scpls" || contentType == "application/vnd.apple.mpegurl" ||
            contentType == "application/x-mpegurl";
        const bool audio = contentType.rfind("audio/", 0) == 0 || contentType == "application/ogg";
        const bool icy = !icyName.empty() || !icyBr.empty();

        if (playlist || !(audio || icy))
            return;

        // Pieces of segmented streams are not stations.
        const std::string path = url_path_lower(url);
        if (path_ends_with(path, ".ts") || path_ends_with(path, ".m4s") ||
            path_ends_with(path, ".m3u8") || path_ends_with(path, ".mpd"))
            return;

        stream_info stream;
        stream.url = url;
        stream.codec = codec_of(contentType);
        stream.name = trimmed(icyName);
        stream.genre = trimmed(icyGenre);
        stream.homepage = trimmed(icyUrl);
        stream.bitrate = (std::max)(0, atoi(trimmed(icyBr).c_str()));

        s->stream = std::move(stream);
        s->hasStream = true;

        set_status(s, "Playing: " + describe(s->stream) +
            ". Right-click the page, or use the button, to create a utag.");
    }

    // ---- making the .utag ------------------------------------------------------------------

    // A small GET (a playlist): up to 256 KB of the answer.
    struct winhttp_handle
    {
        HINTERNET handle = nullptr;
        explicit winhttp_handle(HINTERNET h = nullptr) : handle(h) {}
        winhttp_handle(const winhttp_handle&) = delete;
        winhttp_handle& operator=(const winhttp_handle&) = delete;
        ~winhttp_handle()
        {
            if (handle != nullptr)
                WinHttpCloseHandle(handle);
        }
        bool valid() const { return handle != nullptr; }
    };

    bool http_get_text(const std::string& url, abort_callback& abort, std::string& body,
        std::string& error)
    {
        body.clear();

        const std::wstring wideUrl = utf8_to_wide(url);

        wchar_t host[256] = {};
        wchar_t path[2048] = {};
        wchar_t extra[2048] = {};

        URL_COMPONENTSW parts = {};
        parts.dwStructSize = sizeof(parts);
        parts.lpszHostName = host;
        parts.dwHostNameLength = _countof(host);
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = _countof(path);
        parts.lpszExtraInfo = extra;
        parts.dwExtraInfoLength = _countof(extra);

        if (!WinHttpCrackUrl(wideUrl.c_str(), 0, 0, &parts))
        {
            error = "the address is not valid";
            return false;
        }

        winhttp_handle session(WinHttpOpen(L"foobar2000", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (!session.valid())
        {
            error = "could not start the connection";
            return false;
        }

        WinHttpSetTimeouts(session.handle, 10000, 10000, 15000, 20000);

        winhttp_handle connection(WinHttpConnect(session.handle, host, parts.nPort, 0));
        if (!connection.valid())
        {
            error = "could not connect";
            return false;
        }

        const std::wstring target = std::wstring(path) + extra;
        const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;

        winhttp_handle request(WinHttpOpenRequest(connection.handle, L"GET", target.c_str(),
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
        if (!request.valid())
        {
            error = "could not open the request";
            return false;
        }

        abort.check();

        if (!WinHttpSendRequest(request.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request.handle, nullptr))
        {
            error = "the server did not answer";
            return false;
        }

        for (;;)
        {
            abort.check();

            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.handle, &available) || available == 0)
                break;

            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(request.handle, chunk.data(), available, &read) || read == 0)
                break;

            body.append(chunk, 0, read);
            if (body.size() > 256 * 1024)
                break;
        }

        return true;
    }

    // The first stream address in a .pls ("File1=..."), .m3u (plain lines) or .asx (<ref href>).
    std::string first_stream_in(const std::string& text)
    {
        const std::string lowered = lower(text);

        // .asx
        const size_t ref = lowered.find("<ref");
        if (ref != std::string::npos)
        {
            const size_t href = lowered.find("href", ref);
            if (href != std::string::npos)
            {
                const size_t quote = text.find_first_of("\"'", href);
                if (quote != std::string::npos)
                {
                    const size_t end = text.find(text[quote], quote + 1);
                    if (end != std::string::npos)
                    {
                        const std::string url = trimmed(text.substr(quote + 1, end - quote - 1));
                        if (is_http_url(url))
                            return url;
                    }
                }
            }
        }

        std::istringstream in(text);
        for (std::string line; std::getline(in, line);)
        {
            line = trimmed(line);
            if (line.empty() || line[0] == '#')
                continue;

            if (lower(line).rfind("file", 0) == 0)
            {
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                line = trimmed(line.substr(eq + 1));
            }

            if (is_http_url(line))
                return line;
        }

        return {};
    }

    class resolve_task : public threaded_process_callback
    {
    public:
        explicit resolve_task(std::string url) : m_playlist(std::move(url)) {}

        void run(threaded_process_status& status, abort_callback& abort) override
        {
            status.set_item("Reading the playlist...");

            std::string body;
            if (!http_get_text(m_playlist, abort, body, m_error))
                return;

            m_stream = first_stream_in(body);
            if (m_stream.empty())
                m_error = "no stream address was found in the playlist";
        }

        void on_done(HWND, bool) override {}

        const std::string& stream() const { return m_stream; }
        const std::string& error() const { return m_error; }

    private:
        std::string m_playlist;
        std::string m_stream;
        std::string m_error;
    };

    // Creates the .utag for `url` (a stream, or a playlist that is read first). `known` is
    // what the browser learned about the stream, when it is that stream.
    void create_utag(const state_ptr& s, std::string url, std::string name, const stream_info* known)
    {
        if (!IsWindow(s->dlg))
            return;

        url = trimmed(url);
        if (!is_http_url(url))
        {
            set_status(s, "That is not a web address a utag can play.");
            return;
        }

        if (is_playlist_url(url))
        {
            service_ptr_t<resolve_task> task = new service_impl_t<resolve_task>(url);

            if (!utag_run_modal(task,
                threaded_process::flag_show_abort | threaded_process::flag_show_delayed,
                s->dlg, "Reading the playlist..."))
            {
                set_status(s, "Cancelled.");
                return;
            }

            if (!task->error().empty())
            {
                set_status(s, "Playlist: " + task->error() + ".");
                return;
            }

            url = task->stream();
            known = nullptr; // the playlist's stream is not the one the browser saw
        }

        name = trimmed(name);
        if (name.empty() && known != nullptr)
            name = known->name;
        if (name.empty())
            name = trimmed(s->pageTitle);
        if (name.empty())
            name = host_of(url);

        json station = json::object();
        station["name"] = name;
        station["url"] = url;
        station["source"] = "Web";

        const std::string page = s->pageUri;
        if (is_http_url(page))
            station["homepage"] = page;

        if (known != nullptr)
        {
            if (!known->genre.empty())
                station["tags"] = known->genre;
            if (!known->codec.empty())
                station["codec"] = known->codec;
            if (known->bitrate > 0)
                station["bitrate"] = known->bitrate;
            if (!known->homepage.empty())
                station["homepage"] = known->homepage;
        }

        std::wstring folder;
        if (!get_default_folder(folder, false))
            return;

        set_status(s, "Creating a utag for " + name + "...");

        // The status line shows how it ended (the import runs in the background).
        radio_start_import_stations("Web", "Web - " + host_of(page.empty() ? url : page),
            std::vector<json>{ std::move(station) }, folder, true, false,
            [s](const std::string& message) { set_status(s, message); });
    }

    void handle_pending(const state_ptr& s)
    {
        if (s->pendingFromStream)
        {
            if (!s->hasStream)
            {
                set_status(s, "Play a station in the page first; the stream is picked up while it plays.");
                return;
            }

            const stream_info stream = s->stream;
            create_utag(s, stream.url, stream.name, &stream);
            return;
        }

        // A link: when it is the stream the browser saw, use what it learned.
        const bool same = s->hasStream && s->stream.url == s->pendingUrl;
        const stream_info stream = s->stream;
        create_utag(s, s->pendingUrl, s->pendingName, same ? &stream : nullptr);
    }

    void queue(const state_ptr& s, bool fromStream, std::string url, std::string name)
    {
        s->pendingFromStream = fromStream;
        s->pendingUrl = std::move(url);
        s->pendingName = std::move(name);
        PostMessageW(s->dlg, WM_WEB_CREATE, 0, 0);
    }

    // ---- the page's right-click menu --------------------------------------------------------

    void add_menu_item(const state_ptr& s, ICoreWebView2ContextMenuItemCollection* items,
        ICoreWebView2Environment9* environment, UINT32& index, const wchar_t* label,
        bool fromStream, const std::string& url, const std::string& name)
    {
        ComPtr<ICoreWebView2ContextMenuItem> item;
        if (FAILED(environment->CreateContextMenuItem(label, nullptr,
            COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_COMMAND, &item)) || !item)
            return;

        EventRegistrationToken token = {};
        item->add_CustomItemSelected(
            Callback<ICoreWebView2CustomItemSelectedEventHandler>(
                [s, fromStream, url, name](ICoreWebView2ContextMenuItem*, IUnknown*) -> HRESULT
                {
                    if (s->alive)
                        queue(s, fromStream, url, name);
                    return S_OK;
                }).Get(),
            &token);

        items->InsertValueAtIndex(index++, item.Get());
    }

    void on_context_menu(const state_ptr& s, ICoreWebView2ContextMenuRequestedEventArgs* args)
    {
        ComPtr<ICoreWebView2ContextMenuTarget> target;
        ComPtr<ICoreWebView2ContextMenuItemCollection> items;
        ComPtr<ICoreWebView2Environment9> environment;

        if (FAILED(args->get_ContextMenuTarget(&target)) || !target ||
            FAILED(args->get_MenuItems(&items)) || !items ||
            FAILED(s->environment.As(&environment)) || !environment)
            return;

        LPWSTR text = nullptr;

        // The address under the pointer: the source of an audio / video element, else a link.
        std::string url;
        BOOL hasSource = FALSE;
        target->get_HasSourceUri(&hasSource);
        if (hasSource)
        {
            text = nullptr;
            target->get_SourceUri(&text);
            url = take(text);
        }

        std::string linkText;
        if (url.empty())
        {
            BOOL hasLink = FALSE;
            target->get_HasLinkUri(&hasLink);
            if (hasLink)
            {
                text = nullptr;
                target->get_LinkUri(&text);
                url = take(text);
            }
        }

        {
            text = nullptr;
            target->get_LinkText(&text);
            linkText = take(text);
        }

        UINT32 index = 0;

        if (is_http_url(url))
            add_menu_item(s, items.Get(), environment.Get(), index,
                L"Create utag from this link", false, url, linkText);

        if (s->hasStream)
            add_menu_item(s, items.Get(), environment.Get(), index,
                L"Create utag from the stream that is playing", true, std::string(), std::string());

        if (index > 0)
        {
            ComPtr<ICoreWebView2ContextMenuItem> separator;
            if (SUCCEEDED(environment->CreateContextMenuItem(L"", nullptr,
                COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_SEPARATOR, &separator)) && separator)
                items->InsertValueAtIndex(index, separator.Get());
        }
    }

    // ---- starting the browser ---------------------------------------------------------------

    void attach_view(const state_ptr& s)
    {
        EventRegistrationToken token = {};

        s->view->add_SourceChanged(
            Callback<ICoreWebView2SourceChangedEventHandler>(
                [s](ICoreWebView2* sender, ICoreWebView2SourceChangedEventArgs*) -> HRESULT
                {
                    if (!s->alive)
                        return S_OK;

                    LPWSTR uri = nullptr;
                    sender->get_Source(&uri);
                    s->pageUri = take(uri);

                    const HWND edit = GetDlgItem(s->dlg, kIdWebAddress);
                    if (edit != nullptr && GetFocus() != edit)
                        SetWindowTextW(edit, utf8_to_wide(s->pageUri).c_str());

                    if (is_http_url(s->pageUri))
                        g_cfg_web_url.set_string(s->pageUri.c_str());

                    update_buttons(s);
                    select_matching_bookmark(s);
                    return S_OK;
                }).Get(),
            &token);

        s->view->add_DocumentTitleChanged(
            Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
                [s](ICoreWebView2* sender, IUnknown*) -> HRESULT
                {
                    if (!s->alive)
                        return S_OK;

                    LPWSTR title = nullptr;
                    sender->get_DocumentTitle(&title);
                    s->pageTitle = take(title);
                    return S_OK;
                }).Get(),
            &token);

        s->view->add_NavigationCompleted(
            Callback<ICoreWebView2NavigationCompletedEventHandler>(
                [s](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT
                {
                    if (!s->alive)
                        return S_OK;

                    // The first page can fail while the network is not ready yet (foobar2000
                    // just started): try it again a few times.
                    BOOL success = TRUE;
                    if (args != nullptr)
                        args->get_IsSuccess(&success);

                    if (success)
                    {
                        s->firstPageDone = true;
                    }
                    else if (!s->firstPageDone && s->navRetries < kMaxNavRetries)
                    {
                        ++s->navRetries;
                        SetTimer(s->dlg, kTimerNavRetry, 3000, nullptr);
                        set_status(s, "The page did not load; trying again...");
                        return S_OK;
                    }

                    update_buttons(s);
                    if (!s->hasStream)
                        set_status(s, "Right-click a link or a playing station to create a utag.");
                    return S_OK;
                }).Get(),
            &token);

        // Pages that open a new window stay in this tab.
        s->view->add_NewWindowRequested(
            Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [s](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT
                {
                    if (!s->alive)
                        return S_OK;

                    LPWSTR uri = nullptr;
                    args->get_Uri(&uri);
                    const std::string address = take(uri);
                    args->put_Handled(TRUE);
                    navigate(s, address);
                    return S_OK;
                }).Get(),
            &token);

        // The stream the page plays: watch the answers the browser gets.
        ComPtr<ICoreWebView2_2> view2;
        if (SUCCEEDED(s->view.As(&view2)) && view2)
        {
            view2->add_WebResourceResponseReceived(
                Callback<ICoreWebView2WebResourceResponseReceivedEventHandler>(
                    [s](ICoreWebView2*, ICoreWebView2WebResourceResponseReceivedEventArgs* args) -> HRESULT
                    {
                        if (!s->alive)
                            return S_OK;

                        ComPtr<ICoreWebView2WebResourceRequest> request;
                        ComPtr<ICoreWebView2WebResourceResponseView> response;
                        if (FAILED(args->get_Request(&request)) || !request ||
                            FAILED(args->get_Response(&response)) || !response)
                            return S_OK;

                        LPWSTR uri = nullptr;
                        request->get_Uri(&uri);
                        const std::string url = take(uri);

                        int status = 0;
                        response->get_StatusCode(&status);

                        ComPtr<ICoreWebView2HttpResponseHeaders> headers;
                        if (FAILED(response->get_Headers(&headers)) || !headers)
                            return S_OK;

                        auto header = [&headers](const wchar_t* name) -> std::string
                        {
                            LPWSTR value = nullptr;
                            if (SUCCEEDED(headers->GetHeader(name, &value)))
                                return take(value);
                            return {};
                        };

                        consider_response(s, url, status, header(L"Content-Type"),
                            header(L"icy-name"), header(L"icy-genre"),
                            header(L"icy-br"), header(L"icy-url"));
                        return S_OK;
                    }).Get(),
                &token);
        }

        ComPtr<ICoreWebView2_11> view11;
        if (SUCCEEDED(s->view.As(&view11)) && view11)
        {
            view11->add_ContextMenuRequested(
                Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
                    [s](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* args) -> HRESULT
                    {
                        if (s->alive)
                            on_context_menu(s, args);
                        return S_OK;
                    }).Get(),
                &token);
        }
        else
        {
            set_status(s, "This WebView2 runtime is too old for the right-click menu; "
                "use the button below to create a utag from the stream that is playing.");
        }
    }

    // One browser environment for all the tabs (the Search window and the panel): created
    // once, and tabs that ask while it is being created wait for it.
    struct shared_environment
    {
        ComPtr<ICoreWebView2Environment> environment;
        bool creating = false;
        std::vector<std::function<void(HRESULT, ICoreWebView2Environment*)>> waiters;
    };

    shared_environment g_shared;

    void finish_environment(HRESULT result, ICoreWebView2Environment* environment)
    {
        g_shared.creating = false;
        if (SUCCEEDED(result) && environment != nullptr)
            g_shared.environment = environment;

        auto waiters = std::move(g_shared.waiters);
        g_shared.waiters.clear();

        for (auto& waiter : waiters)
            waiter(result, environment);
    }

    void with_environment(std::function<void(HRESULT, ICoreWebView2Environment*)> done)
    {
        if (g_shared.environment)
        {
            done(S_OK, g_shared.environment.Get());
            return;
        }

        g_shared.waiters.push_back(std::move(done));
        if (g_shared.creating)
            return;

        g_shared.creating = true;

        const std::wstring folder = user_data_folder();
        const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, folder.c_str(), nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT
                {
                    finish_environment(result, environment);
                    return S_OK;
                }).Get());

        if (FAILED(hr))
            finish_environment(hr, nullptr);
    }

    // The environment or the controller could not be made: try again a few times (the first
    // try can fail while foobar2000 is still starting), then say what went wrong.
    void start_failed(const state_ptr& s, const char* what, HRESULT hr)
    {
        if (!s->alive || !IsWindow(s->dlg))
            return;

        if (s->startAttempts < kMaxStartAttempts)
        {
            set_status(s, std::string(what) + " (" + hr_text(hr) + "); trying again...");
            SetTimer(s->dlg, kTimerRetry, 1000 * static_cast<UINT>(s->startAttempts), nullptr);
            return;
        }

        set_status(s, std::string(what) + " (" + hr_text(hr) + "). Is the Microsoft Edge "
            "WebView2 Runtime installed?");
    }

    void start_browser(const state_ptr& s)
    {
        if (!s->alive || !IsWindow(s->dlg) || s->controller)
            return;

        ++s->startAttempts;

        with_environment([s](HRESULT result, ICoreWebView2Environment* environment)
            {
                if (!s->alive || !IsWindow(s->dlg) || s->controller)
                    return;

                if (FAILED(result) || environment == nullptr)
                {
                    start_failed(s, "The browser could not be started", result);
                    return;
                }

                s->environment = environment;

                const HRESULT hr = environment->CreateCoreWebView2Controller(s->dlg,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [s](HRESULT created, ICoreWebView2Controller* controller) -> HRESULT
                        {
                            if (!s->alive || !IsWindow(s->dlg))
                            {
                                if (controller != nullptr)
                                    controller->Close();
                                return S_OK;
                            }

                            if (FAILED(created) || controller == nullptr)
                            {
                                start_failed(s, "The browser could not be created", created);
                                return S_OK;
                            }

                            s->controller = controller;
                            s->controller->get_CoreWebView2(&s->view);
                            if (!s->view)
                            {
                                s->controller.Reset();
                                start_failed(s, "The browser could not be created", E_FAIL);
                                return S_OK;
                            }

                            s->controller->put_IsVisible(IsWindowVisible(s->dlg));
                            layout(s);
                            attach_view(s);
                            apply_mute(s);

                            set_status(s, "Right-click a link or a playing station to create a utag.");
                            navigate(s, g_cfg_web_url.get_ptr());

                            // The tab may be shown or sized after this (the panel of a layout
                            // that is still starting): check for a while.
                            s->syncTicksLeft = kSyncTicks;
                            SetTimer(s->dlg, kTimerSync, kSyncIntervalMs, nullptr);
                            return S_OK;
                        }).Get());

                if (FAILED(hr))
                    start_failed(s, "The browser could not be created", hr);
            });
    }

    // ---- the tab -----------------------------------------------------------------------------

    INT_PTR CALLBACK web_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* holder = reinterpret_cast<state_ptr*>(GetWindowLongPtrW(dlg, DWLP_USER));
        const state_ptr empty;
        const state_ptr& s = holder != nullptr ? *holder : empty;

        switch (msg)
        {
        case WM_INITDIALOG:
        {
            holder = reinterpret_cast<state_ptr*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);

            const state_ptr& state = *holder;
            state->dlg = dlg;
            SetPropW(dlg, L"utag_own_layout", reinterpret_cast<HANDLE>(1)); // see layout_controls
            state->darkHooks.AddDialogWithControls(dlg);
            utag_theme_apply_font_to_dialog(dlg, utag_get_theme()); // the UI's font

            SetDlgItemTextW(dlg, kIdWebAddress, utf8_to_wide(g_cfg_web_url.get_ptr()).c_str());
            EnableWindow(GetDlgItem(dlg, kIdWebBack), FALSE);
            EnableWindow(GetDlgItem(dlg, kIdWebForward), FALSE);

            state->bookmarks = load_bookmarks();
            fill_bookmarks(state);

            CheckDlgButton(dlg, kIdWebMute, g_cfg_web_muted ? BST_CHECKED : BST_UNCHECKED);
            layout_controls(state);
            SetDlgItemTextW(dlg, kIdWebStatus, L"Starting the browser...");

            SetTimer(dlg, kTimerStart, kStartDelayMs, nullptr); // see kTimerStart
            return FALSE;
        }

        case WM_COMMAND:
        {
            if (!s)
                break;

            switch (LOWORD(wp))
            {
            case kIdWebBack:
                if (s->view) s->view->GoBack();
                return TRUE;

            case kIdWebForward:
                if (s->view) s->view->GoForward();
                return TRUE;

            case kIdWebReload:
                if (s->view) s->view->Reload();
                return TRUE;

            case IDOK:
            case kIdWebGo:
            {
                navigate(s, wide_to_utf8(read_dialog_text(dlg, kIdWebAddress)));
                return TRUE;
            }

            case kIdWebCreate:
                queue(s, true, std::string(), std::string());
                return TRUE;

            case kIdWebSaved:
                if (HIWORD(wp) == CBN_SELCHANGE)
                {
                    const int selected = static_cast<int>(
                        SendDlgItemMessageW(dlg, kIdWebSaved, CB_GETCURSEL, 0, 0));
                    if (selected >= 1 && static_cast<size_t>(selected) <= s->bookmarks.size())
                        navigate(s, s->bookmarks[static_cast<size_t>(selected) - 1].url);
                }
                return TRUE;

            case kIdWebSave:
                save_current_page(s);
                return TRUE;

            case kIdWebMute:
                g_cfg_web_muted = IsDlgButtonChecked(dlg, kIdWebMute) == BST_CHECKED;
                apply_mute(s);
                return TRUE;

            case kIdWebRemove:
                remove_selected_bookmark(s);
                return TRUE;

            case IDCANCEL:
                utag_search_window_close(dlg);
                return TRUE;

            default:
                break;
            }
            break;
        }

        case WM_WEB_CREATE:
            if (s)
                handle_pending(s);
            return TRUE;

        case WM_SIZE:
            if (s)
            {
                layout_controls(s);
                layout(s);
            }
            break;

        case WM_SHOWWINDOW:
            if (s && s->controller)
            {
                s->controller->put_IsVisible(wp != 0); // the timer re-checks it with the parent chain
                if (wp != 0)
                    layout(s);
            }
            break;

        case WM_TIMER:
            if (!s)
                break;

            if (wp == kTimerStart || wp == kTimerRetry)
            {
                KillTimer(dlg, wp);
                start_browser(s);
                return TRUE;
            }

            if (wp == kTimerSync)
            {
                if (s->controller)
                {
                    s->controller->put_IsVisible(IsWindowVisible(dlg));
                    layout(s);
                }

                if (--s->syncTicksLeft <= 0)
                    KillTimer(dlg, kTimerSync);
                return TRUE;
            }

            if (wp == kTimerNavRetry)
            {
                KillTimer(dlg, kTimerNavRetry);
                if (s->view && !s->firstPageDone)
                    navigate(s, g_cfg_web_url.get_ptr());
                return TRUE;
            }
            break;

        case WM_NCDESTROY:
            KillTimer(dlg, kTimerStart);
            KillTimer(dlg, kTimerRetry);
            KillTimer(dlg, kTimerSync);
            KillTimer(dlg, kTimerNavRetry);
            RemovePropW(dlg, L"utag_own_layout");
            if (holder != nullptr)
            {
                (*holder)->alive = false;

                if ((*holder)->controller)
                    (*holder)->controller->Close();

                (*holder)->view.Reset();
                (*holder)->controller.Reset();
                (*holder)->environment.Reset();

                delete holder;
            }
            SetWindowLongPtrW(dlg, DWLP_USER, 0);
            break;

        default:
            break;
        }

        return FALSE;
    }

    HWND create_web_pane(HWND parent)
    {
        constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082, kCombo = 0x0085;

        dialog_template t;
        t.begin(WS_CHILD | DS_CONTROL, 0, 0, kUtagPaneWidth, kUtagPaneHeight, L"", L"Segoe UI", 8);

        // Top row: navigation and the address.
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 8, 4, 22, 14, kIdWebBack, L"\u25C0");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 32, 4, 22, 14, kIdWebForward, L"\u25B6");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 56, 4, 36, 14, kIdWebReload, L"Reload");
        t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 96, 4, 304, 14, kIdWebAddress, L"");
        t.item(kButton, BS_AUTOCHECKBOX | WS_TABSTOP, 404, 4, 46, 14, kIdWebMute, L"Mute");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 454, 4, 58, 14, kIdWebGo, L"Go");

        // Second row: the saved directories.
        t.item(kStatic, SS_LEFT, 8, 25, 52, 10, kIdWebSavedLabel, L"Directories:");
        t.item(kCombo, CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 62, 22, 280, 120, kIdWebSaved, L"");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 346, 22, 60, 14, kIdWebSave, L"Save page");
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 410, 22, 50, 14, kIdWebRemove, L"Remove");

        // Bottom row: the stream that is playing, and what the tab found out.
        t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 8, 214, 160, 14, kIdWebCreate,
            L"Create utag from playing stream");
        // One line, cut with "..." when it does not fit (long stream addresses, file paths).
        t.item(kStatic, SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 174, 217, 338, 10, kIdWebStatus, L"");

        auto* holder = new state_ptr(std::make_shared<web_state>());

        const HWND dlg = CreateDialogIndirectParamW(core_api::get_my_instance(), t.data(),
            parent, web_proc, reinterpret_cast<LPARAM>(holder));

        if (dlg == nullptr)
        {
            delete holder;
            return nullptr;
        }

        return dlg;
    }
}

namespace
{
    // The shared browser environment is released when foobar2000 quits.
    class web_initquit : public initquit
    {
    public:
        void on_quit() override
        {
            g_shared.waiters.clear();
            g_shared.environment.Reset();
        }
    };

    initquit_factory_t<web_initquit> g_web_initquit;
}

HWND utag_create_web_pane(HWND parent)
{
    return create_web_pane(parent);
}
