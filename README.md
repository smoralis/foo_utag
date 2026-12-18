# utag Input for foobar2000

`utag Input` is a foobar2000 input component that adds internet radio streams and other remote URLs to the Media Library as small `.utag` JSON files.

A `.utag` file stores a source URL and metadata. foobar2000 can scan and tag the file like a normal track, while playback is handled by the original URL or referenced audio file.

**Component name:** utag Input  
**DLL filename:** `foo_utag.dll`  
**Releases:** 32-bit and 64-bit

## Contents

- [Features](#features)
- [Installation](#installation)
- [The .utag file format](#the-utag-file-format)
- [Adding stations and files](#adding-stations-and-files)
- [Importing and browsing directories](#importing-and-browsing-directories)
- [The Search window and panel](#the-search-window-and-panel)
- [Tags and metadata](#tags-and-metadata)
- [Station logos and artwork](#station-logos-and-artwork)
- [Preferences](#preferences)
- [Playback behaviour](#playback-behaviour)
- [Technical notes and limitations](#technical-notes-and-limitations)
- [Building from source](#building-from-source)
- [Other resources](#other-resources)
- [License](#license)

## Features

- **Media Library support:** `.utag` files can be scanned without connecting to the stream.
- **Editable metadata:** tag changes are saved in the `.utag` JSON file.
- **Stream URL access:** the URL is available in Properties as the reserved `@` field and can be displayed with `%__@%`.
- **Multiple ways to add stations:** create files from playlist tracks, enter a stream URL, or import stations from Radio Browser, TuneIn and Icecast by search terms, or pick them in the Radio Browser, TuneIn, Icecast, RCAST and Live365 directories.
- **Directory search:** search all five supported directories together or browse each directory separately. Every tab credits its directory with a link to the official page.
- **Station artwork:** assign a logo manually or download the station favicon.
- **Playlist integration:** imported stations are added to configurable playlists.
- **Local audio references:** a `.utag` file can reference a local audio file without changing its embedded metadata.
- **Playback continuity:** an optional stream handoff can avoid reconnecting when the playing item is retagged.

## Installation

1. Obtain or build the component DLL, named `foo_utag.dll`.
2. Install it using the method appropriate for your foobar2000 setup.
3. Restart foobar2000 if required by the installation method.

The repository identifies the component as **utag Input** and checks for the filename `foo_utag.dll`. Releases are available for both 32-bit and 64-bit foobar2000.

## The `.utag` file format

A `.utag` file is a UTF-8 JSON file containing an array with exactly one object. The object must contain a non-empty string property named `@`, which holds the source URL.

### Example

```json
[
  {
    "@": "https://example.com/radio-stream",
    "name": "Example Radio",
    "title": "Example Radio",
    "genre": "Electronic",
    "description": "An example internet radio station"
  }
]
```

Replace the example URL with the actual stream URL.

### Fields

| Field | Description |
|---|---|
| `@` | Required source URL. Used for playback and reserved by the component; it is not an ordinary metadata tag. |
| `name` | Optional station display name. A non-empty value takes priority. |
| `display_name` | Fallback display name when `name` is missing or empty. |
| `title` | Optional title metadata. Defaults to the display name when not supplied. |
| `duration` | Optional length in seconds (for example `215.4`), used as the item's length. It is also shown as a `duration` tag. Written when a `.utag` file is created from a local audio file. |
| Other scalar fields | Exposed as metadata values. |
| Arrays of scalar values | Can represent multiple metadata values. |

Null values, nested objects and nested arrays are ignored when metadata is read.

**File limits:** files must be non-empty and no larger than 4 MiB. UTF-8 files with a BOM are accepted.

## Adding stations and files

There are several ways to create `.utag` files. Files created by the component are written to the configured default folder unless a command explicitly asks for another folder.

### Add a station by URL

1. Choose **File → Utag Input → Add internet radio url and create utag**.
2. Enter a full stream URL, for example `http://host:8000/stream`.
3. Optionally enter a station name.
4. Optionally enable **Search Radio Browser for this URL (use its station details)**.
5. Press **Create**.

The file is saved in the default folder. If no default folder has been set, foobar2000 asks you to choose one. The new file is added to the configured **New utags** playlist, which becomes active.

If the name field is empty, the component briefly connects to the stream to read its `icy-name` or `ice-name` response header. It reads the header only; it does not download audio.

- If a name is found, it is used for the station and filename.
- If the server responds but provides no name, the host and port are used.
- If the server cannot be reached, creation fails and the results window reports the error.
- If you enter a name yourself, no name lookup is needed, so an unreachable server does not prevent the file from being created.

When Radio Browser lookup is enabled and a match is found, its station details are used. Otherwise, the station's own details are used. The lookup choice is remembered.

Files are never overwritten. If a filename already exists, a number is added, for example `Station (2).utag`.

### Create `.utag` files from playlist tracks

1. Select one or more tracks in a playlist.
2. Open the playlist context menu.
3. Under **Tagging**, choose one of:
   - **Create utag files...** — choose a destination folder (the last folder used is remembered). When a single local audio file is selected, a **Save As** dialog opens instead, with the file name filled in, so you can name the file right there.
   - **Create utag files in default folder** — use the configured default folder without asking.
4. Check the results window for the output paths.
5. The created files are added to the configured **New utags** playlist, which becomes active.

If the default folder has not been set, or no longer exists, you are asked to choose one.

#### File names

A `.utag` file is named after the station name (`station` or `name` tag), else the track's title, else the audio file's name. Characters that Windows does not allow in file names are replaced by `_`, and a name that is already taken gets a numeric suffix (` (2)`, ` (3)`, ...).

For **local audio files** you can choose the name yourself:

- **Title formatting pattern:** in **Preferences → Tools → Utag Input → Messages and files → Local files**, enter a pattern such as `%artist% - %title%`. Path separators in the result are replaced by `_`, so the file always goes in the chosen folder. It is used by both commands, for local files only; streams keep the naming above. Leave it empty to keep the default. A track for which the pattern gives nothing falls back to the default name.
- **Save As dialog:** with **Create utag files...** and exactly one local audio file selected, the dialog is filled in with the pattern's result (or the default name) and you can type any name. If you pick a file that exists, you are asked before it is replaced.

The `name` tag inside the file is not affected by the file name pattern.

#### Radio Browser lookup

The preference **Look each URL up in Radio Browser when creating utag files from playlist tracks** is enabled by default.

When enabled, each track URL is looked up before the file is created:

- If a station is found, its Radio Browser details are used. Playlist metadata not supplied by Radio Browser is retained.
- If no station is found, or the lookup fails, the track's own tags are used and the result is reported.
- Lookups run in the background and can be cancelled with **Abort**. Files already created are kept.

The component derives the station name and title from the selected tracks and copies other metadata, including multi-value tags. It also adds `utag source` and, when the track has none, `album` = `Stream`.

**Local audio files are different:** for a local file the component copies only the track's own tags, as they are, plus `@` and `duration`. It does not add `name`, `title`, `utag source` or the `Stream` album, so nothing overrides the file's own `TITLE` or `ALBUM`, and no Radio Browser lookup is made for it. Existing files are not overwritten; duplicate names receive a numeric suffix.

Tracks that are already `.utag` files are skipped. Tracks without usable metadata may use a title- or URL-based filename.

### Tag existing `.utag` files from Radio Browser

1. Select one or more `.utag` items in a playlist or the Media Library.
2. Open the context menu and choose **Tagging → Search Radio Browser and tag**.
3. The component looks up each item's `@` URL in the background. Use **Abort** to cancel.

For each station found, Radio Browser's supplied fields replace the corresponding current values, including `name` and `title`. Fields not supplied by Radio Browser are kept. The `@` URL is never changed.

Items that are not found or whose lookup fails remain unchanged. The results window summarizes tagged, not found, skipped and failed items. The command appears only when a `.utag` item is selected.

### Add local audio files

A `.utag` file can also point to a local audio file. For example:

```json
[
  {
    "@": "file://C:\\Users\\Username\\Music\\Example.m4a",
    "TITLE": "Example Track",
    "ARTIST": "Example Artist",
    "ALBUM": "Example Album"
  }
]
```

The `@` field identifies the audio file. Playback, technical information and artwork are obtained from the referenced file.

When the playlist commands create a `.utag` file from a local audio file, the track's length is saved in the `duration` field (in seconds, to the millisecond), so the length is known without opening the audio file. Streams have no length, so no `duration` is written for them. Existing `.utag` files are not changed; add `"duration": 215.4` by hand if you want it.

#### Relative file references

The `@` value can be a path relative to the folder containing the `.utag` file. This is useful for portable libraries and external drives.

```json
[
  {
    "@": "..\\Audio\\Artist\\Example.m4a",
    "TITLE": "Example Track"
  }
]
```

Path rules:

- `..\Audio\Example.m4a` and `Audio/Example.m4a` are resolved relative to the `.utag` file's folder. Both slash styles work, and `..` moves up one folder.
- `\Audio\Example.m4a` (one leading backslash) is resolved from the root of the drive or share containing the `.utag` file.
- Absolute paths such as `file://C:\...`, `C:\...` and `\\server\share\...` continue to work.
- Stream URLs continue to work as before.

Playback, technical information and artwork use the resolved path. The text stored in `@` is never rewritten by Properties edits or tag saves.

The preference **Write local file references as paths relative to the .utag file when creating utag files** is under **Preferences → Tools → Utag Input → Messages and files**. It is off by default. When enabled, playlist creation commands use relative paths if the audio file and `.utag` folder are on the same drive or share. Otherwise, an absolute path is used.

Existing `.utag` files are not converted automatically. Edit `@` manually if you want to change a reference. Moving a `.utag` file without moving its referenced audio in the same relative layout can break the reference; the component does not rewrite `@` when files move.

#### Keeping metadata separate

Metadata edits are stored in the `.utag` JSON file, not in the referenced audio file. The original file's embedded tags remain unchanged.

Artwork is different: artwork reading is supported, but editing is delegated to the registered artwork editor for the referenced file. Depending on that editor and file format, an artwork change may modify the original audio file.

## Importing and browsing directories

The component supports five station directories:

- **Radio Browser**
- **TuneIn**
- **Icecast**
- **RCAST**
- **Live365**

You can import stations directly with **File → Utag Input → Import...** (one window with a **Radio Browser**, **TuneIn** and **Icecast** tab; press **Import** and the window closes while the import runs in the background; it remembers the tab you used last), or search and browse directories in **File → Utag Input → Search Directories...**. Every tab names the directory its stations come from at the bottom-right ("Data from ...", the All tab lists all of them); the name is a link to the directory's official web page (radio-browser.info, tunein.com, dir.xiph.org, dir.rcast.net, live365.com). RCAST and Live365 have no tab in the Import window; browse them in the Search window or search them from the All tab.

### Radio Browser

#### Import stations

Choose **File → Utag Input → Import...** and open the **Radio Browser** tab.

All filters are optional:

- **Name contains**
- **Tag / genre**
- **Country code** — two letters, such as `DE`
- **Codec** — for example `MP3` or `AAC+`
- **Min. bitrate (kbps)**
- **Maximum stations** — 1 to 5000; default 100

The **Show all...** buttons beside tag, country and codec fields open searchable lists and fill in the selected value.

Press **Import**. If no default folder is configured, you are asked to select one. The dialog does not block foobar2000; importing runs in the background and shows progress with an **Abort** button.

Files are written directly into the default folder. No subfolder is created. Existing files are never overwritten; duplicate filenames receive a number. Nothing is created if no stations are found or the download fails.

The importer retrieves the most-clicked working stations that match the filters and skips broken stations. It tries `de1.api.radio-browser.info` first, then the `de2`, `nl1` and `at1` mirrors.

Each file includes the stream URL (`url_resolved`, or `url` if that is empty) as `@`, plus available fields such as `name`, `title`, `genre`, `country`, `countrycode`, `language`, `codec`, `bitrate`, `homepage`, `favicon` and `stationuuid`.

Stations without a name or an HTTP(S) URL are skipped. A stream URL repeated earlier in the same search is also skipped.

When the import finishes, the files are added to a new playlist named after the search, for example `Radio Browser - jazz - DE - 128+ kbps - top 100`. That playlist becomes active. The results window lists up to 60 stations in detail and summarizes all results. If Radio Browser cannot be reached, no files are created and an error is shown.

#### Browse stations

1. Open **File → Utag Input → Search Directories...**.
2. Select the **Radio Browser** tab.
3. Choose an entry from the home list:
   - **Most clicked**
   - **Most voted**
   - **Trending now**
   - **Recently added or changed**
   - **Tag...**, **Country...**, **Language...** or **Codec...**
   - **Search by name...**
4. Select stations and choose **Import selected**, or double-click a station to import it.

The picker lists have filter boxes. For a name search, type part of the station name and press **Enter**; **Esc** clears the search. Starting a new search replaces the current results, while **Back** returns to the list from which you started.

Lists show matching working stations (up to the list control's limit of 32,767) with codec, bitrate and country code. They are sorted by station name. Use **Back** and **Home** to navigate.

Imported files go to the default folder and are appended to the configured `RadioBrowser` playlist, which becomes active.

### TuneIn

#### Import stations

Choose **File → Utag Input → Import...** and open the **TuneIn** tab.

1. Enter a search term.
2. Choose **Station name**, **Artist** or **Song title**.
3. Set **Max stations** (1 to 5000; default 25).
4. Press **Import**.

If needed, choose a default folder first.

The importer finds a stream for each station. It uses a direct URL when TuneIn provides one; otherwise, it uses the first stream in the station's `.pls` or `.m3u` playlist. Anything after `?` is removed from the stream URL. Stations without a usable stream are skipped and reported.

Each file includes `@`, `name`, `title`, `stream_tunein_id` and `favicon`, plus `codec` and `bitrate` when available. Files are saved in the default folder and added to a new playlist named after the search.

#### Optional station details

The preference **Look up station details when importing from TuneIn** is off by default. When enabled, an additional request is made for each station. Available fields include:

- `location` — city and state or country
- `description`
- `genre`
- `tunein_url`
- `country_region_id`

If details cannot be retrieved, the file is still created and the result notes the issue. This option makes imports noticeably slower.

#### Browse stations

Open **File → Utag Input → Search Directories...** and select **TuneIn**.

The home list includes:

- **Local**, **Music**, **Sports**, **Talk**
- **By location**, **By language**, **Best** and **Popular**
- **Genres**
- **My presets**
- **Search stations...**, **Search by artist...** and **Search by song title...**
- **Recommended stations for a list of artists...**
- **Recommendations for the playing station**

The first time you open **My presets**, the component asks for your TuneIn username and saves it. Use **Set TuneIn username...** to change it.

Search options are also available from the search box and its type selector: **Station**, **Artist**, **Song title** or **Recommend**. For **Recommend**, enter up to 10 artist names separated by commas. Press **Enter** to search and **Esc** to clear the box.

Recommendations for the playing station use the playing track's `%stream_tunein_id%` field, so this works with stations imported from TuneIn.

Entries beginning with `>` open another list. Select stations and choose **Import selected**, or double-click one station. Use **Back** and **Home** to navigate. Lists are sorted by station name within each section.

Imported files are appended to the configured `Tunein` playlist, which becomes active.

**Compatibility note:** TuneIn is accessed through its unofficial OPML web service. That service may change or stop working.

### Icecast

#### Import stations

Choose **File → Utag Input → Import...** and open the **Icecast** tab.

Enter search terms and set the maximum number of stations (1 to 5000; default 100). Search terms are matched against station name, genre, codec, description and current song.

Matching stations are saved in the default folder and added to a new playlist named after the search.

#### Browse stations

Open **File → Utag Input → Search Directories...** and select **Icecast**.

The directory is downloaded once per foobar2000 session and kept in memory. Type in the search box to filter the list as you type. Press **Enter** to move to the list and **Esc** to clear the search. **Refresh** downloads the directory again.

Select stations and choose **Import selected**, or double-click a station. Imported files are appended to the configured `Icecast` playlist, which becomes active.

You can optionally enable **Download the Icecast directory in the background when foobar2000 starts** in the **General** preferences tab. The component then starts a quiet download about three seconds after foobar2000 starts. If it fails, the first Icecast search downloads the directory as usual. A download you start manually before the background download finishes takes precedence.

The downloaded Icecast directory is not saved by the component.

### RCAST

#### Browse stations

Open **File → Utag Input → Search Directories...** and select **RCAST**.

The tab opens empty. Nothing is downloaded until you:

- Type a search and press **Enter** or **Search all**, or
- Choose **Browse all**.

Search uses the directory's server-side results and automatically follows all result pages. A very broad search may take some time; the progress window has an **Abort** button.

The search box also filters the displayed list as you type. Every word must appear in the station's name, genre or current song. Words from the previous search count as already matched. Press **Enter** or **Search all** to search the whole directory; press **Esc** to clear the box.

Select stations and choose **Import selected**, or double-click a station. During import, the component opens each selected station's page and saves available logo, website, description, genre and audio/stream details. Current-song information is not saved.

Imported files are appended to the configured `RCAST` playlist, which becomes active.

### Live365

#### Browse stations

Open **File → Utag Input → Search Directories...** and select **Live365**.

The tab opens empty. Type a station name, or choose a genre, and press **Enter** or **Search**:

- **Name only:** Live365 is searched by station name.
- **Genre only:** the genre box lists Live365's genres and sub-genres in A–Z order (for example `Rock > Classic Rock`); choosing one lists its stations.
- **Name and genre:** the name search is narrowed to stations whose genres match.

The genre list is downloaded once per foobar2000 session in the background, without a progress window, so the tab opens at once. Until it arrives the status line says so, and searching by name already works. If the download fails, the status line shows the error.

**Filtering the results:** once stations are listed, typing in the search box narrows them as you type. Each word you type must occur in the station's name, genres, format, bitrate or description (for example `jazz 128` or `mp3 smooth`). Press **Enter** to search Live365 for the text instead, or clear the box (**Esc**) to see all the results again. Importing and sorting work on the rows that are shown.

The list shows each station's name, genres, format (MP3 or AAC), bitrate and description. Click a column header to sort (Bitrate sorts by number); column widths are remembered. Select stations and choose **Import selected**, or double-click a station. Imported files are appended to the configured `Live365` playlist, which becomes active.

Each file gets the station's stream URL, genres, description, logo, format, bitrate and a link to its page on live365.com, plus the station's Live365 mount id. See [Tags provided by each directory](#tags-provided-by-each-directory).

### Web

The **Web** tab of **File → Utag Input → Search Directories...** is a small web browser for directories. It shows the page you visited last the next time it opens.

It needs the Microsoft Edge **WebView2 Runtime**, which is included with recent versions of Windows 10 and Windows 11. If it is missing, the tab says so; install the runtime from Microsoft.

Use the address bar (**Enter** or **Go**) and the **◀**, **▶** and **Reload** buttons as in any browser. Links that would open a new window open in the same tab. Cookies and the browser cache are kept in the `foo_utag\webview2` folder of your foobar2000 profile.

There are two ways to create a `.utag` file from a station on a page. Both are on the page's right-click menu, and the second is also the button at the bottom of the tab:

- **Create utag from this link:** right-click a link, or an audio or video element. Its address is used for the station; the link's text names it. If the address is a playlist (`.pls`, `.m3u` or `.asx`), the playlist is read and its first stream is used.
- **Create utag from the stream that is playing:** start a station in the page, then right-click it (or press **Create utag from playing stream**). The tab watches what the browser loads and remembers the last audio stream the page opened, together with what the server says about it: the station name, genre, bitrate and website from its ICY headers, and the format from its content type. The status line at the bottom shows what was found. Streams made of small pieces (HLS, DASH) are not picked up.

The file is created in the default utag folder and added to the playlist set for the **Web** tab in Preferences. It gets the station name, stream address, format and bitrate when known, genre, the page address as `homepage`, and `utag source` = `Web`.

Some sites do not allow their lists to be copied automatically. The Web tab only creates a file for the station you choose; check a site's terms before using what it offers.

## The Search window and panel

### Search window

Choose **File → Utag Input → Search Directories...** to open one window with seven tabs:

| Tab | Purpose |
|---|---|
| **All** | Search Radio Browser, TuneIn, Icecast, RCAST and Live365 together. |
| **Radio Browser** | Browse Radio Browser directly. |
| **TuneIn** | Browse TuneIn directly. |
| **Icecast** | Browse the Icecast directory. |
| **RCAST** | Search and browse RCAST. |
| **Live365** | Search Live365 by name or genre. |
| **Web** | A web browser for other directories: right-click a station to create a utag. |

Each tab displays a station list with columns appropriate to its directory. The Radio Browser tab shows name, codec, bitrate, clicks, votes, country and tags, and number columns (bitrate, clicks, votes and TuneIn's reliability) are right-aligned. Double-click a row to open it or import it. A tab is built, and its directory loaded, the first time you open it.

The window stays open while you continue using foobar2000. Imports and directory loading run in the background. Progress windows are centred over the Search window.

The window can be resized or maximized. Lists and search areas grow with it, while buttons stay at the bottom. Its size and maximized state are remembered. It cannot be made smaller than its initial size.

**Keyboard and window controls:**

- **Enter** acts on the active tab or search box.
- **Esc** clears the search box; when the box is empty, it closes the window.
- **Close** closes the window.

### The All tab

The **All** tab searches the supported directories in one combined list.

1. Enter a station name, genre or keyword.
2. Tick the directories to search.
3. Press **Enter** or **Search**.
4. Select one or more results and choose **Import selected**. You can also double-click a row or press **Enter** in the list.

Rows show the source (`[Radio Browser]`, `[TuneIn]`, `[Icecast]`, `[RCAST]` or `[Live365]`), station name and the genre, format, bitrate, clicks, votes, reliability, country and now-playing information the directory provides. Clicks and votes come from Radio Browser, and reliability (a percentage) from TuneIn; the other directories leave those cells empty. Results are sorted by station name initially.

#### How each directory is searched

- **Radio Browser:** searches station names.
- **TuneIn:** searches stations only.
- **Icecast:** matches every search word against station name, genre, codec, description and current song. The directory is downloaded the first time and kept for the session.
- **RCAST:** uses its server-side search and follows all result pages. A broad search can take time.
- **Live365:** searches station names. To list a genre, use the Live365 tab.

If two directories list the same stream, it appears once and the Radio Browser entry is preferred. TuneIn results are not deduplicated against the other directories because TuneIn does not provide a direct stream URL until import.

If one directory fails, the others can still return results. The status line identifies the failed directory.

#### Filters

Filters are applied to the combined results after the search. Leave a filter empty to disable it.

- **Country:** every entered word must match. Radio Browser uses the station's country name and code. Other directories (TuneIn, Icecast, RCAST and Live365) do not provide a country field, so the station name and description are searched instead.
- **Genre:** every entered word must match. Radio Browser uses tags; Icecast and Live365 use genre; RCAST uses the genre labels in its directory listing when available. TuneIn and RCAST entries without labels are matched against station name and description.
- **Bitrate min to max (kbps):** set either or both limits. Radio Browser, Icecast and Live365 provide bitrate values, so TuneIn and RCAST results are excluded when a bitrate filter is active.
- **Max results:** optionally limit the number of displayed stations. When no other filter is set, Radio Browser is also asked to return only that number to speed up large searches. The status line reports how many results were hidden and whether the list was capped.

#### Narrowing and refreshing results

After a search, the search box also filters the current table immediately. Every word you add must match somewhere in the row, such as its directory, station name, genre, codec, bitrate, country, now-playing text or description. Matching is case-insensitive.

Words from the original search count as matched. Removing added words, or clearing the box, restores the full search result. Press **Enter** or **Search** to run a new search using the current text.

The status line shows the number of visible results. **Select all** and **Import selected** act on the visible rows. **Esc** clears the box.

The **Now playing** column shows the current song when a directory supplies it. It reflects the information available when the list was loaded; a new search refreshes it. Radio Browser does not provide now-playing information.

#### Sorting and remembered settings

Click a column header to sort by that column; click it again to reverse the order. An arrow shows the current sort direction. Selected stations remain selected when sorting.

Unknown values in the number columns (Bitrate, Clicks, Votes and Reliability) appear first in ascending order and last in descending order. To show the highest known values first, sort the column in descending order.

Column widths and selected directory checkboxes are remembered. The other directory tabs also support column sorting and remember their widths. In Radio Browser and TuneIn, category and section entries stay in place while stations are sorted within their lists. Icecast and RCAST keep the selected sort order when refreshed or when another page is loaded.

#### Importing from All

All imported stations go into the default folder, with no subfolders. They are appended to one playlist, named `Search all` by default, rather than to separate service playlists. The playlist is created if needed and becomes active.

RCAST station pages are read for details before import. When several directories are selected, one background import runs per directory and stations are appended as each finishes.

### Other Search tabs

The Radio Browser, TuneIn, Icecast, RCAST and Live365 tabs use the browsing and import behaviour described in their respective sections. Their tables support column sorting, and are drawn with the colours of your user interface: every second row is slightly shaded and thin lines separate the columns. Selected stations remain selected when sorting.

### Search panel

The Search interface can also be added to your foobar2000 layout.

- **Default UI:** enable **Layout → Enable layout editing mode**, then add **Utag Search Directories** from the **Utility** category.
- **Columns UI:** add **Utag Search Directories** from the **Panels** category in **Preferences → Display → Columns UI → Layout**. This panel is only built when the Columns UI SDK header `columns_ui-sdk/ui_extension.h` is found at build time (see [Building from source](#building-from-source)).

The panel has the same seven tabs, lists and import behaviour as the Search window. Its size is controlled by the layout. The selected tab is saved.

Differences from the window:

- The panel has no **Close** button.
- **Esc** only clears the search box.
- The panel remembers its own column widths and, in the **All** tab, its own ticked directories, separate from the window's. A panel that has not saved anything yet starts from the window's. All panels share one set of these settings.
- The panel and window can be open at the same time.
- You can add more than one panel.

When UI colours or the list font change, the panel rebuilds its tabs to apply the new settings. This clears the displayed lists, but the downloaded Icecast directory remains loaded.

## Tags and metadata

### General tag behaviour

The component writes metadata to the `.utag` file. The `@` field is reserved for the source URL and is not written as an ordinary tag.

When tags are saved, standard fields handled by the component are replaced with the values supplied by foobar2000. Other JSON fields are retained unless they conflict with fields being rewritten.

A tag is written only when the provider supplies a non-empty value. Every `.utag` file created by the component receives:

- `utag source` — identifies the source directory or creation method.
- `album` — set to `Stream`.

An existing `album` value on a playlist track is kept when using **Create utag files**. Existing `utag source` values on playlist tracks are also kept.

For **Create utag files**:
- Radio Browser lookup found: `utag source` is `Radio Browser`.
- No Radio Browser match: `utag source` is `Playlist`.

For **Add internet radio url and create utag**:
- Radio Browser lookup used: `utag source` is `Radio Browser`.
- No lookup: `utag source` is `URL`.

Without a Radio Browser lookup, **Add internet radio url and create utag** writes `@`, `name` and `title`. **Create utag files** uses the playlist track's own tags.

### Tags provided by each directory

The table shows the fields written when a provider supplies a non-empty value.

| Tag | Radio Browser | Icecast | TuneIn | TuneIn with details | RCAST | Live365 |
|---|:---:|:---:|:---:|:---:|:---:|:---:|
| `@` (stream URL) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `name` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `title` (same as name) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `utag source` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `album` (`Stream`) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `genre` | ✓ | ✓ | — | ✓ | ✓ | ✓ |
| `country` | ✓ | — | — | — | — | — |
| `countrycode` | ✓ | — | — | — | — | — |
| `countryflag` | ✓ | — | — | — | — | — |
| `language` | ✓ | — | — | — | — | — |
| `codec` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `bitrate` | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| `homepage` | ✓ | ✓ | — | — | ✓ | ✓ |
| `favicon` (logo URL) | ✓ | — | ✓ | ✓ | ✓ | ✓ |
| `stationuuid` | ✓ | — | — | — | — | — |
| `stream_tunein_id` | — | — | ✓ | ✓ | — | — |
| `location` | — | — | — | ✓ | — | — |
| `description` | — | — | — | ✓ | ✓ | ✓ |
| `tunein_url` | — | — | — | ✓ | — | — |
| `country_region_id` | — | — | — | ✓ | — | — |
| `server_type` | — | — | — | — | ✓ | — |
| `listeners` | — | — | — | — | ✓ | — |
| `sample_rate` | — | — | — | — | ✓ | — |
| `audio_channels` | — | — | — | — | ✓ | — |
| `stream_source` | — | — | — | — | ✓ | — |
| `directory_url` | — | — | — | — | ✓ | — |
| `source` (`RCAST` or `Live365`) | — | — | — | — | ✓ | ✓ |
| `mount_id` | — | — | — | — | — | ✓ |

Additional details:

- **Radio Browser:** `genre` contains one value per directory tag. `countryflag` is generated from `countrycode`.
- **Icecast:** description and current-song information are used for searching but are not written to the `.utag` file. The importer uses the same tag writer as Radio Browser.
- **TuneIn:** `location`, `description`, `genre`, `tunein_url` and `country_region_id` require the optional station-details preference. TuneIn does not provide a country code, so no `countryflag` is generated.
- **RCAST:** station pages are read during import. Available page fields are saved, but now-playing information is not. Country and language are not inferred when the page does not provide them. `listeners` reflects the value at import time. `stream_source` stores the page's displayed **Audio source** (for example `live4.rcast.net:8176/stream`); the `stream.rcast.net` proxy is not used.
- **Live365:** `genre` contains one value per Live365 genre. `codec` (`MP3` or `AAC`) and `bitrate` come from the stream details Live365 lists for the station, and `homepage` is the station's page on live365.com (`https://live365.com/station/<name>-<mount id>`). `description` and `mount_id` are saved when Live365 provides them. Live365 gives no country or language.
- **Radio Browser tag lookup:** the Radio Browser column also describes **Search Radio Browser and tag**, **Add internet radio url and create utag** when lookup is enabled, and playlist creation when a lookup finds a station.

## Station logos and artwork

Station artwork is stored as a separate image file beside the `.utag` file. The image has the same base filename and one of these extensions: `.png`, `.jpg`, `.jpeg`, `.gif`, `.bmp`, `.webp` or `.svg`.

For example:

```text
Example Radio.utag
Example Radio.png
```

The component reads the sidecar image as artwork whether it was downloaded or assigned manually. The `.utag` JSON does not need a `favicon` field for artwork to appear.

### Assign or remove a logo

Select one or more `.utag` items in a playlist and choose **Tagging → Set station logo...**. The command opens the Station logo window.

You can:

- Drop an image file onto the window.
- Drop an HTTP or HTTPS image URL, or an image dragged from a web page.
- Choose **Browse...** to select an image.
- Choose **Get favicon** to download each station's `favicon` URL immediately, regardless of the automatic-download preference.
- Choose **Open homepage** to open the selected station's `homepage` tag in a browser. This is enabled only when exactly one selected station has an HTTP(S) homepage.
- Choose **Remove** to delete the logo image.

The favicon field is matched without regard to case (`favicon`, `Favicon`, `FAVICON`), but its value must be an HTTP(S) URL.

When multiple stations are selected, a dropped image is used for all of them. The component checks the image contents rather than trusting its filename, then saves it beside each `.utag` file with the correct extension. An older sidecar image for that station is replaced.

Images up to 32 MB are accepted. The preview depends on Windows being able to decode the format. SVG, and WebP on systems without the WebP extension, can still be saved and used as artwork even if no preview is shown.

**Note:** dropping an image onto the playlist itself is not supported. Use the Station logo window.

### Automatic favicon download

The preference **Download the favicon image during playback (saved next to the .utag file)** is off by default.

When enabled, the component downloads the URL stored in the `.utag` file's `favicon` field. The download:

- Runs asynchronously and should not delay playback initialization.
- Is saved beside the `.utag` file, using the same base filename and an extension inferred from the favicon URL.
- Does not replace an existing sidecar image, including a manually assigned logo.
- Uses a temporary file before publishing the completed image.

The built-in Album Art Viewer may cache artwork and may not refresh as soon as a download finishes.

### Moving, copying and deleting logos

By default, the component moves, copies or deletes a station's sidecar image along with its `.utag` file.

Use foobar2000 file operations such as **Move to...**, **Copy to...** and **Delete / Remove from disk**, or the File Operations component. The component follows file-operation notifications.

- A logo is moved after its `.utag` file reaches the destination.
- A logo is deleted after its `.utag` file is deleted.
- Existing artwork at the destination is never overwritten. The logo stays in its original location and a console message is written.
- A rename reported as a move also renames the logo.
- Disable **Move, copy and delete the logo image together with its .utag file...** in **Preferences → Tools → Utag Input** to leave logo images where they are.

This only works with tools that notify foobar2000 about file operations. Moving files directly in Explorer, or using a tool that does not send notifications, leaves the logo behind.

An existing logo is never replaced by an automatically downloaded favicon. The built-in Album Art Viewer may cache artwork; changing tracks or refreshing the viewer may be needed to show a new logo.

## Preferences

Open **Preferences → Tools → Utag Input**. The options are grouped into three tabs: **General**, **Playlists** and **Messages and files**.

### General

**Playback**
- **Reuse the running stream when the playing item is retagged:** enabled by default. See [Playback behaviour](#playback-behaviour).
- **Download the favicon image during playback:** disabled by default. See [Station logos and artwork](#station-logos-and-artwork).

**Radio Browser and TuneIn**
- **Look each URL up in Radio Browser when creating utag files from playlist tracks:** enabled by default.
- **Look up station details when importing from TuneIn:** disabled by default. Enabling it adds station details but makes imports slower.

**Station logos**
- **Move, copy and delete the logo image together with its .utag file...:** enabled by default.

**Icecast Directory**
- **Download the Icecast directory in the background when foobar2000 starts:** disabled by default. When enabled, foobar2000 starts a quiet download about three seconds after startup. This lets the Icecast and All tabs, and the Icecast importer, use the directory without waiting for the first search. If the background download fails, the first search downloads it normally. A download started manually before the background download finishes takes precedence.

**FooTuner**
- **When a .utag file is created for a stream, add the station to the FooTuner Station Directory:** disabled by default. When enabled, every `.utag` file foo_utag creates for a stream (from the Search window, the import commands, **Add internet radio url** or **Create utag files...**) is also entered in the Station Directory of FooTuner Pro, which keeps its stations in `<user-data>\stations\stations_catalog.json` (`<foobar2000 folder>\user-data` for a portable install, otherwise `<profile folder>\user-data`).
  - The entry has the station's name, stream address, genre, codec and bitrate. FooTuner's **m3u8** field is set to the `.utag` file itself, so FooTuner plays the station through foo_utag (with its tags and logo), and its "now playing" highlight finds the station.
  - A station that is already in the directory (same stream address, ignoring `http`/`https`, a trailing slash and a default port) keeps its name; it gets the `.utag` file as its m3u8, and an empty genre, format, bitrate or logo is filled in.
  - Local audio files are not stations and are not added.
  - Only an existing catalog is changed. If FooTuner has not been started yet there is none, and nothing is written (FooTuner would otherwise skip its starter stations).
  - Stations created in one go (an import) are written together, about a second and a half after the last one. FooTuner shows them the next time it reloads its catalog, which it does when it adds a station itself and otherwise within about a minute.

### Playlists

**Default folder**

The default folder is used by:

- **Create utag files in default folder**
- **Add internet radio url and create utag**
- The directory import commands

If no folder is configured, the component asks you to choose one when needed.

The folder box accepts absolute and relative paths:

- `..\Music\utags` or `Music\utags` is relative to the foobar2000 folder (the folder containing `foobar2000.exe`).
- `\Music\utags` (one leading backslash) is relative to the root of the drive on which foobar2000 runs.

These forms follow the drive if its letter changes, which is useful for portable installations on external drives. When **Browse...** selects a folder on the same drive as foobar2000, the component asks whether to store it as a relative path. You can also type a relative path directly.

**Playlist names**

You can configure the playlists used by each directory tab and by the creation commands. Defaults are:

| Purpose | Default playlist |
|---|---|
| Radio Browser tab | `RadioBrowser` |
| TuneIn tab | `Tunein` |
| Icecast tab | `Icecast` |
| RCAST tab | `RCAST` |
| Live365 tab | `Live365` |
| Web tab | `Web` |
| All tab | `Search all` |
| New files from playlist creation or Add by URL | `New utags` |

Leave a name empty to use its default. A playlist is created if it does not exist, and new stations are appended to it.

The **Import commands add to the playlists above, not to new playlists** option is off by default. When off, the **Import...** window creates a new playlist named after the search and date. When on, those imports append to the corresponding service playlist instead.

### Messages and files

**Messages**
- **Write messages to the foobar2000 console:** enabled by default.
- **Show a results window after import and create commands:** enabled by default. Errors are always shown. When disabled, a short summary is written to the console; if console messages are enabled, the full per-station details are written there too.

**Local files**
- **Write local file references as paths relative to the .utag file when creating utag files:** disabled by default. See [Relative file references](#relative-file-references).
- **File name of utag files made from local audio files:** a title formatting pattern, empty by default. See [File names](#file-names).

Each preferences tab scrolls when the window is too short and expands to the available width.

### Search-window colours and fonts

The Search window and Station logo window use the colours and list font of your foobar2000 interface.

- **Default UI:** uses the text, background and selection colours, plus the list font, from **Preferences → Display → Default User Interface**. Colours not overridden follow the system, including dark mode.
- **Columns UI:** uses the global Columns UI text, background and selection colours, plus the **Items** font.
- **Choose the source:** use **Preferences → Tools → Utag Input → Messages and files → Colours and fonts**. **Automatic** detects the active interface; other choices force Default UI, Columns UI or system colours.

Colours and fonts are read when a window opens. Close and reopen it to apply changes. Selected rows use the interface's selection colour. The chosen font is also used for labels, edit boxes, buttons and checkboxes, including the small pickers and prompts.

The windows keep their size. A font much larger than the dialog's default 8 pt Segoe UI may cause long labels or button text to be clipped.

## Playback behaviour

### Stream handoff when retagging

The preference **Reuse the running stream when the playing item is retagged (avoids a reconnect pause)** is enabled by default.

When enabled, the component temporarily keeps the current decoder when an input instance closes during playback. If a new instance for the same stream URL opens within approximately two seconds, it can reuse the existing decoder instead of opening a new stream connection.

If no new instance reuses the decoder within that handoff period, the decoder is released shortly afterward.

This is intended to reduce reconnects and audible pauses when retagging the currently playing item. Disable the preference if you want every reopened input to create a fresh decoder connection.

### Stream decoding

Stream decoding is handled by foobar2000's URL/file and input-decoder services. Whether a URL plays depends on the URL, the server and the decoders available in your foobar2000 installation.

The component does not connect to a stream during a Media Library metadata scan. Technical information is obtained from the decoder during playback. Live-stream metadata and technical details depend on the source and decoder.

## Technical notes and limitations

- `.utag` files are limited to 4 MiB.
- Playlist creation commands skip selected items whose paths already end in `.utag`.
- Radio Browser import requires an internet connection and uses the SDK's `http_client`. It fetches up to 5000 stations per run.
- Radio Browser URL lookup uses the `/json/stations/byurl` endpoint and tries the same mirrors as the importer.
- The browse windows add files using an asynchronous location lookup. Playlist focus is set after foobar2000 resolves the new `.utag` files.
- TuneIn import and browsing use `opml.radiotime.com` over HTTP. Its OPML service is unofficial and undocumented, so it may change or stop working.
- The station-name lookup reads HTTP response headers only. It cannot find a name when the server does not send `icy-name` or `ice-name`.
- Dark mode in the input box requires foobar2000 v2.0 or later. The folder chooser is a Windows dialog and follows the Windows theme.
- Live365 search and genres use Live365's web API (`api.live365.com`) over HTTPS from a worker thread. The genre list is loaded once per session in the background and is not saved by the component. The format of the API response may change.
- The Icecast directory is held in memory for the current session and is not saved by the component.
- Artwork display may be affected by foobar2000's Album Art Viewer cache.

## Building from source

The project is a C++ foobar2000 component. Build it with a compatible Windows C++ toolchain and foobar2000 SDK setup. The output filename must be `foo_utag.dll`.

### Dependencies

The source includes or uses:

- foobar2000 SDK header `SDK/foobar2000.h`
- `SDK/coreDarkMode.h` for dark mode support
- `nlohmann/json.hpp`
- Windows SDK headers and libraries, including `Ole32.lib`, `Shell32.lib` and `Urlmon.lib`
- `UxTheme.lib` and `Gdi32.lib` for the preferences page (linked through `#pragma comment`)
- Optional: the Columns UI SDK. Add the folder that contains `columns_ui-sdk` to the include path and build the SDK into the component. The component uses `columns_ui-sdk/colours.h` and `columns_ui-sdk/fonts.h` for Columns UI colours and fonts, and `columns_ui-sdk/ui_extension.h` for the Columns UI panel. Define `UTAG_NO_CUI_SDK` to build without Columns UI support; the Default UI element is still built, and a Columns UI setup falls back to the system colours.

The station-name lookup and Radio Browser and TuneIn features use the SDK `http_client` service. The SDK version must provide it.

The **Web tab** uses Microsoft Edge WebView2. The project lists the NuGet package `Microsoft.Web.WebView2` in `packages.config`; restore NuGet packages before building (in Visual Studio: right-click the solution, **Restore NuGet Packages**). The package version is set in `packages.config` and in the `foo_utag.vcxproj` import, so change both to use another version. The WebView2 loader is linked into the component (`WebView2LoaderPreference` = `Static`), so no extra DLL is shipped. If the linker reports a C runtime mismatch with the static loader, build the component with the static runtime (`/MT`) or set `WebView2LoaderPreference` to `Dynamic` and ship `WebView2Loader.dll` next to `foo_utag.dll`.

### Source files

| File | Purpose |
|---|---|
| `utag_component.cpp` | Component name, version, description and DLL filename check |
| `utag_input.cpp` | Reads `.utag` files, tagging and playback |
| `utag_album_art.cpp` | Artwork extractor and editor |
| `utag_favicon.cpp`, `utag_handoff.cpp` | Favicon download, sidecar image helpers, stream handoff and technical-info cache |
| `utag_artwork.cpp` | Manual station logos and Station logo window |
| `utag_fileops.cpp` | Moves, copies and deletes logo images with `.utag` files |
| `utag_context_menu.cpp`, `utag_mainmenu.cpp` | Playlist context menu and File menu commands |
| `utag_add_station.cpp` | Add a station by URL |
| `utag_radio_browser.cpp`, `utag_radio_browse.cpp` | Radio Browser import, browsing and URL lookup |
| `utag_icecast_browse.cpp` | Icecast import and browsing |
| `utag_rcast_browse.cpp` | RCAST browsing, pagination, filtering and stream import |
| `utag_web.cpp` | The Web tab: an Edge WebView2 browser and its right-click commands for creating utag files |
| `utag_live365.cpp` | Live365 API requests, the Live365 tab and the All tab's Live365 search |
| `utag_import_window.cpp` | The tabbed Import window (the tabs themselves are in the Radio Browser, TuneIn and Icecast files) |
| `utag_attribution.cpp` | The "Data from ..." attribution link at the bottom of each Search tab |
| `utag_search_all.cpp` | Combined All-tab search |
| `utag_search_window.cpp` | Search window, tabs and keyboard handling |
| `utag_search_panel.cpp` | Default UI and Columns UI Search panel |
| `utag_tunein.cpp`, `utag_tunein_api.cpp`, `utag_tunein_browser.cpp` | TuneIn import, API and browsing |
| `utag_prefs.cpp`, `utag_config.cpp` | Preferences page and saved settings |
| `utag_ui_util.cpp`, `utag_util.cpp` | Shared dialog, folder, playlist and helper functions |
| `utag_common.h`, `utag_ui.h`, `utag_radio.h`, `utag_tunein.h` | Shared headers |

Exact project-generation and build commands depend on the local SDK and build environment.

## Other resources

A Python script for creating `foo_utag` `.utag` files from the Radio Browser station directory:

https://gist.github.com/smoralis/562aba0d5d9740310d5f0a6044d6d3f8

## License

MIT License
