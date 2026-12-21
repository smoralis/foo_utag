#pragma once

// Shared UI helpers for the foo_utag dialogs.

#include "utag_common.h"

#include <functional>
#include <string>
#include <vector>

// Told how a background import ended (on the main thread), as one line: "Created 1 utag: ...",
// the error, or "Cancelled." See radio_start_import_stations (utag_radio.h).
using radio_import_done = std::function<void(const std::string& message)>;

// Told (on the main thread, after radio_import_done) the paths of the .utag files an import
// created. Not called when none was created.
using radio_import_created = std::function<void(const std::vector<std::string>& paths)>;

// ---- utag_ui_util.cpp
bool pick_folder(HWND owner, const std::wstring& startDir, std::wstring& result);

// Save As dialog for one .utag file: opens in startDir with `suggestedName` (without the
// extension) filled in, asks before replacing a file. `result` is the chosen full path
// (always ending in .utag). False when cancelled.
bool pick_utag_save_path(HWND owner, const std::wstring& startDir,
    const std::wstring& suggestedName, std::wstring& result);

// Writes `contents` to exactly `fullPath`, replacing a file that is already there (the
// Save As dialog has asked). Throws std::runtime_error on I/O errors.
void write_utag_exact(const std::wstring& fullPath, const std::string& contents);
bool get_default_folder(std::wstring& folder, bool forcePick);

// Folder of foobar2000.exe (no trailing backslash); empty if unknown.
std::wstring foobar_install_dir();
// Resolves the saved default-folder text: absolute paths are kept, "\Music\utags"
// is rooted on the drive foobar2000 runs from, and "..\Music\utags" / "Music"
// are relative to the foobar2000 install folder. Returns the text unchanged if it
// cannot be resolved.
std::wstring resolve_folder_setting(const std::wstring& text);
bool write_unique_utag(const std::wstring& folder, const std::wstring& safeName,
    const std::string& contents, std::string& outputPath);

// Enters a stream .utag in FooTuner's Station Directory when the preference is on
// (utag_footuner.cpp). Called for every .utag file that is written; never throws.
void footuner_register_utag(const std::wstring& utagPath, const std::string& contents);
std::wstring read_dialog_text(HWND dlg, int id);
std::wstring trim_wide(const std::wstring& text);

// One-line modal prompt. `value` is the initial text and receives the trimmed
// answer; returns false if cancelled.
bool prompt_text(HWND owner, const wchar_t* title, const wchar_t* label, std::string& value);

// Informational result of an import / create command. Shows `details` in a
// popup, or, when result windows are switched off in preferences, writes the
// short `summary` to the console (the details too if console logging is on).
// Errors are not reported through this: they always get a popup.
void report_result(const char* title, const std::string& details, const std::string& summary);

// Import playlist used by the "Import from..." commands: a NEW playlist named
// after the search (for example "Radio Browser - jazz - DE"). Returns a one-line
// note for the results log. Main thread only.
std::string add_to_new_playlist(const std::string& name,
    const std::vector<std::string>& createdPaths, HWND owner);

// The same, named after the last part of a folder path.
std::string add_to_new_folder_playlist(const std::wstring& folder,
    const std::vector<std::string>& createdPaths, HWND owner);

// Service playlists, used by the browse windows only (names are set in
// preferences; defaults RadioBrowser, Tunein, Icecast and RCAST). Appends `createdPaths` (the new .utag files) to the
// service's playlist, creating it when missing, and makes it active. Returns a
// one-line note for the results log. Main thread only.
enum class utag_service { radio_browser, tunein, icecast, rcast, live365, radio_net, web, search_all };
const char* utag_default_playlist_name(utag_service service);
std::string add_to_service_playlist(utag_service service,
    const std::vector<std::string>& createdPaths, HWND owner);

// Name of the playlist that gets the files made with "Create utag files" and "Add
// internet radio url and create utag" (set in preferences; default "New utags").
std::string utag_new_utags_playlist_name();

// Centres a popup window over its owner (or the foobar2000 main window), kept inside
// the monitor's work area. Call it at the start of WM_INITDIALOG.
void utag_center_dialog(HWND dlg);

// Where the .utag files of a search or import are written: the default folder
// itself (created when missing). There is no sub folder per search any more.
bool create_search_folder(const std::wstring& parent, const std::string& description,
    std::wstring& folder, DWORD& error);

// ---- Dialog entry points (utag_add_station.cpp / utag_radio_browser.cpp)
void utag_open_station_dialog(HWND owner);

// ---- The Import window (utag_import_window.cpp)
// File > Utag Input > Import...: one window with a tab for each import method
// (Radio Browser, TuneIn, Icecast). Every tab is a child dialog ("pane") made by
// one of the factories below, created the first time its tab is opened.
void utag_open_import(HWND owner);

constexpr int kUtagImportPaneWidth = 300;  // dialog units; every import pane has the same size
constexpr int kUtagImportPaneHeight = 150;

