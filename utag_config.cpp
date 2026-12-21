#include "utag_common.h"

// -----------------------------------------------------------------------------
// When the playing item is retagged, foobar2000 closes the playing input and
// opens a new one, which reconnects the live stream (audible pause). With this
// option on, the closing instance parks its running decoder here for a few
// seconds, and a new instance for the same URL picks it up instead of
// reconnecting.
//
// Preferences > Tools > Utag Input. On by default.
// -----------------------------------------------------------------------------

// {1DE83138-5922-43DB-9226-CB9B059F8C1A}
static const GUID g_guid_cfg_handoff =
{ 0x1de83138, 0x5922, 0x43db, { 0x92, 0x26, 0xcb, 0x9b, 0x05, 0x9f, 0x8c, 0x1a } };

cfg_bool g_cfg_handoff(g_guid_cfg_handoff, true);

bool handoff_enabled()
{
    return g_cfg_handoff;
}


// Optional playback-time favicon download. The image is stored beside the
// .utag file, using the same basename and the favicon URL's file extension.
// {30D0CE54-00A8-4EF0-98FB-02E9906B9422}
static const GUID g_guid_cfg_favicon =
{ 0x30d0ce54, 0x00a8, 0x4ef0, { 0x98, 0xfb, 0x02, 0xe9, 0x90, 0x6b, 0x94, 0x22 } };

cfg_bool g_cfg_favicon(g_guid_cfg_favicon, false);

bool favicon_download_enabled()
{
    return g_cfg_favicon;
}

// {D65D2ADE-1652-4447-BD71-21BF4C86EE8D}
static const GUID g_guid_cfg_logging =
{ 0xd65d2ade, 0x1652, 0x4447, { 0xbd, 0x71, 0x21, 0xbf, 0x4c, 0x86, 0xee, 0x8d } };

cfg_bool g_cfg_logging(g_guid_cfg_logging, true);

bool utag_console_logging_enabled()
{
    return g_cfg_logging;
}

// Default output folder for automatic utag creation (persisted).
// {23AB3FAC-61AE-4376-A99C-0F044D60697F}
static const GUID g_guid_cfg_default_dir =
{ 0x23ab3fac, 0x61ae, 0x4376, { 0xa9, 0x9c, 0x0f, 0x04, 0x4d, 0x60, 0x69, 0x7f } };

cfg_string g_cfg_default_dir(g_guid_cfg_default_dir, "");

// {A933B14B-A0A7-44CB-9A5B-856E915DCF43}
static const GUID g_guid_cfg_tunein_username =
{ 0xa933b14b, 0xa0a7, 0x44cb, { 0x9a, 0x5b, 0x85, 0x6e, 0x91, 0x5d, 0xcf, 0x43 } };

// TuneIn username, used for "My presets" in the TuneIn browser.
cfg_string g_cfg_tunein_username(g_guid_cfg_tunein_username, "");

// {3836CE30-82CA-4EB4-BD55-DF1652C47A0B}
static const GUID g_guid_cfg_result_popups =
{ 0x3836ce30, 0x82ca, 0x4eb4, { 0xbd, 0x55, 0xdf, 0x16, 0x52, 0xc4, 0x7a, 0x0b } };

// Show the results window after import / create commands (errors always show).
cfg_bool g_cfg_result_popups(g_guid_cfg_result_popups, true);

// {C383DE37-BE45-4BFD-9DF8-8D8394D6429D}
static const GUID g_guid_cfg_tunein_details =
{ 0xc383de37, 0xbe45, 0x4bfd, { 0x9d, 0xf8, 0x8d, 0x83, 0x94, 0xd6, 0x42, 0x9d } };

// TuneIn import: look up location, description, genre and region per station.
cfg_bool g_cfg_tunein_details(g_guid_cfg_tunein_details, false);

// {86F235C6-6F5A-4CB4-A1C4-E2ECC4F773AD}
static const GUID g_guid_cfg_add_rb_lookup =
{ 0x86f235c6, 0x6f5a, 0x4cb4, { 0xa1, 0xc4, 0xe2, 0xec, 0xc4, 0xf7, 0x73, 0xad } };

// "Add internet radio url" window: look the URL up in Radio Browser first.
cfg_bool g_cfg_add_rb_lookup(g_guid_cfg_add_rb_lookup, false);

