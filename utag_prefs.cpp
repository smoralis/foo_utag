
#include "utag_ui.h"

#include <commctrl.h>
#include <uxtheme.h>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#pragma comment(lib, "UxTheme.lib")
#pragma comment(lib, "Comctl32.lib")
#pragma comment(lib, "Gdi32.lib")

namespace
{
    constexpr int kPrefHandoff = 2001;
    constexpr int kPrefFavicon = 2002;
    constexpr int kPrefFolder = 2003;
    constexpr int kPrefBrowse = 2004;
    constexpr int kPrefLogging = 2005;
    constexpr int kPrefPopups = 2006;
    constexpr int kPrefTuneinDetails = 2007;
    constexpr int kPrefCtxLookup = 2008;
    constexpr int kPrefPlRadioBrowser = 2009;
    constexpr int kPrefPlTunein = 2010;
    constexpr int kPrefPlIcecast = 2011;
    constexpr int kPrefLogoFileOps = 2012;
    constexpr int kPrefIcecastPreload = 2040; // (2018 is kPrefImportDefined)
    constexpr int kPrefFooTuner = 2060;
    constexpr int kPrefRcastLabel = 2070;
    constexpr int kPrefRcastPages = 2071;
    constexpr int kPrefAlbumName = 2072;
    constexpr int kPrefAdblock = 2073;
    constexpr int kPrefAdblockLabel = 2074;
    constexpr int kPrefAdblockHosts = 2075;
    constexpr int kPrefRelativeRefs = 2013;
    constexpr int kPrefTabs = 2014;
    constexpr int kPrefPlRcast = 2015;
    constexpr int kPrefTheme = 2016;
    // Labels (they need ids so tab_of() can tell which page they are on).
    constexpr int kPrefThemeLabel = 2030;
    constexpr int kPrefFolderHint = 2031;
    constexpr int kPrefFileNameLabel = 2050;
    constexpr int kPrefFileName = 2051;
    constexpr int kPrefPlLabelRb = 2032;
    constexpr int kPrefPlLabelTi = 2033;
    constexpr int kPrefPlLabelIce = 2034;
    constexpr int kPrefPlLabelRc = 2035;
    constexpr int kPrefPlSearchAll = 2017;
    constexpr int kPrefPlLabelAll = 2036;
    constexpr int kPrefImportDefined = 2018;
    constexpr int kPrefPlNewUtags = 2019;
    constexpr int kPrefPlLabelNew = 2037;
    constexpr int kPrefPlLive365 = 2041;
    constexpr int kPrefPlLabelLive = 2042;
    constexpr int kPrefPlRadioNet = 2054;
    constexpr int kPrefPlLabelRadioNet = 2055;
    constexpr int kPrefPlWeb = 2052;
    constexpr int kPrefPlLabelWeb = 2053;

    // {85C77DE3-3774-474F-A8EA-87564A3BBDE9}
    static const GUID g_guid_prefs_page =
    {
        0x85c77de3, 0x3774, 0x474f,
        { 0xa8, 0xea, 0x87, 0x56, 0x4a, 0x3b, 0xbd, 0xe9 }
    };

    class utag_prefs_instance : public preferences_page_instance
    {
    public:
        utag_prefs_instance(
            HWND parent,
            preferences_page_callback::ptr callback)
            : m_callback(callback)
        {
            constexpr WORD kButton = 0x0080;
            constexpr WORD kEdit = 0x0081;
            constexpr WORD kStatic = 0x0082;
            constexpr WORD kCombo = 0x0085;

            constexpr DWORD kGroup = BS_GROUPBOX;
            // BS_NOTIFY: focus notifications, so tabbing to a control that is
            // scrolled out of view scrolls it into view.
            constexpr DWORD kCheck =
                BS_AUTOCHECKBOX | BS_MULTILINE | BS_NOTIFY | WS_TABSTOP;

            // The page keeps a fixed design height; a vertical scrollbar appears
            // when the host window is shorter than that.
            dialog_template t;
            t.begin(
                WS_CHILD | DS_CONTROL | WS_VSCROLL,
                0, 0, 280, 300,
                L"", L"Segoe UI", 8);

            // The tab strip (runtime-created, see create_tabs) occupies the top
            // 17 dialog units. Pages: 1 "General", 2 "Playlists" (the Default
            // folder and Playlists groups), 3 "Options1" (messages, local files, colours
            // and fonts, FooTuner, RCAST), 4 "Options2" (tags, Web tab).

            // ---- Tab 1: General
            // Playback
            t.item(kButton, kGroup,
                0, 17, 280, 55, 0xFFFF, L"Playback");

            t.item(kButton, kCheck,
                8, 29, 264, 18, kPrefHandoff,
                L"Reuse the running stream when the playing item is retagged "
                L"(avoids a reconnect pause)");

            t.item(kButton, kCheck,
                8, 49, 264, 18, kPrefFavicon,
                L"Download the favicon image during playback "
                L"(saved next to the .utag file)");

            // Radio Browser and TuneIn
            t.item(kButton, kGroup,
                0, 77, 280, 72, 0xFFFF,
                L"Radio Browser and TuneIn");

            t.item(kButton, kCheck,
                8, 89, 264, 25, kPrefCtxLookup,
                L"Look each URL up in Radio Browser when creating utag "
                L"files from playlist tracks (uses its station details)");

            t.item(kButton, kCheck,
                8, 117, 264, 27, kPrefTuneinDetails,
                L"Look up station details (location, description, genre, "
                L"region) when importing from TuneIn; one extra request "
                L"per station");

            // Station logos
            t.item(kButton, kGroup,
                0, 154, 280, 37, 0xFFFF, L"Station logos");

            t.item(kButton, kCheck,
                8, 166, 264, 24, kPrefLogoFileOps,
                L"Move, copy and delete the logo image together with its "
                L".utag file when foobar2000 moves, copies or deletes it");

            // Icecast Directory
            t.item(kButton, kGroup,
                0, 196, 280, 38, 0xFFFF, L"Icecast Directory");

            t.item(kButton, kCheck,
                8, 208, 264, 24, kPrefIcecastPreload,
                L"Download the Icecast directory in the background when "
                L"foobar2000 starts, so Search finds Icecast stations at once");

            // ---- Tab 2: Playlists
            // (the group boxes are matched by their titles in tab_of())
            // Default folder
            t.item(kButton, kGroup,
                0, 17, 280, 49, 0xFFFF, L"Default folder");

            t.item(kStatic, SS_LEFT,
                8, 29, 264, 15, kPrefFolderHint,
                L"Used by \"Create utag files in default folder\". "
                L"Leave empty to be asked when needed.");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                8, 46, 198, 15, kPrefFolder, L"");