HWND utag_create_radio_import_pane(HWND parent);    // utag_radio_browser.cpp
HWND utag_create_tunein_import_pane(HWND parent);   // utag_tunein.cpp
HWND utag_create_icecast_import_pane(HWND parent);  // utag_icecast_browse.cpp

// A pane calls this when its import has started (or Esc was pressed): the Import
// window is hidden at once and closed.
void utag_import_window_close(HWND pane);

// ---- The unified Search window (utag_search_window.cpp)
// One window with a tab for each way of searching: All directories at once,
// Radio Browser, TuneIn, Icecast and RCAST. Every tab is a child dialog ("pane")
// made by one of the factories below, created the first time its tab is opened.
void utag_open_search(HWND owner);

constexpr int kUtagPaneWidth = 520;  // dialog units; every pane has the same size
constexpr int kUtagPaneHeight = 232;

HWND utag_create_search_all_pane(HWND parent);    // utag_search_all.cpp
HWND utag_create_radio_browse_pane(HWND parent);  // utag_radio_browse.cpp
HWND utag_create_tunein_pane(HWND parent);        // utag_tunein_browser.cpp
HWND utag_create_icecast_pane(HWND parent);       // utag_icecast_browse.cpp
HWND utag_create_rcast_pane(HWND parent);         // utag_rcast_browse.cpp
HWND utag_create_live365_pane(HWND parent);       // utag_live365.cpp
HWND utag_create_radionet_pane(HWND parent);      // utag_radionet.cpp
HWND utag_create_web_pane(HWND parent);           // utag_web.cpp (WebView2 browser)

// One Live365 station found by name (utag_live365.cpp).
struct live365_hit
{
    std::string name;
    std::string genres;      // "Rock, Classic Rock"
    std::string description;
    std::string logo;
    std::string url;         // first stream address
    std::string mountId;
    std::string codec;       // "MP3", "AAC" (empty when not given)
    int bitrate = 0;         // kbps, 0 when not given
    std::string homepage;    // the station's page on live365.com
    json station;            // Radio Browser shaped station object for the importer
};

// Searches Live365 by station name (HTTPS POST to api.live365.com). Safe to call from a
// worker thread. Returns false with `error` set on failure; nothing found is success.
bool live365_search_by_name(const std::string& query, abort_callback& abort,
    std::vector<live365_hit>& hits, std::string& error);

// One radio.net station (utag_radionet.cpp).
struct radionet_hit
{
    std::string id;          // radio.net's id of the station (its slug)
    std::string name;
    std::string genres;      // "Pop, News" (genres and topics)
    std::string city;
    std::string country;
    std::string language;
    std::string description;
    std::string logo;
    std::string website;     // the station's own site (empty when not given)
    std::string page;        // the station's page on radio.net
    std::string url;         // stream address; empty when the search answer had none
    std::string codec;       // "MP3", "AAC" (empty when not given)
    int bitrate = 0;         // kbps, 0 when not given
    json station;            // Radio Browser shaped station object for the importer
};

// Searches radio.net by name or keyword, up to maxResults stations (HTTPS GET to
// prod.radio-api.net). Safe to call from a worker thread. Returns false with `error` set
// on failure; nothing found is success.
bool radionet_search_by_name(const std::string& query, size_t maxResults, abort_callback& abort,
    std::vector<radionet_hit>& hits, std::string& error);

// Gets the stream address of the radio.net stations (station objects made by the search)
// that came without one, in a progress window on `owner`. Stations that still have none
// are removed from `stations` and counted in `note`. Returns false when cancelled.
// Main thread only.
bool radionet_resolve_stations(HWND owner, std::vector<json>& stations, std::string& note);

// The attribution line at the bottom-right of each tab ("Data from Radio Browser", a link
// to the directory's official page; utag_attribution.cpp). The Search window and the Search
// panel make it when a tab is created and place it every time the tab is laid out.
void utag_attribution_attach(HWND pane, int paneIndex);
void utag_attribution_place(HWND pane);

// A pane calls this when Esc / its close action should close the whole window.
void utag_search_window_close(HWND pane);

// The panes by index (the same tabs the Search window shows), so the Search window and
// the Search panel (utag_search_panel.cpp) always offer the same tabs.
int utag_search_pane_count();
const wchar_t* utag_search_pane_title(int index);
HWND utag_search_pane_create(int index, HWND parent);

// Window property set on the host window of the Search panel (Default UI element /
// Columns UI panel). A pane's close action does nothing inside a panel: there is no
// window of its own to close, and the root window is foobar2000's main window.
constexpr const wchar_t* kUtagPanelHostProp = L"foo_utag_panel_host";

// Settings a pane remembers between sessions. The Search window and the Search panel each
// have their own, so changing a column width in one does not change the other. A panel
// that has not saved anything yet starts from the window's settings.
enum class utag_pane_columns
{
    all,
    radio_browser,
    tunein,
    icecast,
    rcast,
    live365,
    radio_net
};