// {B2E4A7D1-5C38-4F69-8A0E-93D61F7C25B4}
static const GUID g_guid_cfg_ctx_rb_lookup =
{ 0xb2e4a7d1, 0x5c38, 0x4f69, { 0x8a, 0x0e, 0x93, 0xd6, 0x1f, 0x7c, 0x25, 0xb4 } };

// "Create utag files" playlist commands: look each URL up in Radio Browser
// first (same lookup as the "Add internet radio url" window).
cfg_bool g_cfg_ctx_rb_lookup(g_guid_cfg_ctx_rb_lookup, true);

// Playlists that the Radio Browser, TuneIn and Icecast imports append their
// results to (created when missing). An empty value means the default name.
// {5E1B8C42-7A93-4D05-B6F8-0C2D49E7A316}
static const GUID g_guid_cfg_playlist_radiobrowser =
{ 0x5e1b8c42, 0x7a93, 0x4d05, { 0xb6, 0xf8, 0x0c, 0x2d, 0x49, 0xe7, 0xa3, 0x16 } };

// {C47D2A95-3E18-4B60-91F4-A8B05D6E7F23}
static const GUID g_guid_cfg_playlist_tunein =
{ 0xc47d2a95, 0x3e18, 0x4b60, { 0x91, 0xf4, 0xa8, 0xb0, 0x5d, 0x6e, 0x7f, 0x23 } };

// {1F96E0B3-D825-4C7A-8E31-57B4C2A90D68}
static const GUID g_guid_cfg_playlist_icecast =
{ 0x1f96e0b3, 0xd825, 0x4c7a, { 0x8e, 0x31, 0x57, 0xb4, 0xc2, 0xa9, 0x0d, 0x68 } };

cfg_string g_cfg_playlist_radiobrowser(g_guid_cfg_playlist_radiobrowser, "RadioBrowser");
cfg_string g_cfg_playlist_tunein(g_guid_cfg_playlist_tunein, "Tunein");
cfg_string g_cfg_playlist_icecast(g_guid_cfg_playlist_icecast, "Icecast");

// {A41C2F76-9B53-4D18-8E62-7C1A5F903B24}
static const GUID g_guid_cfg_playlist_rcast =
{ 0xa41c2f76, 0x9b53, 0x4d18, { 0x8e, 0x62, 0x7c, 0x1a, 0x5f, 0x90, 0x3b, 0x24 } };

cfg_string g_cfg_playlist_rcast(g_guid_cfg_playlist_rcast, "RCAST");

// Playlist that receives the stations imported from the Live365 tab.
// {D6A2F3B1-48E7-4C90-B5D3-1F8C07A9E264}
static const GUID g_guid_cfg_playlist_live365 =
{ 0xd6a2f3b1, 0x48e7, 0x4c90, { 0xb5, 0xd3, 0x1f, 0x8c, 0x07, 0xa9, 0xe2, 0x64 } };

cfg_string g_cfg_playlist_live365(g_guid_cfg_playlist_live365, "Live365");

// Playlist that receives the stations imported from the radio.net tab.
// {6e313579-9f14-42dc-8943-06cb2eb7de4c}
static const GUID g_guid_cfg_playlist_radionet =
{ 0x6e313579, 0x9f14, 0x42dc, { 0x89, 0x43, 0x06, 0xcb, 0x2e, 0xb7, 0xde, 0x4c } };

cfg_string g_cfg_playlist_radionet(g_guid_cfg_playlist_radionet, "radio.net");

// Playlist that receives every station imported from the "All" tab of the Search
// window. {C27E8A15-3D96-4B04-A1F8-65B0D9E7234C}
static const GUID g_guid_cfg_playlist_search_all =
{ 0xc27e8a15, 0x3d96, 0x4b04, { 0xa1, 0xf8, 0x65, 0xb0, 0xd9, 0xe7, 0x23, 0x4c } };

cfg_string g_cfg_playlist_search_all(g_guid_cfg_playlist_search_all, "Search all");

// Playlist that receives the .utag files made with "Create utag files" and "Add
// internet radio url and create utag". Empty means the default, "New utags".
// {0AEFF2AA-234E-4589-B2EA-78265261D09E}
static const GUID g_guid_cfg_playlist_new_utags =
{ 0x0aeff2aa, 0x234e, 0x4589, { 0xb2, 0xea, 0x78, 0x26, 0x52, 0x61, 0xd0, 0x9e } };

