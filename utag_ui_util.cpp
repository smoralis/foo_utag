#include "utag_ui.h"
#include "utag_theme.h"

#include <shlobj.h>

bool pick_folder(
    HWND owner,
    const std::wstring& startDir,
    std::wstring& result)
{
    IFileOpenDialog* dialog = nullptr;

    if (FAILED(CoCreateInstance(
        CLSID_FileOpenDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog))))
    {
        return false;
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(
        options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Choose a folder for the station files");

    // Open at the remembered folder.
    if (!startDir.empty())
    {
        IShellItem* folder = nullptr;

        if (SUCCEEDED(SHCreateItemFromParsingName(
            startDir.c_str(), nullptr, IID_PPV_ARGS(&folder))))
        {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    bool ok = false;

    if (SUCCEEDED(dialog->Show(owner)))
    {
        IShellItem* item = nullptr;

        if (SUCCEEDED(dialog->GetResult(&item)))
        {
            PWSTR path = nullptr;

            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                result = path;
                CoTaskMemFree(path);
                ok = !result.empty();
            }

            item->Release();
        }
    }

    dialog->Release();
    return ok;
}

static void write_new_utf8_file(
    const std::wstring& fullPath,
    const std::string& contents)
{
    HANDLE file = CreateFileW(
        fullPath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    if (file == INVALID_HANDLE_VALUE)
        throw exception_io_data();

    DWORD written = 0;
    const BOOL ok = WriteFile(
        file,
        contents.data(),
        static_cast<DWORD>(contents.size()),
        &written,
        nullptr);

    CloseHandle(file);

    if (!ok || written != contents.size())
    {
        DeleteFileW(fullPath.c_str());
        throw exception_io_data();
    }
}

static bool is_existing_directory(const std::wstring& path)
{
    if (path.empty())
        return false;

    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Folder of foobar2000.exe, without a trailing backslash.
std::wstring foobar_install_dir()
{
    std::wstring buf(MAX_PATH, L'\0');
    for (;;)
    {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0)
            return {};
        if (n < buf.size())
        {
            buf.resize(n);
            break;
        }
        if (buf.size() >= 32768)
            return {};
        buf.resize(buf.size() * 2);
    }

    const size_t slash = buf.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : buf.substr(0, slash);
}

std::wstring resolve_folder_setting(const std::wstring& text)
{
    if (text.empty())
        return text;

    // Absolute: "C:\x", "C:x", UNC and device paths ("\\server\share", "\\?\C:\x").
    if (text.size() >= 2 && text[1] == L':')
        return text;
    if (text.size() >= 2 &&
        (text[0] == L'\\' || text[0] == L'/') &&
        (text[1] == L'\\' || text[1] == L'/'))
        return text;

    const std::wstring base = foobar_install_dir();
    if (base.empty())
        return text;

    std::wstring rel = text;
    std::replace(rel.begin(), rel.end(), L'/', L'\\');

    std::wstring joined;
    if (rel[0] == L'\\')
    {
        // Rooted on the drive (or share) foobar2000 runs from.
        std::wstring root((std::max<size_t>)(MAX_PATH, base.size() + 2), L'\0');
        if (!GetVolumePathNameW((base + L"\\").c_str(), root.data(), static_cast<DWORD>(root.size())))
            return text;
        root.resize(wcslen(root.c_str()));
        while (!root.empty() && root.back() == L'\\')
            root.pop_back();
        joined = root + rel;
    }
    else
    {
        joined = base + L"\\" + rel;
    }

    const DWORD needed = GetFullPathNameW(joined.c_str(), 0, nullptr, nullptr);
    if (needed == 0)
        return text;

    std::wstring full(static_cast<size_t>(needed), L'\0');
    const DWORD written = GetFullPathNameW(joined.c_str(), needed, full.data(), nullptr);
    if (written == 0 || written >= needed)
        return text;

    full.resize(written);
    return full;
}

// Returns the saved default folder, asking the user to choose one when none
// is saved yet (or the saved one no longer exists). `forcePick` always asks.
bool get_default_folder(std::wstring& folder, bool forcePick)
{
    std::wstring saved;

    try
    {
        if (g_cfg_default_dir.length() > 0)
            saved = resolve_folder_setting(
                trim_wide(utf8_to_wide(g_cfg_default_dir.get_ptr())));
    }
    catch (...)
    {
    }

    if (!forcePick && is_existing_directory(saved))
    {
        folder = saved;
        return true;
    }

    if (!pick_folder(core_api::get_main_window(), saved, folder))
        return false;

    g_cfg_default_dir.set_string(
        pfc::stringcvt::string_utf8_from_wide(folder.c_str()).get_ptr());
    return true;
}

bool pick_utag_save_path(
    HWND owner,
    const std::wstring& startDir,
    const std::wstring& suggestedName,
    std::wstring& result)
{
    IFileSaveDialog* dialog = nullptr;

    if (FAILED(CoCreateInstance(
        CLSID_FileSaveDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog))))
    {
        return false;
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT);
    dialog->SetTitle(L"Create utag file");

    const COMDLG_FILTERSPEC types[] = { { L"utag files (*.utag)", L"*.utag" } };
    dialog->SetFileTypes(1, types);
    dialog->SetFileTypeIndex(1);
    dialog->SetDefaultExtension(L"utag");
    dialog->SetFileName((suggestedName + L".utag").c_str());

    if (!startDir.empty())
    {
        IShellItem* folder = nullptr;

        if (SUCCEEDED(SHCreateItemFromParsingName(
            startDir.c_str(), nullptr, IID_PPV_ARGS(&folder))))
        {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    bool ok = false;

    if (SUCCEEDED(dialog->Show(owner)))
    {
        IShellItem* item = nullptr;

        if (SUCCEEDED(dialog->GetResult(&item)))
        {
            PWSTR path = nullptr;

            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr)
            {
                result = path;
                CoTaskMemFree(path);

                // The default extension is only added when none was typed; make sure.
                const size_t length = result.size();
                if (length < 5 || _wcsicmp(result.c_str() + length - 5, L".utag") != 0)
                    result += L".utag";

                ok = true;
            }

            item->Release();
        }
    }

    dialog->Release();
    return ok;
}

void write_utag_exact(const std::wstring& fullPath, const std::string& contents)
{
    HANDLE file = CreateFileW(fullPath.c_str(), GENERIC_WRITE, 0, nullptr,
        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        std::ostringstream message;
        message << "Could not create output file (Windows error " << GetLastError() << ").";
        throw std::runtime_error(message.str());
    }

    DWORD written = 0;
    const BOOL ok = WriteFile(file, contents.data(),
        static_cast<DWORD>(contents.size()), &written, nullptr);
    const DWORD writeError = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);

    if (!ok || written != contents.size())
    {
        std::ostringstream message;
        message << "Could not write output file (Windows error " << writeError << ").";
        throw std::runtime_error(message.str());
    }
}

// Writes `contents` to "<folder>\<safeName>.utag", adding " (2)", " (3)", ...
// when the name is taken (CREATE_NEW never overwrites). Returns false when no
// free name was found; throws std::runtime_error on I/O errors. `outputPath`
// always holds the last path that was tried.
bool write_unique_utag(
    const std::wstring& folder,
    const std::wstring& safeName,
    const std::string& contents,
    std::string& outputPath)
{
    for (unsigned suffix = 1; suffix <= 9999; ++suffix)
    {
        std::wstring filename = safeName;
        if (suffix > 1) filename += L" (" + std::to_wstring(suffix) + L")";
        filename += L".utag";

        std::wstring fullPath = folder;
        if (!fullPath.empty() && fullPath.back() != L'\\' && fullPath.back() != L'/')
            fullPath += L'\\';
        fullPath += filename;
        outputPath = wide_to_utf8(fullPath);

        HANDLE file = CreateFileW(fullPath.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            const DWORD error = GetLastError();
            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
                continue;
            std::ostringstream message;
            message << "Could not create output file (Windows error " << error << ").";
            throw std::runtime_error(message.str());
        }

        DWORD written = 0;
        const BOOL ok = WriteFile(file, contents.data(),
            static_cast<DWORD>(contents.size()), &written, nullptr);
        const DWORD writeError = ok ? ERROR_SUCCESS : GetLastError();
        CloseHandle(file);
        if (!ok || written != contents.size())
        {
            DeleteFileW(fullPath.c_str());
            std::ostringstream message;
            message << "Could not write output file (Windows error " << writeError << ").";
            throw std::runtime_error(message.str());
        }

        footuner_register_utag(fullPath, contents); // FooTuner's Station Directory, if wanted
        return true;
    }

    return false;
}

std::wstring read_dialog_text(HWND dlg, int id)
{
    const HWND edit = GetDlgItem(dlg, id);
    const int len = GetWindowTextLengthW(edit);
    if (len <= 0)
        return {};

    std::wstring text(static_cast<size_t>(len) + 1, L'\0');
    const int got = GetWindowTextW(edit, text.data(), len + 1);
    text.resize(got > 0 ? static_cast<size_t>(got) : 0);
    return text;
}

std::wstring trim_wide(const std::wstring& text)
{
    const wchar_t* ws = L" \t\r\n";
    const size_t first = text.find_first_not_of(ws);
    if (first == std::wstring::npos)
        return {};
    const size_t last = text.find_last_not_of(ws);
    return text.substr(first, last - first + 1);
}

// Creates a new sub folder of `parent` named after the search plus the date
// and time, e.g. "Radio Browser - jazz - top 100 - 2026-10-18 14-32-05", so
// every search gets its own folder. (In the unlikely case that two searches
// start within the same second, " (2)" is added.)
bool create_search_folder(const std::wstring& parent, const std::string& description,
    std::wstring& folder, DWORD& error)
{
    (void)description;

    // The .utag files of every search and import go straight into the default
    // folder: no sub folder per search any more. The folder is only created when
    // it does not exist yet.
    std::wstring root = parent;
    while (root.size() > 3 && (root.back() == L'\\' || root.back() == L'/'))
        root.pop_back();

    if (root.empty())
    {
        error = ERROR_BAD_PATHNAME;
        return false;
    }

    const DWORD attributes = GetFileAttributesW(root.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
    {
        const int result = SHCreateDirectoryExW(nullptr, root.c_str(), nullptr);
        if (result != ERROR_SUCCESS && result != ERROR_ALREADY_EXISTS && result != ERROR_FILE_EXISTS)
        {
            error = static_cast<DWORD>(result);
            return false;
        }
    }

    folder = root;
    return true;
}

// ---- small modal text prompt (shared by the browse windows)

namespace
{
    constexpr int kIdPrEdit = 1351;

    struct prompt_state
    {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::wstring text;
    };

    INT_PTR CALLBACK prompt_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
    {
        auto* state = reinterpret_cast<prompt_state*>(GetWindowLongPtrW(dlg, DWLP_USER));

        switch (msg)
        {
        case WM_INITDIALOG:
            state = reinterpret_cast<prompt_state*>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            utag_center_dialog(dlg);
            state->darkHooks.AddDialogWithControls(dlg);
            utag_theme_apply_font_to_dialog(dlg, utag_get_theme()); // the UI's font
            SetDlgItemTextW(dlg, kIdPrEdit, state->text.c_str());
            SendDlgItemMessageW(dlg, kIdPrEdit, EM_SETSEL, 0, -1);
            SetFocus(GetDlgItem(dlg, kIdPrEdit));
            return FALSE; // focus set manually

        case WM_COMMAND:
            if (LOWORD(wp) == IDOK && state != nullptr)
            {
                state->text = trim_wide(read_dialog_text(dlg, kIdPrEdit));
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
}

// Shows a one-line prompt. `value` is the initial text and receives the
// (trimmed) answer. Returns false if cancelled.
bool prompt_text(HWND owner, const wchar_t* title, const wchar_t* label, std::string& value)
{
    constexpr WORD kButton = 0x0080, kEdit = 0x0081, kStatic = 0x0082;

    dialog_template t;
    t.begin(WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME,
        0, 0, 260, 72, title, L"Segoe UI", 8);

    t.item(kStatic, SS_LEFT, 8, 8, 244, 20, 0xFFFF, label);
    t.item(kEdit, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 30, 244, 13, kIdPrEdit, L"");
    t.item(kButton, BS_DEFPUSHBUTTON | WS_TABSTOP, 148, 50, 50, 14, IDOK, L"OK");
    t.item(kButton, BS_PUSHBUTTON | WS_TABSTOP, 202, 50, 50, 14, IDCANCEL, L"Cancel");

    prompt_state state;
    try { state.text = utf8_to_wide(value); } catch (...) {}

    const INT_PTR result = DialogBoxIndirectParamW(
        core_api::get_my_instance(), t.data(), owner,
        prompt_proc, reinterpret_cast<LPARAM>(&state));

    if (result != IDOK)
        return false;

    value = wide_to_utf8(state.text);
    return true;
}

// ---- result reporting

namespace
{
    // Prints `text` to the console, one line per call; `title` leads the first.
    void console_lines(const char* title, const std::string& text)
    {
        bool first = true;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);)
        {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
                line.pop_back();
            if (line.empty())
                continue;

            if (first)
                console::formatter() << "foo_utag: " << title << ": " << line.c_str();
            else
                console::formatter() << "foo_utag:   " << line.c_str();
            first = false;
        }
    }
}

void report_result(const char* title, const std::string& details, const std::string& summary)
{
    if (g_cfg_result_popups)
    {
        popup_message::g_show(details.c_str(), title, popup_message::icon_information);
        return;
    }

    console_lines(title, utag_console_logging_enabled() ? details : summary);
}

// -----------------------------------------------------------------------------
// Service playlists
// -----------------------------------------------------------------------------

std::string utag_new_utags_playlist_name()
{
    std::string name = g_cfg_playlist_new_utags.get_ptr();

    const char* ws = " \t\r\n";
    const size_t first = name.find_first_not_of(ws);
    name = first == std::string::npos
        ? std::string()
        : name.substr(first, name.find_last_not_of(ws) - first + 1);

    return name.empty() ? std::string("New utags") : name;
}

void utag_center_dialog(HWND dlg)
{
    if (dlg == nullptr)
        return;

    HWND owner = GetWindow(dlg, GW_OWNER);
    if (owner == nullptr)
        owner = GetParent(dlg);
    if (owner != nullptr)
        owner = GetAncestor(owner, GA_ROOT);
    if (owner == nullptr || !IsWindowVisible(owner) || IsIconic(owner))
        owner = core_api::get_main_window();
    if (owner != nullptr && (!IsWindowVisible(owner) || IsIconic(owner)))
        owner = nullptr;

    RECT dialogRect = {};
    if (!GetWindowRect(dlg, &dialogRect))
        return;

    const int width = dialogRect.right - dialogRect.left;
    const int height = dialogRect.bottom - dialogRect.top;

    MONITORINFO monitor = { sizeof(monitor) };
    const HMONITOR handle = MonitorFromWindow(owner != nullptr ? owner : dlg, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(handle, &monitor))
        return;

    RECT around = monitor.rcWork;
    if (owner != nullptr)
        GetWindowRect(owner, &around);

    int x = (around.left + around.right - width) / 2;
    int y = (around.top + around.bottom - height) / 2;

    x = (std::max)(static_cast<int>(monitor.rcWork.left),
        (std::min)(x, static_cast<int>(monitor.rcWork.right) - width));
    y = (std::max)(static_cast<int>(monitor.rcWork.top),
        (std::min)(y, static_cast<int>(monitor.rcWork.bottom) - height));

    SetWindowPos(dlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// -----------------------------------------------------------------------------
// Progress windows centred on the window being worked in
// -----------------------------------------------------------------------------

namespace
{
    HHOOK g_progressHook = nullptr;
    int g_progressHookDepth = 0;
    HWND g_progressAround = nullptr;
    std::wstring g_progressTitle;

    // Centres `window` over `around` (or the work area of its monitor).
    void center_over_window(HWND window, HWND around)
    {
        RECT rect = {};
        if (window == nullptr || !GetWindowRect(window, &rect))
            return;

        const int width = rect.right - rect.left;
        const int height = rect.bottom - rect.top;

        MONITORINFO monitor = { sizeof(monitor) };
        const HMONITOR handle = MonitorFromWindow(around != nullptr ? around : window, MONITOR_DEFAULTTONEAREST);
        if (!GetMonitorInfoW(handle, &monitor))
            return;

        RECT target = monitor.rcWork;
        if (around != nullptr)
            GetWindowRect(around, &target);

        int x = (target.left + target.right - width) / 2;
        int y = (target.top + target.bottom - height) / 2;

        x = (std::max)(static_cast<int>(monitor.rcWork.left),
            (std::min)(x, static_cast<int>(monitor.rcWork.right) - width));
        y = (std::max)(static_cast<int>(monitor.rcWork.top),
            (std::min)(y, static_cast<int>(monitor.rcWork.bottom) - height));

        SetWindowPos(window, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    bool is_progress_window(HWND window)
    {
        if (window == nullptr || window == g_progressAround || GetAncestor(window, GA_ROOT) != window)
            return false;

        wchar_t cls[16] = {};
        GetClassNameW(window, cls, _countof(cls));
        if (_wcsicmp(cls, L"#32770") != 0)
            return false;

        wchar_t caption[256] = {};
        GetWindowTextW(window, caption, _countof(caption));
        return g_progressTitle.empty() || g_progressTitle == caption;
    }

    // Watches this thread's windows while a progress window is being opened: once the
    // window has been shown (so its own placement is done), it is moved to the centre.
    LRESULT CALLBACK progress_hook_proc(int code, WPARAM wp, LPARAM lp)
    {
        if (code >= 0)
        {
            const auto* message = reinterpret_cast<const CWPRETSTRUCT*>(lp);

            if (message != nullptr && message->message == WM_SHOWWINDOW && message->wParam != FALSE &&
                is_progress_window(message->hwnd) && GetPropW(message->hwnd, L"utag.centered") == nullptr)
            {
                SetPropW(message->hwnd, L"utag.centered", reinterpret_cast<HANDLE>(1));
                center_over_window(message->hwnd, g_progressAround);
            }
        }

        return CallNextHookEx(g_progressHook, code, wp, lp);
    }

    struct progress_scope
    {
        explicit progress_scope(HWND around, const char* title)
        {
            g_progressAround = around;

            try
            {
                g_progressTitle = title != nullptr ? utf8_to_wide(title) : std::wstring();
            }
            catch (...)
            {
                g_progressTitle.clear();
            }

            if (g_progressHookDepth++ == 0)
            {
                g_progressHook = SetWindowsHookExW(WH_CALLWNDPROCRET, progress_hook_proc,
                    nullptr, GetCurrentThreadId());
            }
        }

        ~progress_scope()
        {
            if (--g_progressHookDepth == 0 && g_progressHook != nullptr)
            {
                UnhookWindowsHookEx(g_progressHook);
                g_progressHook = nullptr;
            }

            // A window that opened without the hook seeing it (shown another way): find it by
            // its caption and centre it now.
            if (!g_progressTitle.empty())
            {
                const HWND window = FindWindowW(L"#32770", g_progressTitle.c_str());
                if (window != nullptr && IsWindowVisible(window) &&
                    GetCurrentThreadId() == GetWindowThreadProcessId(window, nullptr) &&
                    GetPropW(window, L"utag.centered") == nullptr)
                {
                    SetPropW(window, L"utag.centered", reinterpret_cast<HANDLE>(1));
                    center_over_window(window, g_progressAround);
                }
            }
        }

        progress_scope(const progress_scope&) = delete;
        progress_scope& operator=(const progress_scope&) = delete;
    };

    // The window the progress window is centred on, and the parent it is given.
    HWND progress_parent(HWND parent)
    {
        HWND root = parent != nullptr ? GetAncestor(parent, GA_ROOT) : nullptr;
        if (root == nullptr)
            root = core_api::get_main_window();
        return root;
    }

    HWND progress_around(HWND parent)
    {
        const HWND search = utag_search_window_handle();
        if (search != nullptr)
            return search;

        const HWND root = progress_parent(parent);
        return (root != nullptr && IsWindowVisible(root) && !IsIconic(root))
            ? root : core_api::get_main_window();
    }
}

bool utag_run_modal(threaded_process_callback::ptr task, unsigned flags, HWND parent, const char* title)
{
    const HWND root = progress_parent(parent);
    progress_scope scope(progress_around(parent), title);

    return threaded_process::g_run_modal(task, flags, root, title);
}

void utag_run_modeless(threaded_process_callback::ptr task, unsigned flags, HWND parent, const char* title)
{
    const HWND root = progress_parent(parent);
    progress_scope scope(progress_around(parent), title);

    threaded_process::g_run_modeless(task, flags, root, title);
}

const char* utag_default_playlist_name(utag_service service)
{
    switch (service)
    {
    case utag_service::tunein:  return "Tunein";
    case utag_service::icecast: return "Icecast";
    case utag_service::rcast:   return "RCAST";
    case utag_service::live365: return "Live365";
    case utag_service::radio_net: return "radio.net";
    case utag_service::web:     return "Web";
    case utag_service::search_all: return "Search all";
    default:                    return "RadioBrowser";
    }
}

namespace
{
    // playlist_add_locations() works asynchronously, so the items only exist once
    // the locations have been resolved. This notify appends them to the playlist
    // and then focuses (and selects) the first appended item.
    class append_and_focus_notify : public process_locations_notify
    {
    public:
        explicit append_and_focus_notify(std::string playlistName)
            : m_name(std::move(playlistName)) {
        }

        void on_completion(metadb_handle_list_cref items) override
        {
            if (items.get_count() == 0)
                return;

            try
            {
                static_api_ptr_t<playlist_manager> playlists;

                // Looked up again by name: the playlist may have moved (or been
                // removed) while the locations were being resolved.
                const t_size index = playlists->find_or_create_playlist(
                    m_name.c_str(), m_name.length());
                if (index == pfc_infinite)
                    return;

                const t_size first = playlists->playlist_get_item_count(index);
                playlists->playlist_insert_items(index, first, items, bit_array_false());

                playlists->set_active_playlist(index);
                playlists->playlist_set_focus_item(index, first);
                playlists->playlist_set_selection(index, bit_array_true(), bit_array_one(first));
                playlists->playlist_ensure_visible(index, first);
            }
            catch (...)
            {
            }
        }

        void on_aborted() override {}

    private:
        std::string m_name;
    };
}

std::string add_to_service_playlist(utag_service service,
    const std::vector<std::string>& createdPaths, HWND owner)
{
    std::string name;
    switch (service)
    {
    case utag_service::tunein:  name = g_cfg_playlist_tunein.get_ptr(); break;
    case utag_service::icecast: name = g_cfg_playlist_icecast.get_ptr(); break;
    case utag_service::rcast:   name = g_cfg_playlist_rcast.get_ptr(); break;
    case utag_service::live365: name = g_cfg_playlist_live365.get_ptr(); break;
    case utag_service::radio_net: name = g_cfg_playlist_radionet.get_ptr(); break;
    case utag_service::web:     name = g_cfg_playlist_web.get_ptr(); break;
    case utag_service::search_all: name = g_cfg_playlist_search_all.get_ptr(); break;
    default:                    name = g_cfg_playlist_radiobrowser.get_ptr(); break;
    }

    const char* ws = " \t\r\n";
    const size_t first = name.find_first_not_of(ws);
    name = first == std::string::npos
        ? std::string()
        : name.substr(first, name.find_last_not_of(ws) - first + 1);
    if (name.empty())
        name = utag_default_playlist_name(service);

    if (createdPaths.empty())
        return {};

    try
    {
        std::vector<pfc::string8> canonical;
        canonical.reserve(createdPaths.size());
        for (const auto& path : createdPaths)
        {
            pfc::string8 canonicalPath;
            filesystem::g_get_canonical_path(path.c_str(), canonicalPath);
            canonical.push_back(canonicalPath);
        }

        pfc::list_t<const char*> locations;
        for (const auto& path : canonical)
            locations.add_item(path.get_ptr());

        static_api_ptr_t<playlist_manager> playlists;

        // Reuse the playlist when it exists, otherwise create it; new entries
        // are appended to whatever is already in it.
        t_size index = playlists->find_or_create_playlist(name.c_str(), name.length());
        if (index == pfc_infinite)
            index = playlists->create_playlist(name.c_str(), name.length(), pfc_infinite);
        if (index == pfc_infinite)
            throw std::runtime_error("the playlist could not be created");

        playlists->set_active_playlist(index);

        // Resolve the locations in the background; when done the items are
        // appended and the first one gets the focus.
        process_locations_notify::ptr notify =
            new service_impl_t<append_and_focus_notify>(name);

        static_api_ptr_t<playlist_incoming_item_filter_v2> filter;
        filter->process_locations_async(locations,
            playlist_incoming_item_filter_v2::op_flag_no_filter |
            playlist_incoming_item_filter_v2::op_flag_delay_ui,
            nullptr, nullptr, owner, notify);

        return "Playlist: " + name + " (" + std::to_string(createdPaths.size()) +
            " entries appended)";
    }
    catch (const std::exception& e)
    {
        return "Could not add to the \"" + name + "\" playlist: " + e.what();
    }
    catch (...)
    {
        return "Could not add to the \"" + name + "\" playlist: unknown error.";
    }
}

std::string add_to_new_folder_playlist(const std::wstring& folder,
    const std::vector<std::string>& createdPaths, HWND owner)
{
    const size_t slash = folder.find_last_of(L"\\/");
    return add_to_new_playlist(
        wide_to_utf8(slash == std::wstring::npos ? folder : folder.substr(slash + 1)),
        createdPaths, owner);
}

std::string add_to_new_playlist(const std::string& requestedName,
    const std::vector<std::string>& createdPaths, HWND owner)
{
    if (createdPaths.empty())
        return {};

    try
    {
        const std::string playlistName = requestedName.empty() ? std::string("Imported stations") : requestedName;

        std::vector<pfc::string8> canonical;
        canonical.reserve(createdPaths.size());
        for (const auto& path : createdPaths)
        {
            pfc::string8 canonicalPath;
            filesystem::g_get_canonical_path(path.c_str(), canonicalPath);
            canonical.push_back(canonicalPath);
        }

        pfc::list_t<const char*> locations;
        for (const auto& path : canonical)
            locations.add_item(path.get_ptr());

        static_api_ptr_t<playlist_manager> playlists;
        const t_size index = playlists->create_playlist(
            playlistName.c_str(), playlistName.length(), pfc_infinite);
        if (index == pfc_infinite)
            throw std::runtime_error("playlist creation failed");
        playlists->set_active_playlist(index);
        playlists->playlist_add_locations(index, locations, true, owner);

        return "Playlist: " + playlistName + " (" +
            std::to_string(createdPaths.size()) + " entries)";
    }
    catch (const std::exception& e)
    {
        return std::string("Could not create the playlist: ") + e.what();
    }
}