            t.item(kButton, BS_PUSHBUTTON | BS_NOTIFY | WS_TABSTOP,
                212, 44, 60, 19, kPrefBrowse, L"Browse...");

            // Playlists (the edit boxes are 20 dialog units apart)
            t.item(kButton, kGroup,
                0, 71, 280, 190, 0xFFFF,
                L"Playlists");

            t.item(kStatic, SS_LEFT,
                8, 87, 62, 12, kPrefPlLabelRb, L"Radio Browser:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 85, 198, 12, kPrefPlRadioBrowser, L"");

            t.item(kStatic, SS_LEFT,
                8, 107, 62, 12, kPrefPlLabelTi, L"TuneIn:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 105, 198, 12, kPrefPlTunein, L"");

            t.item(kStatic, SS_LEFT,
                8, 127, 62, 12, kPrefPlLabelIce, L"Icecast:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 125, 198, 12, kPrefPlIcecast, L"");

            t.item(kStatic, SS_LEFT,
                8, 147, 62, 12, kPrefPlLabelRc, L"RCAST:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 145, 198, 12, kPrefPlRcast, L"");

            t.item(kStatic, SS_LEFT,
                8, 167, 62, 12, kPrefPlLabelLive, L"Live365:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 165, 198, 12, kPrefPlLive365, L"");

            t.item(kStatic, SS_LEFT,
                8, 187, 62, 12, kPrefPlLabelRadioNet, L"radio.net:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 185, 198, 12, kPrefPlRadioNet, L"");

            t.item(kStatic, SS_LEFT,
                8, 207, 62, 12, kPrefPlLabelWeb, L"Web:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 205, 198, 12, kPrefPlWeb, L"");

            t.item(kStatic, SS_LEFT,
                8, 227, 62, 12, kPrefPlLabelAll, L"All tab:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 225, 198, 12, kPrefPlSearchAll, L"");

            t.item(kStatic, SS_LEFT,
                8, 247, 62, 12, kPrefPlLabelNew, L"New utags:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                74, 245, 198, 12, kPrefPlNewUtags, L"");

            t.item(kButton, kCheck,
                8, 264, 264, 10, kPrefImportDefined,
                L"Import commands add to the playlists above, not to new playlists");

            // ---- Tab 3: Options1
            // (the group boxes are matched by their titles in tab_of())
            t.item(kButton, kGroup,
                0, 17, 280, 49, 0xFFFF, L"Messages");

            t.item(kButton, kCheck,
                8, 29, 264, 16, kPrefLogging,
                L"Write messages to the foobar2000 console");

            t.item(kButton, kCheck,
                8, 47, 264, 17, kPrefPopups,
                L"Show a results window after import and create commands "
                L"(errors are always shown)");

            t.item(kButton, kGroup,
                0, 71, 280, 74, 0xFFFF, L"Local files");

            t.item(kButton, kCheck,
                8, 83, 264, 24, kPrefRelativeRefs,
                L"Write local file references as paths relative to the .utag "
                L"file when creating utag files (same drive only)");

            t.item(kStatic, SS_LEFT,
                8, 114, 264, 10, kPrefFileNameLabel,
                L"File name of utag files made from local audio files:");

            t.item(kEdit,
                ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP,
                8, 126, 264, 13, kPrefFileName, L"");

            t.item(kButton, kGroup,
                0, 151, 280, 46, 0xFFFF, L"Colours and fonts");

            t.item(kStatic, SS_LEFT,
                8, 163, 264, 10, kPrefThemeLabel,
                L"Lists follow the colours and font of:");

            t.item(kCombo,
                CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                8, 176, 264, 60, kPrefTheme, L"");

            // FooTuner (Options1)
            t.item(kButton, kGroup,
                0, 203, 280, 38, 0xFFFF, L"FooTuner");

            t.item(kButton, kCheck,
                8, 215, 264, 24, kPrefFooTuner,
                L"When a .utag file is created for a stream, add the station to "
                L"the FooTuner Station Directory");

            // RCAST Directory (Options1)
            t.item(kButton, kGroup,
                0, 247, 280, 44, 0xFFFF, L"RCAST Directory");

            t.item(kStatic, SS_LEFT,
                8, 259, 264, 10, kPrefRcastLabel,
                L"Result pages a search reads (60 stations per page; 0 = all pages):");

            t.item(kEdit,
                ES_AUTOHSCROLL | ES_NUMBER | WS_BORDER | WS_TABSTOP,
                8, 273, 40, 13, kPrefRcastPages, L"");

            // ---- Tab 4: Options2
            // (the group boxes are matched by their titles in tab_of())
            // Tags
            t.item(kButton, kGroup,
                0, 17, 280, 38, 0xFFFF, L"Tags");

            t.item(kButton, kCheck,
                8, 29, 264, 24, kPrefAlbumName,
                L"Use the station name as the Album tag of new .utag files, "
                L"instead of \"Stream\"");

            // Web tab
            t.item(kButton, kGroup,
                0, 60, 280, 88, 0xFFFF, L"Web tab");

            t.item(kButton, kCheck,
                8, 72, 264, 10, kPrefAdblock,
                L"Block ads and trackers (hosts blacklist)");

            t.item(kStatic, SS_LEFT,
                8, 86, 264, 10, kPrefAdblockLabel,
                L"Extra blocked hosts, one per line (hosts file format is fine):");

            t.item(kEdit,
                ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_BORDER | WS_TABSTOP,
                8, 98, 264, 44, kPrefAdblockHosts, L"");

            m_hwnd = CreateDialogIndirectParamW(
                core_api::get_my_instance(),
                t.data(),
                parent,
                &utag_prefs_instance::dlg_proc,
                reinterpret_cast<LPARAM>(this));
        }

        ~utag_prefs_instance()
        {
            if (m_hwnd && IsWindow(m_hwnd))
                DestroyWindow(m_hwnd);
        }

        fb2k::hwnd_t get_wnd() override
        {
            return m_hwnd;
        }

        t_uint32 get_state() override
        {
            t_uint32 state =
                preferences_state::resettable |
                preferences_state::dark_mode_supported;

            if (has_changed())
                state |= preferences_state::changed;

            return state;
        }

        void apply() override
        {
            g_cfg_handoff = checked(kPrefHandoff);
            g_cfg_favicon = checked(kPrefFavicon);
            g_cfg_logging = checked(kPrefLogging);
            g_cfg_result_popups = checked(kPrefPopups);
            g_cfg_tunein_details = checked(kPrefTuneinDetails);
            g_cfg_ctx_rb_lookup = checked(kPrefCtxLookup);
            g_cfg_logo_fileops = checked(kPrefLogoFileOps);
            g_cfg_icecast_preload = checked(kPrefIcecastPreload);
            g_cfg_footuner_sync = checked(kPrefFooTuner);
            g_cfg_relative_refs = checked(kPrefRelativeRefs);
            g_cfg_local_filename.set_string(playlist_utf8(kPrefFileName).c_str());
            g_cfg_import_defined_playlists = checked(kPrefImportDefined);
            g_cfg_theme_source = theme_selection();
            g_cfg_rcast_max_pages = rcast_pages();
            g_cfg_album_station_name = checked(kPrefAlbumName);
            g_cfg_web_adblock = checked(kPrefAdblock);
            g_cfg_web_blocklist.set_string(blocklist_text().c_str());
            utag_web_blocklist_changed();

            g_cfg_playlist_radiobrowser.set_string(
                playlist_utf8(kPrefPlRadioBrowser).c_str());

            g_cfg_playlist_tunein.set_string(
                playlist_utf8(kPrefPlTunein).c_str());

            g_cfg_playlist_icecast.set_string(
                playlist_utf8(kPrefPlIcecast).c_str());

            g_cfg_playlist_rcast.set_string(
                playlist_utf8(kPrefPlRcast).c_str());

            g_cfg_playlist_live365.set_string(
                playlist_utf8(kPrefPlLive365).c_str());

            g_cfg_playlist_radionet.set_string(
                playlist_utf8(kPrefPlRadioNet).c_str());

            g_cfg_playlist_web.set_string(
                playlist_utf8(kPrefPlWeb).c_str());

            g_cfg_playlist_search_all.set_string(
                playlist_utf8(kPrefPlSearchAll).c_str());

            g_cfg_playlist_new_utags.set_string(
                playlist_utf8(kPrefPlNewUtags).c_str());

            g_cfg_default_dir.set_string(folder_utf8().c_str());

            m_callback->on_state_changed();
        }

        void reset() override
        {
            set_checked(kPrefHandoff, true);
            set_checked(kPrefFavicon, false);
            set_checked(kPrefLogging, true);
            set_checked(kPrefPopups, true);
            set_checked(kPrefTuneinDetails, false);
            set_checked(kPrefCtxLookup, true);
            set_checked(kPrefLogoFileOps, true);
            set_checked(kPrefIcecastPreload, false);
            set_checked(kPrefFooTuner, false);
            set_checked(kPrefRelativeRefs, false);
            SetDlgItemTextW(m_hwnd, kPrefFileName, L"");
            set_checked(kPrefImportDefined, false);
            SendDlgItemMessageW(m_hwnd, kPrefTheme, CB_SETCURSEL, 0, 0);
            SetDlgItemTextW(m_hwnd, kPrefRcastPages, L"5");
            set_checked(kPrefAlbumName, false);
            set_checked(kPrefAdblock, true);
            SetDlgItemTextW(m_hwnd, kPrefAdblockHosts, L"");

            SetDlgItemTextW(m_hwnd, kPrefPlRadioBrowser, L"RadioBrowser");
            SetDlgItemTextW(m_hwnd, kPrefPlTunein, L"Tunein");
            SetDlgItemTextW(m_hwnd, kPrefPlIcecast, L"Icecast");
            SetDlgItemTextW(m_hwnd, kPrefPlRcast, L"RCAST");
            SetDlgItemTextW(m_hwnd, kPrefPlLive365, L"Live365");
            SetDlgItemTextW(m_hwnd, kPrefPlRadioNet, L"radio.net");
            SetDlgItemTextW(m_hwnd, kPrefPlWeb, L"Web");
            SetDlgItemTextW(m_hwnd, kPrefPlSearchAll, L"Search all");
            SetDlgItemTextW(m_hwnd, kPrefPlNewUtags, L"New utags");
            SetDlgItemTextW(m_hwnd, kPrefFolder, L"");

            m_callback->on_state_changed();
        }

    private:
        bool checked(int id) const
        {
            return IsDlgButtonChecked(m_hwnd, id) == BST_CHECKED;
        }

        void set_checked(int id, bool value) const
        {
            CheckDlgButton(
                m_hwnd, id,
                value ? BST_CHECKED : BST_UNCHECKED);
        }

        std::string playlist_utf8(int id) const
        {
            return wide_to_utf8(
                trim_wide(read_dialog_text(m_hwnd, id)));
        }

        // The extra blocked hosts as one text with "\n" line ends, without blank space at
        // its end; and as the multi-line box wants it ("\r\n").
        static std::string normalized_blocklist(const char* text)
        {
            std::string out;

            if (text != nullptr)
            {
                for (const char c : std::string(text))
                {
                    if (c != '\r')
                        out += c;
                }
            }

            while (!out.empty() && (out.back() == '\n' || out.back() == ' ' || out.back() == '\t'))
                out.pop_back();

            return out;
        }

        static std::wstring blocklist_for_edit(const char* text)
        {
            std::string with_crlf;

            for (const char c : normalized_blocklist(text))
            {
                if (c == '\n')
                    with_crlf += '\r';

                with_crlf += c;
            }

            return utf8_to_wide(with_crlf);
        }

        std::string blocklist_text() const
        {
            return normalized_blocklist(wide_to_utf8(read_dialog_text(m_hwnd, kPrefAdblockHosts)).c_str());
        }

        // The RCAST page limit as typed: 0 (all pages) to 1000; an empty box means the default, 5.
        int rcast_pages() const
        {
            const std::wstring text = trim_wide(read_dialog_text(m_hwnd, kPrefRcastPages));

            if (text.empty())
                return 5;

            const long value = wcstol(text.c_str(), nullptr, 10);
            return static_cast<int>((std::min)((std::max)(value, 0L), 1000L));
        }

        std::string folder_utf8() const
        {
            return wide_to_utf8(
                trim_wide(read_dialog_text(m_hwnd, kPrefFolder)));
        }

        bool has_changed() const
        {
            if (!m_hwnd)
                return false;

            return
                checked(kPrefHandoff) != static_cast<bool>(g_cfg_handoff) ||
                checked(kPrefFavicon) != static_cast<bool>(g_cfg_favicon) ||
                checked(kPrefLogging) != static_cast<bool>(g_cfg_logging) ||
                checked(kPrefPopups) != static_cast<bool>(g_cfg_result_popups) ||
                checked(kPrefTuneinDetails) != static_cast<bool>(g_cfg_tunein_details) ||
                checked(kPrefCtxLookup) != static_cast<bool>(g_cfg_ctx_rb_lookup) ||
                checked(kPrefLogoFileOps) != static_cast<bool>(g_cfg_logo_fileops) ||
                checked(kPrefIcecastPreload) != static_cast<bool>(g_cfg_icecast_preload) ||
                checked(kPrefFooTuner) != static_cast<bool>(g_cfg_footuner_sync) ||
                checked(kPrefRelativeRefs) != static_cast<bool>(g_cfg_relative_refs) ||
                playlist_utf8(kPrefFileName) != std::string(g_cfg_local_filename.get_ptr()) ||
                checked(kPrefImportDefined) != static_cast<bool>(g_cfg_import_defined_playlists) ||
                theme_selection() != static_cast<int>(g_cfg_theme_source) ||
                rcast_pages() != static_cast<int>(g_cfg_rcast_max_pages) ||
                checked(kPrefAlbumName) != static_cast<bool>(g_cfg_album_station_name) ||
                checked(kPrefAdblock) != static_cast<bool>(g_cfg_web_adblock) ||
                blocklist_text() != normalized_blocklist(g_cfg_web_blocklist.get_ptr()) ||
                playlist_utf8(kPrefPlRadioBrowser) !=
                std::string(g_cfg_playlist_radiobrowser.get_ptr()) ||
                playlist_utf8(kPrefPlTunein) !=
                std::string(g_cfg_playlist_tunein.get_ptr()) ||
                playlist_utf8(kPrefPlIcecast) !=
                std::string(g_cfg_playlist_icecast.get_ptr()) ||
                playlist_utf8(kPrefPlRcast) !=
                std::string(g_cfg_playlist_rcast.get_ptr()) ||
                playlist_utf8(kPrefPlLive365) !=
                std::string(g_cfg_playlist_live365.get_ptr()) ||
                playlist_utf8(kPrefPlRadioNet) !=
                std::string(g_cfg_playlist_radionet.get_ptr()) ||
                playlist_utf8(kPrefPlWeb) !=
                std::string(g_cfg_playlist_web.get_ptr()) ||
                playlist_utf8(kPrefPlSearchAll) !=
                std::string(g_cfg_playlist_search_all.get_ptr()) ||
                playlist_utf8(kPrefPlNewUtags) !=
                std::string(g_cfg_playlist_new_utags.get_ptr()) ||
                folder_utf8() !=
                std::string(g_cfg_default_dir.get_ptr());
        }

        void load_values()
        {
            m_loading = true;

            set_checked(kPrefHandoff, g_cfg_handoff);
            set_checked(kPrefFavicon, g_cfg_favicon);
            set_checked(kPrefLogging, g_cfg_logging);
            set_checked(kPrefPopups, g_cfg_result_popups);
            set_checked(kPrefTuneinDetails, g_cfg_tunein_details);
            set_checked(kPrefCtxLookup, g_cfg_ctx_rb_lookup);
            set_checked(kPrefLogoFileOps, g_cfg_logo_fileops);
            set_checked(kPrefIcecastPreload, g_cfg_icecast_preload);
            set_checked(kPrefFooTuner, g_cfg_footuner_sync);
            set_checked(kPrefRelativeRefs, g_cfg_relative_refs);
            SetDlgItemTextW(m_hwnd, kPrefFileName,
                utf8_to_wide(g_cfg_local_filename.get_ptr()).c_str());
            // Shown while the box is empty: the file name is then the track's title.
            SendDlgItemMessageW(m_hwnd, kPrefFileName, EM_SETCUEBANNER, TRUE,
                reinterpret_cast<LPARAM>(L"e.g. %artist% - %title%  (empty: the title or file name)"));
            set_checked(kPrefImportDefined, g_cfg_import_defined_playlists);
            SetDlgItemTextW(m_hwnd, kPrefRcastPages, std::to_wstring(static_cast<int>(g_cfg_rcast_max_pages)).c_str());
            set_checked(kPrefAlbumName, g_cfg_album_station_name);
            set_checked(kPrefAdblock, g_cfg_web_adblock);

            SendDlgItemMessageW(m_hwnd, kPrefAdblockHosts, EM_LIMITTEXT, 2000000, 0);
            SetDlgItemTextW(m_hwnd, kPrefAdblockHosts, blocklist_for_edit(g_cfg_web_blocklist.get_ptr()).c_str());

            if (SendDlgItemMessageW(m_hwnd, kPrefTheme, CB_GETCOUNT, 0, 0) <= 0)
            {
                for (const wchar_t* name : { L"Automatic (the user interface in use)",
                    L"Default UI", L"Columns UI", L"System colours" })
                {
                    SendDlgItemMessageW(m_hwnd, kPrefTheme, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(name));
                }
            }
            {
                const int source = g_cfg_theme_source;
                SendDlgItemMessageW(m_hwnd, kPrefTheme, CB_SETCURSEL,
                    (source >= 0 && source <= 3) ? source : 0, 0);
            }

            try
            {
                SetDlgItemTextW(
                    m_hwnd, kPrefPlRadioBrowser,
                    utf8_to_wide(g_cfg_playlist_radiobrowser.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlTunein,
                    utf8_to_wide(g_cfg_playlist_tunein.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlIcecast,
                    utf8_to_wide(g_cfg_playlist_icecast.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlRcast,
                    utf8_to_wide(g_cfg_playlist_rcast.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlLive365,
                    utf8_to_wide(g_cfg_playlist_live365.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlRadioNet,
                    utf8_to_wide(g_cfg_playlist_radionet.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlWeb,
                    utf8_to_wide(g_cfg_playlist_web.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlSearchAll,
                    utf8_to_wide(g_cfg_playlist_search_all.get_ptr()).c_str());

                SetDlgItemTextW(
                    m_hwnd, kPrefPlNewUtags,
                    utf8_to_wide(g_cfg_playlist_new_utags.get_ptr()).c_str());
            }
            catch (...)
            {
            }

            SendDlgItemMessageW(
                m_hwnd, kPrefPlRadioBrowser,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"RadioBrowser"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlTunein,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Tunein"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlIcecast,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Icecast"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlRcast,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"RCAST"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlLive365,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Live365"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlRadioNet,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"radio.net"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlWeb,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Web"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlSearchAll,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Search all"));

            SendDlgItemMessageW(
                m_hwnd, kPrefPlNewUtags,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"New utags"));

            try
            {
                SetDlgItemTextW(
                    m_hwnd, kPrefFolder,
                    utf8_to_wide(g_cfg_default_dir.get_ptr()).c_str());
            }
            catch (...)
            {
            }

            SendDlgItemMessageW(
                m_hwnd, kPrefFolder,
                EM_SETCUEBANNER, FALSE,
                reinterpret_cast<LPARAM>(L"Ask when needed"));

            m_loading = false;
        }

        // ---------------------------------------------------------------------
        // Layout: controls stretch horizontally with the page width, and check
        // boxes / labels take the height their text needs, so the page is as
        // compact as the text allows. Only when that is still taller than the
        // host window does it scroll (scrollbar, mouse wheel, tabbing).
        // ---------------------------------------------------------------------
        enum class resize_kind
        {
            fixed,
            stretch,
            shift
        };

        struct ctrl_info
        {
            HWND hwnd;
            RECT rc;
            resize_kind kind;
            bool group = false; // group box: grows with the rows inside it
            bool check = false; // check box: wraps its text, glyph on the left
            bool flow = false;  // height follows the wrapped text
            int tab = 0;        // page: 0 General, 1 Playlists, 2 Options1, 3 Options2, -1 on every page
        };

        struct placed
        {
            int x, y, w, h; // unscrolled client coordinates
        };

        int theme_selection() const
        {
            const LRESULT index =
                SendDlgItemMessageW(m_hwnd, kPrefTheme, CB_GETCURSEL, 0, 0);
            return (index >= 0 && index <= 3) ? static_cast<int>(index) : 0;
        }

        // Which page a control belongs to.
        int tab_of(HWND c, const wchar_t* cls) const
        {
            if (c == m_tab)
                return -1;

            switch (GetDlgCtrlID(c))
            {
            case kPrefFolder:
            case kPrefBrowse:
            case kPrefFolderHint:
            case kPrefPlRadioBrowser:
            case kPrefPlTunein:
            case kPrefPlIcecast:
            case kPrefPlRcast:
            case kPrefPlLabelRb:
            case kPrefPlLabelTi:
            case kPrefPlLabelIce:
            case kPrefPlLabelRc:
            case kPrefPlLive365:
            case kPrefPlLabelLive:
            case kPrefPlRadioNet:
            case kPrefPlLabelRadioNet:
            case kPrefPlWeb:
            case kPrefPlLabelWeb:
            case kPrefPlSearchAll:
            case kPrefPlLabelAll:
            case kPrefImportDefined:
            case kPrefPlNewUtags:
            case kPrefPlLabelNew:
                return 1; // Playlists

            case kPrefLogging:
            case kPrefPopups:
            case kPrefRelativeRefs:
            case kPrefFileNameLabel:
            case kPrefFileName:
            case kPrefThemeLabel:
            case kPrefTheme:
            case kPrefFooTuner:
            case kPrefRcastLabel:
            case kPrefRcastPages:
                return 2; // Options1

            case kPrefAlbumName:
            case kPrefAdblock:
            case kPrefAdblockLabel:
            case kPrefAdblockHosts:
                return 3; // Options2
            }

            // Group boxes have no id; they are told apart by their title.
            if (_wcsicmp(cls, L"Button") == 0 &&
                (GetWindowLongW(c, GWL_STYLE) & BS_TYPEMASK) == BS_GROUPBOX)
            {
                wchar_t text[64]{};
                GetWindowTextW(c, text, 64);
                if (_wcsicmp(text, L"Default folder") == 0 ||
                    _wcsicmp(text, L"Playlists") == 0)
                    return 1;

                if (_wcsicmp(text, L"Messages") == 0 ||
                    _wcsicmp(text, L"Local files") == 0 ||
                    _wcsicmp(text, L"Colours and fonts") == 0 ||
                    _wcsicmp(text, L"FooTuner") == 0 ||
                    _wcsicmp(text, L"RCAST Directory") == 0)
                    return 2;

                if (_wcsicmp(text, L"Tags") == 0 ||
                    _wcsicmp(text, L"Web tab") == 0)
                    return 3;
            }

            return 0;
        }

        // The tab strip is created at run time: the in-memory dialog template
        // only takes control classes by atom, and the tab control has none.
        void create_tabs()
        {
            RECT r{ 0, 0, 280, 15 };
            MapDialogRect(m_hwnd, &r);

            m_tab = CreateWindowExW(
                0, WC_TABCONTROLW, L"",
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TCS_TABS,
                0, 0, r.right, r.bottom,
                m_hwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPrefTabs)),
                core_api::get_my_instance(), nullptr);

            if (!m_tab)
                return;

            SendMessageW(m_tab, WM_SETFONT,
                SendMessageW(m_hwnd, WM_GETFONT, 0, 0), TRUE);

            static const wchar_t* const titles[] =
                { L"General", L"Playlists", L"Options1", L"Options2" };

            for (int i = 0; i < 4; ++i)
            {
                TCITEMW item{};
                item.mask = TCIF_TEXT;
                item.pszText = const_cast<wchar_t*>(titles[i]);
                SendMessageW(m_tab, TCM_INSERTITEMW, i,
                    reinterpret_cast<LPARAM>(&item));
            }

            // First in tab order.
            SetWindowPos(m_tab, HWND_TOP, 0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }

        // Shows the controls of the selected page and hides the others.
        void apply_tab()
        {
            for (const ctrl_info& c : m_ctrls)
            {
                ShowWindow(c.hwnd,
                    (c.tab == -1 || c.tab == m_curTab) ? SW_SHOW : SW_HIDE);
            }
        }

        void select_tab(int index)
        {
            if (index < 0 || index == m_curTab)
                return;

            m_curTab = index;
            m_scrollPos = 0;
            apply_tab();
            layout();
        }

        void capture_layout()
        {
            RECT client{};
            GetClientRect(m_hwnd, &client);

            m_designW = client.right;
            m_designH = client.bottom;
            m_contentH = 0;
            m_ctrls.clear();

            for (HWND c = GetWindow(m_hwnd, GW_CHILD);
                c != nullptr;
                c = GetWindow(c, GW_HWNDNEXT))
            {
                RECT r{};
                GetWindowRect(c, &r);

                MapWindowPoints(
                    nullptr, m_hwnd,
                    reinterpret_cast<POINT*>(&r), 2);

                wchar_t cls[16]{};
                GetClassNameW(c, cls, 16);

                const LONG style = GetWindowLongW(c, GWL_STYLE);

                resize_kind kind = resize_kind::fixed;

                if (_wcsicmp(cls, L"Button") == 0)
                {
                    const LONG type = style & BS_TYPEMASK;

                    kind =
                        (type == BS_GROUPBOX ||
                            type == BS_AUTOCHECKBOX ||
                            type == BS_CHECKBOX)
                        ? resize_kind::stretch
                        : resize_kind::shift;
                }
                else if (_wcsicmp(cls, L"Edit") == 0)
                {
                    // The page-count box is a short number box: it keeps its width.
                    kind = GetDlgCtrlID(c) == kPrefRcastPages ? resize_kind::fixed : resize_kind::stretch;
                }
                else if (_wcsicmp(cls, L"Static") == 0 &&
                    (r.right - r.left) > m_designW / 2)
                {
                    kind = resize_kind::stretch;
                }
                else if (_wcsicmp(cls, L"SysTabControl32") == 0 ||
                    _wcsicmp(cls, L"ComboBox") == 0)
                {
                    kind = resize_kind::stretch;
                }

                ctrl_info info{ c, r, kind };
                info.tab = tab_of(c, cls);

                if (_wcsicmp(cls, L"Button") == 0)
                {
                    const LONG type = style & BS_TYPEMASK;
                    info.group = (type == BS_GROUPBOX);
                    info.check = (type == BS_AUTOCHECKBOX || type == BS_CHECKBOX);
                }

                // Rows whose text may wrap: check boxes and wide labels.
                info.flow = info.check ||
                    (_wcsicmp(cls, L"Static") == 0 &&
                        (r.right - r.left) > m_designW / 2);

                m_ctrls.push_back(info);
                m_contentH = (std::max)(m_contentH, static_cast<int>(r.bottom) + 6);
            }
        }

        bool page_is_dark() const
        {
            const HDC dc = GetDC(m_hwnd);
            if (!dc)
                return false;

            const HWND ref =
                m_ctrls.empty() ? m_hwnd : m_ctrls.front().hwnd;

            SendMessageW(
                m_hwnd,
                WM_CTLCOLORSTATIC,
                reinterpret_cast<WPARAM>(dc),
                reinterpret_cast<LPARAM>(ref));

            const COLORREF text = GetTextColor(dc);
            ReleaseDC(m_hwnd, dc);

            const int luminance =
                (GetRValue(text) * 299 +
                    GetGValue(text) * 587 +
                    GetBValue(text) * 114) / 1000;

            return luminance > 128;
        }

        void update_scrollbar_theme()
        {
            // Theme the page (and its scrollbar) to match foobar2000's mode.
            const bool dark = page_is_dark();

            if (m_themeSet && dark == m_darkTheme)
                return;

            m_themeSet = true;
            m_darkTheme = dark;

            SetWindowTheme(
                m_hwnd,
                dark ? L"DarkMode_Explorer" : L"Explorer",
                nullptr);
        }

        // Computes where every control goes for a page `width` pixels wide.
        // Check boxes and wide labels get the height their wrapped text needs
        // (one line when it fits, more when the page is narrow); controls
        // below shift up or down accordingly and group boxes grow or shrink
        // with the rows inside them. Returns the total content height.
        int plan(int width, std::vector<placed>& out)
        {
            const int deltaW = width - m_designW;
            const size_t n = m_ctrls.size();
            out.assign(n, placed{ 0, 0, 0, 0 });
            std::vector<int> delta(n, 0);

            HDC dc = GetDC(m_hwnd);

            for (size_t i = 0; i < n; ++i)
            {
                const ctrl_info& c = m_ctrls[i];
                int x = c.rc.left;
                int w = c.rc.right - c.rc.left;
                int h = c.rc.bottom - c.rc.top;

                if (c.kind == resize_kind::stretch)
                    w = (std::max)(w + deltaW, 40);
                else if (c.kind == resize_kind::shift)
                    x += deltaW;

                if (c.flow && dc)
                {
                    const HFONT font = reinterpret_cast<HFONT>(
                        SendMessageW(c.hwnd, WM_GETFONT, 0, 0));
                    const HGDIOBJ old = SelectObject(dc,
                        font ? static_cast<HGDIOBJ>(font)
                        : GetStockObject(DEFAULT_GUI_FONT));

                    wchar_t text[512]{};
                    const int len = GetWindowTextW(c.hwnd, text, 512);

                    // Leave room for the check box glyph.
                    RECT r{ 0, 0, (std::max)(w - (c.check ? 20 : 0), 20), 0 };
                    DrawTextW(dc, text, len, &r,
                        DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
                    SelectObject(dc, old);

                    const int needed = static_cast<int>(r.bottom - r.top) + (c.check ? 6 : 2);
                    const int newH = (std::max)(needed, c.check ? 18 : 12);
                    delta[i] = newH - h;
                    h = newH;
                }

                out[i] = placed{ x, c.rc.top, w, h };
            }

            if (dc)
                ReleaseDC(m_hwnd, dc);

            int bottom = 0;
            for (size_t i = 0; i < n; ++i)
            {
                const ctrl_info& c = m_ctrls[i];
                int shiftY = 0;
                int grow = 0;

                for (size_t j = 0; j < n; ++j)
                {
                    if (j == i || delta[j] == 0)
                        continue;

                    const ctrl_info& f = m_ctrls[j];

                    // Pages are laid out independently.
                    if (f.tab != c.tab)
                        continue;

                    // A row that ends above this control moves it.
                    if (f.rc.bottom <= c.rc.top)
                        shiftY += delta[j];

                    // A row inside this group box resizes the box.
                    if (c.group && f.rc.top >= c.rc.top && f.rc.bottom <= c.rc.bottom)
                        grow += delta[j];
                }

                out[i].y += shiftY;
                out[i].h += grow;

                if (c.tab == -1 || c.tab == m_curTab)
                    bottom = (std::max)(bottom, out[i].y + out[i].h);
            }

            return bottom + 6;
        }

        bool scrollbar_visible() const
        {
            SCROLLBARINFO sbi{};
            sbi.cbSize = sizeof(sbi);
            if (!GetScrollBarInfo(m_hwnd, OBJID_VSCROLL, &sbi))
                return false;
            return (sbi.rgstate[0] & STATE_SYSTEM_INVISIBLE) == 0;
        }

        void layout()
        {
            if (!m_hwnd || m_designW <= 0 || m_inLayout)
                return;

            m_inLayout = true;

            RECT rc{};
            GetClientRect(m_hwnd, &rc);

            const int viewH = static_cast<int>(rc.bottom);
            const int barW = GetSystemMetrics(SM_CXVSCROLL);
            const int fullW = static_cast<int>(rc.right) +
                (scrollbar_visible() ? barW : 0);

            // First try without a scrollbar: after the rows have been resized
            // to their text, everything may fit. Only when it does not, plan
            // again for the narrower page that a scrollbar leaves.
            int width = fullW;
            m_contentH = plan(width, m_placed);
            if (m_contentH > viewH)
            {
                width = fullW - barW;
                m_contentH = plan(width, m_placed);
            }

            const int maxScroll = (std::max)(0, m_contentH - viewH);
            m_scrollPos = (std::min)((std::max)(m_scrollPos, 0), maxScroll);

            SCROLLINFO si{};
            si.cbSize = sizeof(si);
            si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
            si.nMin = 0;
            si.nMax = (std::max)(m_contentH - 1, 0);
            si.nPage = static_cast<UINT>((std::max)(viewH, 0));
            si.nPos = m_scrollPos;
            SetScrollInfo(m_hwnd, SB_VERT, &si, TRUE);

            HDWP defer =
                BeginDeferWindowPos(
                    static_cast<int>(m_ctrls.size()));

            for (size_t i = 0; i < m_ctrls.size(); ++i)
            {
                const placed& p = m_placed[i];
                const int y = p.y - m_scrollPos;

                if (defer)
                {
                    defer = DeferWindowPos(
                        defer, m_ctrls[i].hwnd, nullptr,
                        p.x, y, p.w, p.h,
                        SWP_NOZORDER | SWP_NOACTIVATE);
                }
                else
                {
                    SetWindowPos(
                        m_ctrls[i].hwnd, nullptr,
                        p.x, y, p.w, p.h,
                        SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }

            if (defer)
                EndDeferWindowPos(defer);

            update_scrollbar_theme();
            RedrawWindow(m_hwnd, nullptr, nullptr,
                RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);

            m_inLayout = false;
        }

        // Scrolls by moving the existing pixels and child windows
        // (ScrollWindowEx) instead of re-laying-out and repainting every
        // control, which is what made the page flash.
        void scroll_to(int pos)
        {
            RECT rc{};
            GetClientRect(m_hwnd, &rc);
            const int viewH = static_cast<int>(rc.bottom); // RECT members are LONG
            const int maxScroll = (std::max)(0, m_contentH - viewH);
            pos = (std::min)((std::max)(pos, 0), maxScroll);

            const int delta = m_scrollPos - pos;
            if (delta == 0)
                return;

            m_scrollPos = pos;
            SetScrollPos(m_hwnd, SB_VERT, pos, TRUE);

            ScrollWindowEx(m_hwnd, 0, delta,
                nullptr, nullptr, nullptr, nullptr,
                SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
            UpdateWindow(m_hwnd);
        }

        void on_vscroll(UINT code)
        {
            SCROLLINFO si{};
            si.cbSize = sizeof(si);
            si.fMask = SIF_ALL;
            GetScrollInfo(m_hwnd, SB_VERT, &si);

            const int page = static_cast<int>(si.nPage);
            int pos = m_scrollPos;

            switch (code)
            {
            case SB_LINEUP:        pos -= 16; break;
            case SB_LINEDOWN:      pos += 16; break;
            case SB_PAGEUP:        pos -= page; break;
            case SB_PAGEDOWN:      pos += page; break;
            case SB_THUMBTRACK:
            case SB_THUMBPOSITION: pos = si.nTrackPos; break;
            case SB_TOP:           pos = 0; break;
            case SB_BOTTOM:        pos = m_contentH; break;
            default:               return;
            }

            scroll_to(pos);
        }

        void on_mouse_wheel(int delta)
        {
            RECT rc{};
            GetClientRect(m_hwnd, &rc);
            if (m_contentH <= rc.bottom)
                return; // everything fits

            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);

            const int step = (lines == WHEEL_PAGESCROLL)
                ? rc.bottom
                : static_cast<int>(lines) * 16;

            scroll_to(m_scrollPos - MulDiv(delta, step, WHEEL_DELTA));
        }

        // Scrolls so that the focused control is fully visible.
        void ensure_visible(HWND control)
        {
            RECT rc{};
            GetClientRect(m_hwnd, &rc);
            const int viewH = static_cast<int>(rc.bottom);

            for (size_t i = 0; i < m_ctrls.size() && i < m_placed.size(); ++i)
            {
                if (m_ctrls[i].hwnd != control)
                    continue;

                const int top = m_placed[i].y;
                const int bottom = top + m_placed[i].h;

                if (top - 4 < m_scrollPos)
                    scroll_to(top - 4);
                else if (bottom + 4 > m_scrollPos + viewH)
                    scroll_to(bottom + 4 - viewH);
                return;
            }
        }

        void browse() const
        {
            const std::wstring start = resolve_folder_setting(
                trim_wide(read_dialog_text(m_hwnd, kPrefFolder)));

            std::wstring chosen;

            if (pick_folder(m_hwnd, start, chosen))
            {
                // On the same drive as foobar2000: offer a path relative to the
                // foobar2000 folder, which follows the drive if its letter changes.
                try
                {
                    const std::wstring base = foobar_install_dir();
                    if (!base.empty())
                    {
                        const std::string rel = make_relative_reference(
                            wide_to_utf8(chosen), wide_to_utf8(base));

                        if (!rel.empty() && rel != wide_to_utf8(chosen) &&
                            MessageBoxW(m_hwnd,
                                L"Store the folder relative to the foobar2000 folder?\n\n"
                                L"A relative path keeps working when the drive letter "
                                L"changes (for example with a portable install on an "
                                L"external drive).",
                                L"Utag Input",
                                MB_YESNO | MB_ICONQUESTION) == IDYES)
                        {
                            chosen = utf8_to_wide(rel);
                        }
                    }
                }
                catch (...)
                {
                }

                SetDlgItemTextW(
                    m_hwnd, kPrefFolder, chosen.c_str());
            }
        }

        static INT_PTR CALLBACK dlg_proc(
            HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
        {
            auto* self =
                reinterpret_cast<utag_prefs_instance*>(
                    GetWindowLongPtrW(dlg, DWLP_USER));

            switch (msg)
            {
            case WM_INITDIALOG:
                self =
                    reinterpret_cast<utag_prefs_instance*>(lp);

                SetWindowLongPtrW(
                    dlg, DWLP_USER,
                    reinterpret_cast<LONG_PTR>(self));

                self->m_hwnd = dlg;
                self->create_tabs();
                self->m_darkHooks.AddDialogWithControls(dlg);

                // WS_VSCROLL shows a bar from the start; hide it so the design
                // width is measured without it. layout() shows it when needed.
                ShowScrollBar(dlg, SB_VERT, FALSE);

                // Double-buffer the page and its children so scrolling does not
                // flash. If this causes odd painting on some setup, remove it;
                // the ScrollWindowEx scrolling still works without it.
                SetWindowLongPtrW(dlg, GWL_EXSTYLE,
                    GetWindowLongPtrW(dlg, GWL_EXSTYLE) | WS_EX_COMPOSITED);

                self->capture_layout();
                self->apply_tab();
                self->load_values();

                return TRUE;

            case WM_SIZE:
                if (self)
                    self->layout();
                return TRUE;

            case WM_NOTIFY:
                if (self && self->m_tab)
                {
                    const NMHDR* nm = reinterpret_cast<const NMHDR*>(lp);
                    if (nm->hwndFrom == self->m_tab && nm->code == TCN_SELCHANGE)
                    {
                        self->select_tab(TabCtrl_GetCurSel(self->m_tab));
                        return TRUE;
                    }
                }
                break;

            case WM_VSCROLL:
                if (self)
                {
                    self->on_vscroll(LOWORD(wp));
                    return TRUE;
                }
                break;

            case WM_MOUSEWHEEL:
                if (self)
                {
                    self->on_mouse_wheel(GET_WHEEL_DELTA_WPARAM(wp));
                    return TRUE;
                }
                break;

            case WM_COMMAND:
                if (!self || self->m_loading)
                    break;

                // A control got keyboard focus: bring it into view.
                if (HIWORD(wp) == BN_SETFOCUS || HIWORD(wp) == EN_SETFOCUS)
                {
                    self->ensure_visible(reinterpret_cast<HWND>(lp));
                    break;
                }

                switch (LOWORD(wp))
                {
                case kPrefBrowse:
                    if (HIWORD(wp) == BN_CLICKED)
                        self->browse();
                    break;

                case kPrefHandoff:
                case kPrefFavicon:
                case kPrefLogging:
                case kPrefPopups:
                case kPrefTuneinDetails:
                case kPrefCtxLookup:
                case kPrefLogoFileOps:
                case kPrefIcecastPreload:
                case kPrefFooTuner:
                case kPrefRelativeRefs:
                case kPrefAlbumName:
                case kPrefAdblock:
                    if (HIWORD(wp) == BN_CLICKED)
                        self->m_callback->on_state_changed();
                    break;

                case kPrefTheme:
                    if (HIWORD(wp) == CBN_SELCHANGE)
                        self->m_callback->on_state_changed();
                    break;

                case kPrefRcastPages:
                case kPrefAdblockHosts:
                case kPrefFolder:
                case kPrefPlRadioBrowser:
                case kPrefPlTunein:
                case kPrefPlIcecast:
                case kPrefPlRcast:
                case kPrefPlLive365:
                case kPrefPlRadioNet:
                case kPrefPlWeb:
                case kPrefPlSearchAll:
                case kPrefPlNewUtags:
                case kPrefFileName:
                    if (HIWORD(wp) == EN_CHANGE)
                        self->m_callback->on_state_changed();
                    break;
                }

                break;

            case WM_NCDESTROY:
                if (self)
                    self->m_hwnd = nullptr;

                SetWindowLongPtrW(dlg, DWLP_USER, 0);
                break;
            }

            return FALSE;
        }

        HWND m_hwnd = nullptr;
        HWND m_tab = nullptr;
        int m_curTab = 0;

        bool m_loading = false;
        bool m_inLayout = false;
        bool m_themeSet = false;
        bool m_darkTheme = false;

        int m_designW = 0;
        int m_designH = 0;
        int m_contentH = 0;  // height of all controls, unscrolled
        std::vector<placed> m_placed; // last computed positions, unscrolled
        int m_scrollPos = 0; // vertical scroll offset in pixels

        std::vector<ctrl_info> m_ctrls;

        preferences_page_callback::ptr m_callback;
        fb2k::CCoreDarkModeHooks m_darkHooks;
    };

    class utag_prefs_page : public preferences_page_v3
    {
    public:
        const char* get_name() override
        {
            return "Utag Input";
        }

        GUID get_guid() override
        {
            return g_guid_prefs_page;
        }

        GUID get_parent_guid() override
        {
            return preferences_page::guid_tools;
        }

        preferences_page_instance::ptr instantiate(
            fb2k::hwnd_t parent,
            preferences_page_callback::ptr callback) override
        {
            return new service_impl_t<utag_prefs_instance>(
                parent, callback);
        }
    };

    preferences_page_factory_t<utag_prefs_page>
        g_utag_prefs_factory;
}