cfg_string g_cfg_playlist_new_utags(g_guid_cfg_playlist_new_utags, "New utags");

// The "Import from..." commands (searches, presets such as a top 100) normally
// create a new playlist named after the search. With this on they append to the
// service's playlist set above (Radio Browser, TuneIn, Icecast, RCAST) instead.
// {AEAF7266-3DC3-4DDE-B65C-83641F31A1F2}
static const GUID g_guid_cfg_import_defined_playlists =
{ 0xaeaf7266, 0x3dc3, 0x4dde, { 0xb6, 0x5c, 0x83, 0x64, 0x1f, 0x31, 0xa1, 0xf2 } };

cfg_bool g_cfg_import_defined_playlists(g_guid_cfg_import_defined_playlists, false);

// Column widths (pixels, comma separated) of the result table in the "All" tab of
// the Search window, as last closed. Empty means the default widths.
// {978D9400-4057-4C60-8C26-E350AFCF7BC5}
static const GUID g_guid_cfg_search_all_columns =
{ 0x978d9400, 0x4057, 0x4c60, { 0x8c, 0x26, 0xe3, 0x50, 0xaf, 0xcf, 0x7b, 0xc5 } };

cfg_string g_cfg_search_all_columns(g_guid_cfg_search_all_columns, "");

// Which directory check boxes of the "All" tab are ticked, as last closed:
// bit 0 Radio Browser, 1 TuneIn, 2 Icecast, 3 RCAST. All four by default.
// {DF56DE9E-23BE-4932-8D61-6315570D227F}
static const GUID g_guid_cfg_search_all_services =
{ 0xdf56de9e, 0x23be, 0x4932, { 0x8d, 0x61, 0x63, 0x15, 0x57, 0x0d, 0x22, 0x7f } };

cfg_int g_cfg_search_all_services(g_guid_cfg_search_all_services, 63); // 6 directories

// Column widths (pixels, comma separated) of the result table of each Search window
// tab, as last closed. Empty means the default widths.
// {C951809B-D80D-4596-A92B-1DFA5EBBCE87}
static const GUID g_guid_cfg_rbb_columns =
{ 0xc951809b, 0xd80d, 0x4596, { 0xa9, 0x2b, 0x1d, 0xfa, 0x5e, 0xbb, 0xce, 0x87 } };
cfg_string g_cfg_rbb_columns(g_guid_cfg_rbb_columns, "");

// {0251448D-F14E-4A81-A918-7C4210B1D6B2}
static const GUID g_guid_cfg_tunein_columns =
{ 0x0251448d, 0xf14e, 0x4a81, { 0xa9, 0x18, 0x7c, 0x42, 0x10, 0xb1, 0xd6, 0xb2 } };
cfg_string g_cfg_tunein_columns(g_guid_cfg_tunein_columns, "");

// {124D1C3A-385D-4C5C-9FF5-E0C5D2011C83}
static const GUID g_guid_cfg_icecast_columns =
{ 0x124d1c3a, 0x385d, 0x4c5c, { 0x9f, 0xf5, 0xe0, 0xc5, 0xd2, 0x01, 0x1c, 0x83 } };
cfg_string g_cfg_icecast_columns(g_guid_cfg_icecast_columns, "");

// {62EC1926-3DD4-4B3A-9006-11790F757F49}
static const GUID g_guid_cfg_rcast_columns =
{ 0x62ec1926, 0x3dd4, 0x4b3a, { 0x90, 0x06, 0x11, 0x79, 0x0f, 0x75, 0x7f, 0x49 } };
cfg_string g_cfg_rcast_columns(g_guid_cfg_rcast_columns, "");

// Column widths of the Live365 tab (Search window / Search panel).
// {2AA0C4F5-7B6D-492A-9E1C-415441A6B59F}
static const GUID g_guid_cfg_live365_columns =
{ 0x2aa0c4f5, 0x7b6d, 0x492a, { 0x9e, 0x1c, 0x41, 0x54, 0x41, 0xa6, 0xb5, 0x9f } };
cfg_string g_cfg_live365_columns(g_guid_cfg_live365_columns, "");