bool utag_pane_in_panel(HWND pane);
const char* utag_pane_columns_load(HWND pane, utag_pane_columns which);
void utag_pane_columns_save(HWND pane, utag_pane_columns which, const char* widths);
int utag_pane_services_load(HWND pane);          // ticked directories of the All tab (bit mask)
void utag_pane_services_save(HWND pane, int services);

// The Search window if it is open, visible and not minimized; otherwise null.
HWND utag_search_window_handle();

// Progress windows. foobar2000's own progress windows ("Loading Icecast directory...",
// "Importing stations...", "Fetching ...") do not open centered on the window the
// user is working in, so these wrap threaded_process::g_run_modal / g_run_modeless
// and centre the window that appears on that window (the Search window when it is
// open, else the window passed in, else the main window).
bool utag_run_modal(threaded_process_callback::ptr task, unsigned flags, HWND parent, const char* title);
void utag_run_modeless(threaded_process_callback::ptr task, unsigned flags, HWND parent, const char* title);

// One Icecast directory station that matched a search (utag_icecast_browse.cpp).
struct icecast_hit
{
    std::string name;
    std::string genre;
    std::string codec;
    std::string bitrate;
    json station; // .utag station object, as the Icecast importer builds it
};

// Searches the Icecast directory (downloaded once per session, then cached) for
// stations whose name, genre, codec, description or current song contain every
// word of `query`. Main thread only; may show a modal progress window. Returns
// false with `error` empty when the user cancelled, or with `error` set on failure.
bool icecast_search_directory(HWND parent, const std::string& query,
    std::vector<icecast_hit>& hits, std::string& error);

// One RCAST directory station that matched a search (utag_rcast_browse.cpp).
struct rcast_hit
{
    std::string name;
    json station; // basic directory data; rcast_import_stations adds the page details
    std::string song; // what the listing says is playing now ("" when missing or not usable)
};

// Searches the RCAST directory server-side and follows every result page.
// `status` (optional) receives progress text. Safe to call from a worker thread.
// Returns false with `error` set on failure; no matches is success with empty `hits`.
// Throws exception_aborted when the user aborts.
bool rcast_search_directory(const std::string& query, abort_callback& abort,
    threaded_process_status* status, std::vector<rcast_hit>& hits, std::string& error);

// Reads each station's RCAST page for its details (modal progress window), then
// starts the background import into a new sub folder of `folder`, like the RCAST
// browse window does. `searchAllPlaylist` true: the files are appended to the
// "Search all" playlist instead of a new playlist. Main thread only. Returns
// false if the user cancelled.
bool rcast_import_stations(HWND parent, std::vector<json> stations,
    const std::wstring& folder, const std::string& description,
    bool searchAllPlaylist = false);
// utag_artwork.cpp: modeless "Station logo" window (drop an image file or image
// URL on it, or Browse). `utagPaths` are foobar2000 paths of .utag files.
void utag_open_logo_dialog(HWND owner, const std::vector<std::string>& utagPaths);

// Small in-memory dialog template (no .rc file needed).
class dialog_template
{
public:
    void begin(DWORD style, short x, short y, short cx, short cy,
        const wchar_t* title, const wchar_t* font, WORD fontSize)
    {
        put<DWORD>(style | DS_SETFONT);
        put<DWORD>(0);
        countPos_ = buf_.size();
        put<WORD>(0); // item count, patched in data()
        put<short>(x); put<short>(y); put<short>(cx); put<short>(cy);
        put<WORD>(0); // no menu
        put<WORD>(0); // default dialog class
        put_str(title);
        put<WORD>(fontSize);
        put_str(font);
    }

    void item(WORD cls, DWORD style, short x, short y, short cx, short cy,
        WORD id, const wchar_t* text)
    {
        align(4);
        put<DWORD>(style | WS_CHILD | WS_VISIBLE);
        put<DWORD>(0);
        put<short>(x); put<short>(y); put<short>(cx); put<short>(cy);
        put<WORD>(id);
        put<WORD>(0xFFFF);
        put<WORD>(cls);
        put_str(text);
        put<WORD>(0); // no creation data
        ++count_;
    }

    const DLGTEMPLATE* data()
    {
        std::memcpy(buf_.data() + countPos_, &count_, sizeof(WORD));
        return reinterpret_cast<const DLGTEMPLATE*>(buf_.data());
    }

private:
    void align(size_t a)
    {
        while (buf_.size() % a) buf_.push_back(0);
    }

    template <typename T>
    void put(T value)
    {
        align(sizeof(T) < 4 ? sizeof(T) : 4);
        const BYTE* p = reinterpret_cast<const BYTE*>(&value);
        buf_.insert(buf_.end(), p, p + sizeof(T));
    }

    void put_str(const wchar_t* text)
    {
        align(2);
        do { put<WORD>(static_cast<WORD>(*text)); } while (*text++);
    }

    std::vector<BYTE> buf_;
    size_t countPos_ = 0;
    WORD count_ = 0;
};