// Column widths of the radio.net tab (Search window / Search panel).
// {9352bec6-33a4-490f-815d-e16528cfa14b}
static const GUID g_guid_cfg_radionet_columns =
{ 0x9352bec6, 0x33a4, 0x490f, { 0x81, 0x5d, 0xe1, 0x65, 0x28, 0xcf, 0xa1, 0x4b } };
cfg_string g_cfg_radionet_columns(g_guid_cfg_radionet_columns, "");

// File name pattern (title formatting) for .utag files made from local audio files.
// {42C3C913-E8BA-4848-8653-266627276D3C}
static const GUID g_guid_cfg_local_filename =
{ 0x42c3c913, 0xe8ba, 0x4848, { 0x86, 0x53, 0x26, 0x66, 0x27, 0x27, 0x6d, 0x3c } };
cfg_string g_cfg_local_filename(g_guid_cfg_local_filename, "");

// Playlist of the Web tab, and the page it showed last.
// {0EC8AF77-69B1-4338-A4AF-7F98D7B6DC03}
static const GUID g_guid_cfg_playlist_web =
{ 0x0ec8af77, 0x69b1, 0x4338, { 0xa4, 0xaf, 0x7f, 0x98, 0xd7, 0xb6, 0xdc, 0x03 } };
cfg_string g_cfg_playlist_web(g_guid_cfg_playlist_web, "Web");
// {B64D23C0-E46F-46F0-AF50-32FF145A6BA9}
static const GUID g_guid_cfg_web_url =
{ 0xb64d23c0, 0xe46f, 0x46f0, { 0xaf, 0x50, 0x32, 0xff, 0x14, 0x5a, 0x6b, 0xa9 } };
cfg_string g_cfg_web_url(g_guid_cfg_web_url, "https://www.internet-radio.com/");
// The directories saved in the Web tab (a JSON list of { name, url }); empty: the starter list.
// {4DE69FCE-681A-49F1-8231-03AC5EAB5989}
static const GUID g_guid_cfg_web_bookmarks =
{ 0x4de69fce, 0x681a, 0x49f1, { 0x82, 0x31, 0x03, 0xac, 0x5e, 0xab, 0x59, 0x89 } };
cfg_string g_cfg_web_bookmarks(g_guid_cfg_web_bookmarks, "");

// The Web tab's Mute checkbox.
// {B624673D-58F2-42B2-BFCC-DE8BA79E82A8}
static const GUID g_guid_cfg_web_muted =
{ 0xb624673d, 0x58f2, 0x42b2, { 0xbf, 0xcc, 0xde, 0x8b, 0xa7, 0x9e, 0x82, 0xa8 } };
cfg_bool g_cfg_web_muted(g_guid_cfg_web_muted, false);

// The Search panel (Default UI element / Columns UI panel) keeps its own copy of the
// settings the Search window keeps, so the two do not overwrite each other: the
// column widths of each tab and the ticked directories of the All tab. Empty (or
// -1) means the panel has none yet and starts from the window's.
// {A8191A76-76D2-4E0F-8AD3-F92CDA75521D}
static const GUID g_guid_cfg_panel_all_columns =
{ 0xa8191a76, 0x76d2, 0x4e0f, { 0x8a, 0xd3, 0xf9, 0x2c, 0xda, 0x75, 0x52, 0x1d } };
cfg_string g_cfg_panel_all_columns(g_guid_cfg_panel_all_columns, "");

// {1ADE25E0-B669-4DFF-8186-E879F97ADE94}
static const GUID g_guid_cfg_panel_rbb_columns =
{ 0x1ade25e0, 0xb669, 0x4dff, { 0x81, 0x86, 0xe8, 0x79, 0xf9, 0x7a, 0xde, 0x94 } };
cfg_string g_cfg_panel_rbb_columns(g_guid_cfg_panel_rbb_columns, "");

// {64B88C2E-B31F-405A-96D9-6697C0A8EFF5}
static const GUID g_guid_cfg_panel_tunein_columns =
{ 0x64b88c2e, 0xb31f, 0x405a, { 0x96, 0xd9, 0x66, 0x97, 0xc0, 0xa8, 0xef, 0xf5 } };
cfg_string g_cfg_panel_tunein_columns(g_guid_cfg_panel_tunein_columns, "");

// {921B462E-0663-435B-9B7E-E043349789E1}
static const GUID g_guid_cfg_panel_icecast_columns =
{ 0x921b462e, 0x0663, 0x435b, { 0x9b, 0x7e, 0xe0, 0x43, 0x34, 0x97, 0x89, 0xe1 } };
cfg_string g_cfg_panel_icecast_columns(g_guid_cfg_panel_icecast_columns, "");

// {977DCACE-0AE8-435B-93D9-79D4FFEA6590}
static const GUID g_guid_cfg_panel_rcast_columns =
{ 0x977dcace, 0x0ae8, 0x435b, { 0x93, 0xd9, 0x79, 0xd4, 0xff, 0xea, 0x65, 0x90 } };
cfg_string g_cfg_panel_rcast_columns(g_guid_cfg_panel_rcast_columns, "");

// {03E00D69-E424-4A68-9C3C-BD81839EEBAF}
static const GUID g_guid_cfg_panel_live365_columns =
{ 0x03e00d69, 0xe424, 0x4a68, { 0x9c, 0x3c, 0xbd, 0x81, 0x83, 0x9e, 0xeb, 0xaf } };
cfg_string g_cfg_panel_live365_columns(g_guid_cfg_panel_live365_columns, "");

// {d2fd5e3e-8ddb-4c7d-90b8-6f2e8b3f3951}
static const GUID g_guid_cfg_panel_radionet_columns =
{ 0xd2fd5e3e, 0x8ddb, 0x4c7d, { 0x90, 0xb8, 0x6f, 0x2e, 0x8b, 0x3f, 0x39, 0x51 } };
cfg_string g_cfg_panel_radionet_columns(g_guid_cfg_panel_radionet_columns, "");

// {A9BDF191-5C97-4881-BA2F-25FBA9BC69BC}
static const GUID g_guid_cfg_panel_search_all_services =
{ 0xa9bdf191, 0x5c97, 0x4881, { 0xba, 0x2f, 0x25, 0xfb, 0xa9, 0xbc, 0x69, 0xbc } };
cfg_int g_cfg_panel_search_all_services(g_guid_cfg_panel_search_all_services, -1);

// Move, copy and delete a station's logo image together with its .utag file
// when foobar2000 (File Operations, Remove from disk) does that to the .utag.
// {86953291-A2F5-4D4C-8603-AE4B4D121379}
static const GUID g_guid_cfg_logo_fileops =
{ 0x86953291, 0xa2f5, 0x4d4c, { 0x86, 0x03, 0xae, 0x4b, 0x4d, 0x12, 0x13, 0x79 } };

cfg_bool g_cfg_logo_fileops(g_guid_cfg_logo_fileops, true);

bool logo_fileops_enabled()
{
    return g_cfg_logo_fileops;
}

// Write local file references as paths relative to the .utag file when creating
// .utag files from playlist tracks (same drive only). Off by default.
// {5E1B7C42-9D3A-4F68-A0B1-7C2D8E94F613}
static const GUID g_guid_cfg_relative_refs =
{ 0x5e1b7c42, 0x9d3a, 0x4f68, { 0xa0, 0xb1, 0x7c, 0x2d, 0x8e, 0x94, 0xf6, 0x13 } };

cfg_bool g_cfg_relative_refs(g_guid_cfg_relative_refs, false);

bool relative_refs_enabled()
{
    return g_cfg_relative_refs;
}

// Which user interface's colors and fonts the lists follow:
// 0 automatic (from the main window), 1 Default UI, 2 Columns UI, 3 system.
// {7D2A9F14-3B68-4C05-9E71-A4C80B53D6E2}
static const GUID g_guid_cfg_theme_source =
{ 0x7d2a9f14, 0x3b68, 0x4c05, { 0x9e, 0x71, 0xa4, 0xc8, 0x0b, 0x53, 0xd6, 0xe2 } };

cfg_int g_cfg_theme_source(g_guid_cfg_theme_source, 0);

// Size of the Search window (outer size in pixels, as last closed) and whether it
// was maximized. Zero means "not stored yet": the window opens at its default size.
// {A4D81E57-62B3-4C9F-8E10-3B7F5A92D6C1}
static const GUID g_guid_cfg_search_width =
{ 0xa4d81e57, 0x62b3, 0x4c9f, { 0x8e, 0x10, 0x3b, 0x7f, 0x5a, 0x92, 0xd6, 0xc1 } };
// {1E95C3B8-7A40-4D26-B6F1-D08A2C47E953}
static const GUID g_guid_cfg_search_height =
{ 0x1e95c3b8, 0x7a40, 0x4d26, { 0xb6, 0xf1, 0xd0, 0x8a, 0x2c, 0x47, 0xe9, 0x53 } };
// {83F2A6D4-0C71-4B5E-9A38-E5D14B60C7A2}
static const GUID g_guid_cfg_search_maximized =
{ 0x83f2a6d4, 0x0c71, 0x4b5e, { 0x9a, 0x38, 0xe5, 0xd1, 0x4b, 0x60, 0xc7, 0xa2 } };

cfg_int g_cfg_search_width(g_guid_cfg_search_width, 0);
cfg_int g_cfg_search_height(g_guid_cfg_search_height, 0);
cfg_int g_cfg_search_maximized(g_guid_cfg_search_maximized, 0);

// Download the Icecast directory in the background when foobar2000 starts, so the
// Search window finds Icecast stations without waiting. Off by default.
// {B91D4E62-0A57-4C3F-8D26-E7F5A1C30B84}
static const GUID g_guid_cfg_icecast_preload =
{ 0xb91d4e62, 0x0a57, 0x4c3f, { 0x8d, 0x26, 0xe7, 0xf5, 0xa1, 0xc3, 0x0b, 0x84 } };

cfg_bool g_cfg_icecast_preload(g_guid_cfg_icecast_preload, false);

// Add every stream .utag that foo_utag creates to FooTuner's Station Directory
// (its stations_catalog.json). Off by default.
// {4F1B8C73-92D0-4A6E-B5E7-0C38D1A94F26}
static const GUID g_guid_cfg_footuner_sync =
{ 0x4f1b8c73, 0x92d0, 0x4a6e, { 0xb5, 0xe7, 0x0c, 0x38, 0xd1, 0xa9, 0x4f, 0x26 } };

cfg_bool g_cfg_footuner_sync(g_guid_cfg_footuner_sync, false);

// How many result pages of the RCAST directory a search follows (RCAST shows 60 stations
// per page). 0 = every page. {7B3E91D4-5C28-4F6A-A0D7-2E94C18B6F53}
static const GUID g_guid_cfg_rcast_max_pages =
{ 0x7b3e91d4, 0x5c28, 0x4f6a, { 0xa0, 0xd7, 0x2e, 0x94, 0xc1, 0x8b, 0x6f, 0x53 } };

cfg_int g_cfg_rcast_max_pages(g_guid_cfg_rcast_max_pages, 5);

// The Album tag of newly created .utag files is the station's name instead of "Stream".
// {2D8A5C17-6E93-4B40-9F1A-B7C3E0584D26}
static const GUID g_guid_cfg_album_station_name =
{ 0x2d8a5c17, 0x6e93, 0x4b40, { 0x9f, 0x1a, 0xb7, 0xc3, 0xe0, 0x58, 0x4d, 0x26 } };

cfg_bool g_cfg_album_station_name(g_guid_cfg_album_station_name, false);

// The Web tab: the ad blocking hosts blacklist and the sites whose colors are inverted.
// {A41F6D08-3B72-4E95-8C1D-5F0E27B9A364}
static const GUID g_guid_cfg_web_adblock =
{ 0xa41f6d08, 0x3b72, 0x4e95, { 0x8c, 0x1d, 0x5f, 0x0e, 0x27, 0xb9, 0xa3, 0x64 } };
// {6C09E2B5-D718-4A3F-B6E4-91A8D05C7F12}
static const GUID g_guid_cfg_web_blocklist =
{ 0x6c09e2b5, 0xd718, 0x4a3f, { 0xb6, 0xe4, 0x91, 0xa8, 0xd0, 0x5c, 0x7f, 0x12 } };
// {E83B5A71-0F46-4D2C-9A07-C2D61B48E5F9}
static const GUID g_guid_cfg_web_invert_hosts =
{ 0xe83b5a71, 0x0f46, 0x4d2c, { 0x9a, 0x07, 0xc2, 0xd6, 0x1b, 0x48, 0xe5, 0xf9 } };

cfg_bool g_cfg_web_adblock(g_guid_cfg_web_adblock, true);
cfg_string g_cfg_web_blocklist(g_guid_cfg_web_blocklist, "");
cfg_string g_cfg_web_invert_hosts(g_guid_cfg_web_invert_hosts, "");
