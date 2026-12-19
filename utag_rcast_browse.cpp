#include "utag_radio.h"
#include "utag_theme.h"
#include "utag_listview.h"

#include <regex>
#include <cstdlib>
#include <set>

// Add this macro near the top of the file, after includes if not already defined
#ifndef LOWOD
#define LOWOD LOWORD
#endif

// RCAST directory browser. RCAST does not publish a documented directory API;
// this provider reads the public HTML directory at https://dir.rcast.net/ and
// each station's page there. The stream.rcast.net/<station-id> proxy is never
// used: the "@" URL is the station's own listen stream (its "Audio source").
namespace
{
    constexpr int kIdRTitle = 1601, kIdRSearch = 1602, kIdRList = 1603;
    constexpr int kIdRStatus = 1604, kIdRSearchAll = 1605, kIdRBrowseAll = 1606;
    constexpr int kIdRImport = 1608, kIdRPrevious = 1609, kIdRNext = 1610;

    struct rcast_station { std::string name, url, page, genre, song; json data; };
    struct rcast_state {
        fb2k::CCoreDarkModeHooks darkHooks;
        std::vector<rcast_station> all;
        std::vector<size_t> visible;
        std::string filter; // text of the search box, as it narrows the table
        std::string query;  // text of the last server-side search (empty when browsing all)
        size_t page = 1;
        size_t pageCount = 1;
        bool browsingAll = false;
        utag_sort_state sort; // column the table is sorted by (header click)
    };

    std::wstring wide(const std::string& s) { try { return utf8_to_wide(s); } catch (...) { return {}; } }
    std::string trim_rc(const std::string& s) {
        const auto a = s.find_first_not_of(" \t\r\n"); if (a == std::string::npos) return {};
        return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
    }
    std::string url_encode(const std::string& value) {
        static const char hex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(value.size() * 3);
        for (unsigned char c : value) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
                out.push_back((char)c);
            }
            else {
                out.push_back('%');
                out.push_back(hex[c >> 4]);
                out.push_back(hex[c & 0x0F]);
            }
        }
        return out;
    }
    std::string html_decode(std::string s) {
        const std::pair<const char*, const char*> e[] = { {"&amp;","&"},{"&quot;","\""},{"&#39;","'"},{"&apos;","'"},{"&lt;","<"},{"&gt;",">"},{"&nbsp;"," "} };
        for (const auto& x : e) { size_t p = 0; while ((p = s.find(x.first, p)) != std::string::npos) { s.replace(p, strlen(x.first), x.second); p += strlen(x.second); } }

        // RCAST may HTML-entity-encode the zero-width formatting characters
        // inserted into the Audio source value (for example &#8288; or &#x2060;).
        // Decode numeric references before strip_invisible() runs.
        auto append_utf8 = [](std::string& out, unsigned long cp) {
            if (cp <= 0x7F) out.push_back(static_cast<char>(cp));
            else if (cp <= 0x7FF) {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0xFFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            } else if (cp <= 0x10FFFF) {
                out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        };
        std::string decoded;
        decoded.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            if (s[i] == '&' && i + 3 < s.size() && s[i + 1] == '#') {
                size_t end = s.find(';', i + 2);
                if (end != std::string::npos && end - i <= 12) {
                    const bool hex = i + 2 < end && (s[i + 2] == 'x' || s[i + 2] == 'X');
                    const size_t digits = i + (hex ? 3 : 2);
                    if (digits < end) {
                        std::string number = s.substr(digits, end - digits);
                        char* tail = nullptr;
                        const unsigned long cp = std::strtoul(number.c_str(), &tail, hex ? 16 : 10);
                        if (tail && *tail == '\0' && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
                            append_utf8(decoded, cp);
                            i = end + 1;
                            continue;
                        }
                    }
                }
            }
            decoded.push_back(s[i++]);
        }
        return decoded;
    }
    // dir.rcast.net hides zero-width characters inside the "Audio source" text
    // (U+200B-200D, U+2060-2064, U+FEFF) so it cannot be scraped; remove them.
    std::string strip_invisible(const std::string& s) {
        static const char* const bad[] = {
            "\xE2\x80\x8B", "\xE2\x80\x8C", "\xE2\x80\x8D", "\xE2\x81\xA0",
            "\xE2\x81\xA1", "\xE2\x81\xA2", "\xE2\x81\xA3", "\xE2\x81\xA4",
            "\xEF\xBB\xBF" };
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            bool skip = false;
            for (const char* b : bad) {
                if (s.compare(i, 3, b) == 0) { i += 3; skip = true; break; }
            }
            if (!skip) out.push_back(s[i++]);
        }
        return out;
    }
    std::string strip_tags(std::string s) {
        // Ignore scripts/styles: their source may contain duplicate label text
        // before the visible Quick info section in document order.
        s = std::regex_replace(s, std::regex(R"(<(script|style)\b[^>]*>[\s\S]*?</\1\s*>)", std::regex::icase), " ");
        s = std::regex_replace(s, std::regex("<[^>]*>"), " ");
        return trim_rc(strip_invisible(html_decode(s)));
    }
    std::string html_attribute(const std::string& tag, const char* attribute) {
        const std::regex attr(std::string(R"((?:^|\s))") + attribute + R"(\s*=\s*(["'])(.*?)\1)", std::regex::icase);
        std::smatch m;
        return std::regex_search(tag, m, attr) ? html_decode(m[2].str()) : std::string();
    }
    std::string meta_content(const std::string& html, const std::string& key) {
        const std::regex meta(R"(<meta\b[^>]*>)", std::regex::icase);
        for (std::sregex_iterator i(html.begin(), html.end(), meta), e; i != e; ++i) {
            const std::string tag = i->str();
            const auto property = html_attribute(tag, "property");
            const auto name = html_attribute(tag, "name");
            if (_stricmp(property.c_str(), key.c_str()) == 0 || _stricmp(name.c_str(), key.c_str()) == 0)
                return html_attribute(tag, "content");
        }
        return {};
    }
    std::string text_after_label(const std::string& plain, const std::string& label,
        const std::vector<std::string>& followingLabels) {
        const auto lower = lowercase_ascii(plain);
        const auto at = lower.find(lowercase_ascii(label));
        if (at == std::string::npos) return {};
        size_t begin = at + label.size();
        while (begin < plain.size() && (plain[begin] == ':' || plain[begin] == ' ' || plain[begin] == '\t')) ++begin;
        size_t end = plain.size();
        for (const auto& next : followingLabels) {
            const auto found = lower.find(lowercase_ascii(next), begin);
            if (found != std::string::npos && found < end) end = found;
        }
        return trim_rc(plain.substr(begin, end - begin));
    }
    void set_if_value(json& data, const char* key, const std::string& value) {
        const auto cleaned = trim_rc(value);
        if (!cleaned.empty()) data[key] = cleaned;
    }
    // The "Audio source" value exactly as the station page shows it, query string
    // included (for example host:port or host/path?token=...&x=y), with no scheme
    // added. This is what the .utag stream_source field holds.
    std::string extract_audio_source_text(const std::string& plain) {
        const std::vector<std::string> followingLabels = {
            "Secure playback URL", "More ways to listen", "Genres",
            "Audio format", "Reported bitrate", "Bitrate", "Content-Type",
            "Listeners now", "Audience", "Content & rights", "Links"
        };
        const std::regex hostLike(
            R"(^(?:https?://)?(?:(?:[A-Za-z0-9-]+\.)+[A-Za-z]{2,}|[0-9]{1,3}(?:\.[0-9]{1,3}){3})(?::[0-9]{1,5})?(?:[/?#]\S*)?$)",
            std::regex::icase);

        // There can be metadata/script copies of this label before the visible
        // Quick info row. Try each occurrence and accept only a complete URL token.
        const std::string lower = lowercase_ascii(plain);
        size_t labelAt = 0;
        while ((labelAt = lower.find("audio source", labelAt)) != std::string::npos) {
            size_t begin = labelAt + strlen("audio source");
            while (begin < plain.size() && (plain[begin] == ':' || plain[begin] == ' ' ||
                plain[begin] == '\t' || plain[begin] == '\r' || plain[begin] == '\n')) ++begin;
            size_t end = plain.size();
            for (const auto& next : followingLabels) {
                const auto found = lower.find(lowercase_ascii(next), begin);
                if (found != std::string::npos && found < end) end = found;
            }
            const std::string section = trim_rc(strip_invisible(plain.substr(begin, end - begin)));
            size_t pos = 0;
            while (pos < section.size()) {
                const size_t tokenStart = section.find_first_not_of(" \t\r\n", pos);
                if (tokenStart == std::string::npos) break;
                size_t tokenEnd = section.find_first_of(" \t\r\n", tokenStart);
                if (tokenEnd == std::string::npos) tokenEnd = section.size();
                const std::string token = strip_invisible(section.substr(tokenStart, tokenEnd - tokenStart));
                pos = tokenEnd;
                const std::string tokenLower = lowercase_ascii(token);
                if (tokenLower.find("stream.rcast.net") != std::string::npos ||
                    tokenLower.find("dir.rcast.net") != std::string::npos ||
                    tokenLower.find("www.rcast.net") != std::string::npos)
                    continue;
                if (std::regex_match(token, hostLike)) return token;
            }
            labelAt += strlen("audio source");
        }
        return {};
    }
    // The station's listen stream URL: the "Audio source" value from the dir.rcast.net
    // station page, e.g. live4.rcast.net:8176/stream. This goes in "@" and is what
    // plays. The stream.rcast.net/<id> proxy shown under "Links" is never used.
    // An explicit http(s):// scheme is kept; when the page shows none, HTTP is used
    // (the origin server is not assumed to support HTTPS).
    std::string extract_origin_stream(const std::string& plain) {
        std::string candidate = extract_audio_source_text(plain);
        if (candidate.empty()) return {};
        const std::string lower = lowercase_ascii(candidate);
        if (lower.rfind("http://", 0) != 0 && lower.rfind("https://", 0) != 0)
            candidate = "http://" + candidate;
        return candidate;
    }
    // Images that belong to RCAST's own site (header logo, share card, placeholder),
    // never to a station. The header logo is /templates/rcast/assets/img/logo/logo.webp.
    bool is_site_image(const std::string& url) {
        const std::string lower = lowercase_ascii(url);
        return lower.find("/templates/rcast/") != std::string::npos ||
            lower.find("/assets/img/logo/") != std::string::npos ||
            lower.find("rcast-share") != std::string::npos ||
            lower.find("noimage") != std::string::npos;
    }
    void enrich_station(json& data, const std::string& html) {
        const std::string plain = strip_tags(html);

        // RCAST's current station pages use the labels "Bitrate",
        // "Content-Type", "Audio source" and "Genres". Older label names are
        // accepted too. Now-playing is intentionally not imported.
        set_if_value(data, "description", meta_content(html, "og:description"));

        // og:image on RCAST may be the generic rcast-share.jpg. Do not store
        // that site-wide placeholder as the station's favicon/logo.
        std::string logo = meta_content(html, "og:image");
        if (logo.empty()) logo = meta_content(html, "twitter:image");
        if (logo.rfind("//", 0) == 0) logo = "https:" + logo;
        else if (logo.rfind("/", 0) == 0) logo = "https://dir.rcast.net" + logo;
        if (!logo.empty() && !is_site_image(logo))
            set_if_value(data, "favicon", logo);

        // Prefer an explicitly station-branded image if one is present in the
        // page HTML; skip generic RCAST chrome and share artwork.
        // Only looked at when the page's own social image did not give a logo.
        const std::regex images(R"(<img\b[^>]*>)", std::regex::icase);
        for (std::sregex_iterator i(html.begin(), html.end(), images), e; i != e && !data.contains("favicon"); ++i) {
            const std::string tag = i->str();
            const std::string alt = lowercase_ascii(html_attribute(tag, "alt"));
            const std::string cls = lowercase_ascii(html_attribute(tag, "class"));
            std::string candidate = html_attribute(tag, "src");
            if (candidate.empty()) candidate = html_attribute(tag, "data-src");
            if (candidate.empty()) continue;
            if (candidate.rfind("//", 0) == 0) candidate = "https:" + candidate;
            else if (candidate.rfind("/", 0) == 0) candidate = "https://dir.rcast.net" + candidate;
            if ((alt.find("logo") != std::string::npos || cls.find("logo") != std::string::npos ||
                alt.find("station") != std::string::npos || cls.find("station") != std::string::npos) &&
                !is_site_image(candidate)) {
                data["favicon"] = candidate;
                break;
            }
        }

        const std::vector<std::string> labels = {
            "Server type", "Bitrate", "Content-Type", "Audio source", "Genres",
            "Audio format", "Reported bitrate", "Primary genre",
            "Listeners now", "Sample rate", "Audio channels", "Station website",
            "Recently played", "Playlist history", "Stream information",
            "Stream source", "This station is played directly", "Links",
            "Website players & widgets"
        };

        set_if_value(data, "server_type", text_after_label(plain, "Server type", labels));

        std::string codec = text_after_label(plain, "Content-Type", labels);
        if (codec.empty()) codec = text_after_label(plain, "Audio format", labels);
        set_if_value(data, "codec", codec);

        std::string bitrate = text_after_label(plain, "Bitrate", labels);
        if (bitrate.empty()) bitrate = text_after_label(plain, "Reported bitrate", labels);
        std::smatch bm;
        if (std::regex_search(bitrate, bm, std::regex(R"((\d+))"))) {
            try { data["bitrate"] = std::stoi(bm[1].str()); }
            catch (...) {}
        }

        std::string genre = text_after_label(plain, "Genres", labels);
        if (genre.empty()) genre = text_after_label(plain, "Primary genre", labels);
        set_if_value(data, "genre", genre);

        auto listeners = text_after_label(plain, "Listeners now", labels);
        if (std::regex_search(listeners, bm, std::regex(R"((\d+))"))) {
            try { data["listeners"] = std::stoi(bm[1].str()); }
            catch (...) {}
        }
        set_if_value(data, "sample_rate", text_after_label(plain, "Sample rate", labels));
        set_if_value(data, "audio_channels", text_after_label(plain, "Audio channels", labels));

        // The listen stream URL (the page's "Audio source") is the playable URL
        // and goes in "@". The stream.rcast.net proxy is never used, not even as
        // a fallback: a station whose page shows no audio source gets no URL and
        // is skipped by the import instead of being given the proxy.
        const std::string listen = extract_origin_stream(plain);
        data.erase("url");
        data.erase("url_resolved");
        if (!listen.empty()) {
            data["url"] = listen;
            data["url_resolved"] = listen;
            data["origin_stream"] = listen;
        }
        set_if_value(data, "stream_source", extract_audio_source_text(plain));

        // RCAST's current page lists the broadcaster's external site under
        // "Links" without a "Visit website" label. Pick the first external
        // link, excluding RCAST, stream, map and listener-service links.
        const std::regex anchors(R"(<a\b[^>]*href\s*=\s*["'][^"']+["'][^>]*>[\s\S]*?</a>)", std::regex::icase);
        for (std::sregex_iterator i(html.begin(), html.end(), anchors), e; i != e; ++i) {
            const std::string tag = i->str();
            const std::string openTag = tag.substr(0, tag.find('>') + 1);
            std::string website = html_attribute(openTag, "href");
            const bool titled = lowercase_ascii(html_attribute(openTag, "title")).find("station website") != std::string::npos;
            if (website.empty()) continue;
            if (website.rfind("//", 0) == 0) website = "https:" + website;

            // Only accept an absolute web address as the broadcaster homepage.
            // RCAST includes consent links such as ?cookie_consent=decline and
            // other relative navigation links among its anchors; treating those
            // as homepages produces invalid values instead of the station site.
            const auto normalizedWebsite = lowercase_ascii(website);
            if (normalizedWebsite.rfind("http://", 0) != 0 &&
                normalizedWebsite.rfind("https://", 0) != 0) continue;
            const size_t authorityStart = website.find("://") + 3;
            const size_t authorityEnd = website.find_first_of("/?#", authorityStart);
            const std::string authority = website.substr(authorityStart,
                authorityEnd == std::string::npos ? std::string::npos : authorityEnd - authorityStart);
            if (authority.empty() || authority.find_first_of(" @\\") != std::string::npos) continue;
            const auto host = normalizedWebsite;
            if (!titled && (host.find("amazon.") != std::string::npos ||
                host.find("/sharer") != std::string::npos ||
                host.find("twitter.com/intent") != std::string::npos ||
                host.find("whatsapp.com") != std::string::npos ||
                host.find("t.me/share") != std::string::npos ||
                host.find("cdn-cgi") != std::string::npos)) continue;
            if (host.find("rcast.net") != std::string::npos ||
                host.find("stream1.") != std::string::npos ||
                host.find("listeners.") != std::string::npos ||
                host.find("map.rcast") != std::string::npos) continue;
            set_if_value(data, "homepage", website);
            break;
        }
    }
    bool fetch_url(const std::string& url, abort_callback& abort, std::string& body, std::string& error) {
        try {
            static_api_ptr_t<http_client> client;
            auto req = client->create_request("GET");
            req->add_header("Accept: text/html,application/xhtml+xml,*/*");
            req->add_header("User-Agent: foo_utag/1.0 (foobar2000 radio directory browser)");
            auto stream = req->run_ex(url.c_str(), abort);
            std::vector<char> buf(16384); std::string out;
            for (;;) { abort.check(); t_size n = stream->read(buf.data(), buf.size(), abort); if (!n)break; out.append(buf.data(), (size_t)n); if (out.size() > 8u * 1024u * 1024u) { error = "RCAST response exceeded 8 MB."; return false; } }
            if (out.empty()) { error = "RCAST returned an empty page."; return false; } body = std::move(out); return true;
        }
        catch (const exception_aborted&) { throw; }
        catch (const std::exception& e) { error = e.what(); }
        catch (...) { error = "Could not contact the RCAST directory."; } return false;
    }
    // The genre pills ("station-pills") of the station card that the link at `from`
    // belongs to, joined with ", ". Empty when the card has none.
    std::string listing_genres(const std::string& html, size_t from) {
        const size_t nextCard = html.find("js-station", from);
        const size_t pills = html.find("station-pills", from);
        if (pills == std::string::npos || (nextCard != std::string::npos && pills > nextCard))
            return {};
        const size_t end = html.find("</div>", pills);
        const std::string block = html.substr(pills,
            end == std::string::npos ? std::string::npos : end - pills);
        const std::regex pill(
            R"(<span\b[^>]*class\s*=\s*["'][^"']*\bpill\b[^"']*["'][^>]*>([\s\S]*?)</span>)",
            std::regex::icase);
        std::string genres;
        for (std::sregex_iterator i(block.begin(), block.end(), pill), e; i != e; ++i) {
            const std::string text = strip_tags((*i)[1].str());
            if (text.empty()) continue;
            if (!genres.empty()) genres += ", ";
            genres += text;
        }
        return genres;
    }
    // What the listing shows as playing now for the station card the link at `from`
    // belongs to. RCAST stations often send placeholders or page source instead of a
    // title, so those are dropped; empty then.
    std::string listing_song(const std::string& html, size_t from) {
        const size_t nextCard = html.find("js-station", from);
        const size_t marker = html.find("station-song", from);
        if (marker == std::string::npos || (nextCard != std::string::npos && marker > nextCard))
            return {};
        const size_t textStart = html.find('>', marker);
        if (textStart == std::string::npos) return {};
        const size_t textEnd = html.find("</p>", textStart);
        if (textEnd == std::string::npos) return {};
        const std::string song = strip_tags(html.substr(textStart + 1, textEnd - textStart - 1));
        if (song.empty() || song.size() > 150) return {};
        if (song.find_first_of("{}<>") != std::string::npos) return {};
        const std::string lower = lowercase_ascii(song);
        for (const char* junk : { "function", "gtag", "forbidden", "not found", "invalid mount", "unknown - track" })
            if (lower.find(junk) != std::string::npos) return {};
        if (song.find_first_not_of("0123456789 -:.") == std::string::npos) return {}; // "9999999 - 9999999"
        return song;
    }
    std::vector<rcast_station> parse_directory(const std::string& html) {
        std::vector<rcast_station> out;
        // Current RCAST directory links use /radio/<id>/<slug> on
        // dir.rcast.net. Retain support for the older /dir/<id> links.
        const std::regex link(
            R"(<a\b[^>]*href\s*=\s*["']((?:https?://(?:www\.|dir\.)?rcast\.net)?/(?:radio|dir)/(\d+)(?:/([^"']*))?)["'][^>]*>([\s\S]*?)</a>)",
            std::regex::icase);
        for (std::sregex_iterator i(html.begin(), html.end(), link), e; i != e; ++i) {
            const std::string href = (*i)[1].str();
            const std::string id = (*i)[2].str();
            if (id.empty()) continue;

            rcast_station s;
            s.name = strip_tags((*i)[4].str());
            if (s.name.empty() || s.name.size() > 300) continue;

            // Always use the dir.rcast.net station page, whichever host or the
            // older /dir/<id> form the link used.
            s.page = "https://dir.rcast.net/radio/" + id;
            if (!(*i)[3].str().empty() && (*i)[3].str().find_first_of("?#") == std::string::npos)
                s.page += "/" + (*i)[3].str();
            // No stream URL is known yet: the listen stream is read from the
            // station page when the station is imported. `url` only identifies
            // the station until then; it is never the stream.rcast.net proxy.
            s.url = s.page;
            s.data = json::object();
            s.data["name"] = s.name;
            s.data["url"] = s.url;
            // Do not set homepage to the directory page; the actual broadcaster
            // homepage is extracted from the station detail page.
            s.data["source"] = "RCAST";
            s.data["directory_url"] = s.page;

            // The listing shows each station's genres as small labels; the station
            // page (read at import) replaces them with its own genre when it has one.
            s.genre = listing_genres(html, static_cast<size_t>(i->position() + i->length()));
            set_if_value(s.data, "genre", s.genre);
            s.song = listing_song(html, static_cast<size_t>(i->position() + i->length()));

            bool duplicate = false;
            for (const auto& old : out) if (old.url == s.url) { duplicate = true; break; }
            if (!duplicate) out.push_back(std::move(s));
        }
        std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
            return compare_names(a.name, b.name) < 0;
            });
        return out;
    }
    const char* const kRcastNoStations =
        "No stations were found. RCAST may have changed its directory HTML.";

    // Downloads the RCAST directory; for a search it follows every result page.
    // `status` may be null. Sets `error` on failure (also when nothing is found).
    void load_directory(const std::string& query, abort_callback& abort,
        threaded_process_status* status, std::vector<rcast_station>& items, std::string& error,
        size_t requestedPage = 1, size_t* detectedPageCount = nullptr) {
        const auto note = [&](const std::string& text) {
            if (status) status->set_item(text.c_str());
            };
        note(query.empty() ? "Downloading RCAST directory..." : "Searching all RCAST stations...");
        std::string firstPage;
        auto make_url = [&](size_t page) {
            // https://dir.rcast.net/radio?p=<page>[&q=<text>]  (page size is set by RCAST)
            std::string url = "https://dir.rcast.net/radio?p=" + std::to_string(page);
            if (!query.empty()) url += "&q=" + url_encode(query);
            return url;
            };
        if (!fetch_url(make_url(requestedPage), abort, firstPage, error)) return;
        note("Reading RCAST stations...");
        try {
            items = parse_directory(firstPage);
            size_t pageCount = 1;
            const std::string plain = strip_tags(firstPage);
            std::smatch pagesMatch;
            if (std::regex_search(plain, pagesMatch, std::regex(R"(Showing\s+(\d+)\s+to\s+(\d+)\s+of\s+(\d+))", std::regex::icase))) {
                try {
                    const size_t first = std::stoul(pagesMatch[1].str());
                    const size_t last = std::stoul(pagesMatch[2].str());
                    const size_t total = std::stoul(pagesMatch[3].str());
                    const size_t perPage = last >= first ? last - first + 1 : 0;
                    if (perPage > 0) pageCount = std::min<size_t>(5000, (total + perPage - 1) / perPage);
                } catch (...) {}
            }
            else if (std::regex_search(plain, pagesMatch, std::regex(R"(Page\s+\d+\s+of\s+(\d+))", std::regex::icase))) {
                try { pageCount = std::min<size_t>(5000, std::stoul(pagesMatch[1].str())); } catch (...) {}
            }
            // Also recognize numbered pagination links when the directory omits
            // its textual "Showing ... of ..." summary.
            const std::regex pageLink(R"([?&]p=(\d+))", std::regex::icase);
            for (std::sregex_iterator i(firstPage.begin(), firstPage.end(), pageLink), e; i != e; ++i) {
                try { const size_t linkedPage = std::min<size_t>(5000, std::stoul((*i)[1].str())); if (linkedPage > pageCount) pageCount = linkedPage; } catch (...) {}
            }
            if (detectedPageCount) *detectedPageCount = pageCount;
            // RCAST paginates its HTML results. For a search, follow the result pages
            // automatically, up to the number set in the preferences (0 = all of them),
            // without manual Previous/Next controls.
            // Browse-all intentionally remains a quick first-page view.
            if (!query.empty() && requestedPage == 1) {
                const int configuredPages = static_cast<int>(g_cfg_rcast_max_pages);
                const size_t lastPage = configuredPages > 0
                    ? std::min<size_t>(pageCount, static_cast<size_t>(configuredPages)) : pageCount;
                std::set<std::string> seen;
                for (const auto& station : items) seen.insert(station.url);
                for (size_t page = 2; page <= lastPage; ++page) {
                    abort.check();
                    note("Searching RCAST results page " + std::to_string(page) + " of " + std::to_string(lastPage) +
                        (lastPage < pageCount ? " (limit set in preferences)..." : "..."));
                    std::string html, pageError;
                    if (!fetch_url(make_url(page), abort, html, pageError)) {
                        // Retain already retrieved results if a later page fails.
                        break;
                    }
                    auto more = parse_directory(html);
                    for (auto& station : more) if (seen.insert(station.url).second) items.push_back(std::move(station));
                }
            }
            if (items.empty() && error.empty()) error = kRcastNoStations;
        }
        catch (const exception_aborted&) { throw; }
        catch (const std::exception& e) { error = e.what(); }
        catch (...) { error = "Could not parse the RCAST directory."; }
    }
    class rcast_load_task : public threaded_process_callback {
    public:
        explicit rcast_load_task(std::string query, size_t page = 1) :m_query(std::move(query)), m_page(page) {}
        void run(threaded_process_status& status, abort_callback& abort) override {
            load_directory(m_query, abort, &status, m_items, m_error, m_page, &m_pageCount);
        }
        void on_done(HWND, bool) override {}
        const std::string& error()const { return m_error; }
        std::vector<rcast_station> take() { return std::move(m_items); }
        size_t page_count() const { return m_pageCount; }
    private: std::string m_query; size_t m_page = 1, m_pageCount = 1; std::string m_error; std::vector<rcast_station> m_items;
    };
    class rcast_enrich_task : public threaded_process_callback {
    public:
        explicit rcast_enrich_task(std::vector<json> stations) : m_items(std::move(stations)) {}
        void run(threaded_process_status& status, abort_callback& abort) override {
            for (size_t i = 0; i < m_items.size(); ++i) {
                abort.check();
                status.set_item(("Fetching RCAST station metadata " + std::to_string(i + 1) + " of " + std::to_string(m_items.size()) + "...").c_str());
                auto it = m_items[i].find("directory_url");
                if (it == m_items[i].end() || !it->is_string()) continue;
                std::string html, error;
                if (fetch_url(it->get<std::string>(), abort, html, error)) {
                    try { 
                        enrich_station(m_items[i], html);
                        if (!m_items[i].contains("url") || !m_items[i]["url"].is_string() ||
                            m_items[i]["url"].get<std::string>().empty()) {
                            console::formatter() << "foo_utag: RCAST enrich_station() - no Audio source URL extracted for station: "
                                << (m_items[i].contains("name") && m_items[i]["name"].is_string()
                                    ? m_items[i]["name"].get<std::string>() : "(unknown)").c_str();
                        }
                    }
                    catch (...) { 
                        m_items[i].erase("url"); 
                        m_items[i].erase("url_resolved"); 
                    }
                }
                else {
                    m_items[i].erase("url");
                    m_items[i].erase("url_resolved");
                }
            }
        }
        void on_done(HWND, bool) override {}
        std::vector<json> take() { return std::move(m_items); }
    private:
        std::vector<json> m_items;
    };
    void status(HWND w, const std::string& s) { SetDlgItemTextW(w, kIdRStatus, wide(s).c_str()); }
    std::string search_text(HWND w) { wchar_t b[512] = {}; GetDlgItemTextW(w, kIdRSearch, b, _countof(b)); return trim_rc(wide_to_utf8(b)); }
    int compare_stations(const rcast_station& a, const rcast_station& b, int column) {
        switch (column) {
        case 0: return compare_names(a.name, b.name);
        case 1: return compare_names(a.genre, b.genre);
        default: return compare_names(a.page.empty() ? a.url : a.page, b.page.empty() ? b.url : b.page);
        }
    }
    std::vector<size_t> sort_stations(rcast_state& st) {
        return utag_sort_rows(st.all, st.sort, [](const rcast_station&) { return true; }, compare_stations);
    }
    // Lower-case words of a box text (split at spaces, commas and semicolons).
    std::vector<std::string> filter_words(const std::string& text) {
        std::vector<std::string> words;
        const std::string lowered = lowercase_ascii(text);
        size_t pos = 0;
        while (pos < lowered.size()) {
            const size_t start = lowered.find_first_not_of(" \t\r\n,;", pos);
            if (start == std::string::npos) break;
            size_t end = lowered.find_first_of(" \t\r\n,;", start);
            if (end == std::string::npos) end = lowered.size();
            words.push_back(lowered.substr(start, end - start));
            pos = end;
        }
        return words;
    }
    // " Filter: showing X of Y." while the search box narrows the table.
    std::string filter_note(const rcast_state& st) {
        return st.visible.size() == st.all.size() ? std::string()
            : " Filter: showing " + std::to_string(st.visible.size()) + " of " + std::to_string(st.all.size()) + ".";
    }
    void render(HWND w, rcast_state& st) {
        HWND l = GetDlgItem(w, kIdRList); SendMessageW(l, WM_SETREDRAW, FALSE, 0); utag_listview_clear(l); st.visible.clear();
        // The search box also narrows the table while typing: every word of it that was
        // not already part of the last server-side search must be in the station's name,
        // genre or current song.
        const std::vector<std::string> searched = filter_words(st.query);
        std::vector<std::string> words;
        for (const std::string& word : filter_words(st.filter))
            if (std::find(searched.begin(), searched.end(), word) == searched.end()) words.push_back(word);
        for (size_t n = 0; n < st.all.size(); ++n) {
            const auto& s = st.all[n];
            if (!words.empty()) {
                const std::string hay = lowercase_ascii(s.name + " " + s.genre + " " + s.song);
                bool match = true;
                for (const std::string& word : words) if (hay.find(word) == std::string::npos) { match = false; break; }
                if (!match) continue;
            }
            st.visible.push_back(n);
            utag_listview_append(l, { wide(s.name), wide(s.genre), wide(s.page.empty() ? s.url : s.page) });
        }
        utag_listview_show_sort(l, st.sort);
        SendMessageW(l, WM_SETREDRAW, TRUE, 0); InvalidateRect(l, nullptr, TRUE);
        if (st.browsingAll) {
            status(w, "RCAST directory - page " + std::to_string(st.page) + " of " + std::to_string(st.pageCount) +
                " (" + std::to_string(st.all.size()) + " stations on this page)." + filter_note(st));
        } else {
            status(w, std::to_string(st.all.size()) + " stations returned by RCAST's directory search. Search is performed server-side across the directory." + filter_note(st));
        }
        EnableWindow(GetDlgItem(w, kIdRPrevious), st.browsingAll && st.page > 1);
        EnableWindow(GetDlgItem(w, kIdRNext), st.browsingAll && st.page < st.pageCount);
    }
    void load(HWND w, rcast_state& st, const std::string& query, size_t page = 1) {
        service_ptr_t<rcast_load_task> task = new service_impl_t<rcast_load_task>(query, page);
        if (!utag_run_modal(task, threaded_process::flag_show_abort | threaded_process::flag_show_delayed, w,
            query.empty() ? "Loading RCAST directory..." : "Searching RCAST directory...")) return;
        if (!task->error().empty()) { status(w, "RCAST: " + task->error()); return; }
        st.all = task->take();
        sort_stations(st); // keeps the order chosen with a header click
        st.query = query;
        st.filter = query.empty() ? search_text(w) : query; // browsing keeps what was typed as the filter
        st.page = page;
        st.pageCount = task->page_count();
        st.browsingAll = query.empty();
        render(w, st);
        if (st.all.empty() && !query.empty()) status(w, "No RCAST stations matched: " + query);
    }
    // Header click: sort the stations by that column (again: reverse), keeping the
    // selected stations selected.
    void sort_by_column(HWND w, rcast_state& st, int column) {
        const HWND l = GetDlgItem(w, kIdRList);
        if (column < 0 || column > 2 || st.all.empty()) return;
        std::vector<char> was(st.all.size(), 0);
        for (const int row : utag_listview_selected(l))
            if (row >= 0 && (size_t)row < st.visible.size()) was[st.visible[(size_t)row]] = 1;
        utag_sort_click(st.sort, column);
        const std::vector<size_t> order = sort_stations(st);
        std::vector<char> now(st.all.size(), 0);
        for (size_t n = 0; n < order.size(); ++n) now[n] = was[order[n]];
        render(w, st);
        std::vector<int> rows;
        for (size_t row = 0; row < st.visible.size(); ++row)
            if (now[st.visible[row]]) rows.push_back((int)row);
        utag_listview_select(l, rows);
    }
    void import_selected(HWND w, rcast_state& st) {
        HWND l = GetDlgItem(w, kIdRList); const std::vector<int> ix = utag_listview_selected(l); if (ix.empty()) { status(w, "Select one or more stations first."); return; }
        std::vector<json> items;
        for (const int k : ix) { if (k >= 0 && (size_t)k < st.visible.size())items.push_back(st.all[st.visible[(size_t)k]].data); }
        if (items.empty())return; std::wstring folder; if (!get_default_folder(folder, false))return; size_t count = items.size();
        service_ptr_t<rcast_enrich_task> task = new service_impl_t<rcast_enrich_task>(std::move(items));
        if (!utag_run_modal(task, threaded_process::flag_show_abort | threaded_process::flag_show_delayed, w,
            "Fetching RCAST station metadata...")) return;
        items = task->take();
        radio_start_import_stations("RCAST Directory", "RCAST Directory", std::move(items), folder, true);
        status(w, "Importing " + std::to_string(count) + " RCAST station(s) with available metadata...");
    }
    INT_PTR CALLBACK proc(HWND w, UINT m, WPARAM p, LPARAM lp) {
        auto* st = (rcast_state*)GetWindowLongPtrW(w, DWLP_USER);
        switch (m) {
        case WM_INITDIALOG: st = (rcast_state*)lp; SetWindowLongPtrW(w, DWLP_USER, lp); st->darkHooks.AddDialogWithControls(w); { static const utag_lv_column columns[] = { { L"Station", 260, false }, { L"Genre", 120, false }, { L"Page", 120, false } }; utag_listview_create(w, kIdRList, 8, 37, 504, 153, columns, _countof(columns), utag_pane_columns_load(w, utag_pane_columns::rcast)); } SendDlgItemMessageW(w, kIdRSearch, EM_SETCUEBANNER, TRUE, (LPARAM)L"Press Enter to search the whole RCAST directory; typing also narrows the list"); return FALSE;
        case WM_COMMAND: if (!st)break;
            if (LOWORD(p) == kIdRSearch) { if (HIWORD(p) == EN_CHANGE && !st->all.empty()) { st->filter = search_text(w); render(w, *st); } return TRUE; }
            if (LOWORD(p) == IDCANCEL && GetFocus() == GetDlgItem(w, kIdRSearch) && !search_text(w).empty()) { SetDlgItemTextW(w, kIdRSearch, L""); return TRUE; }
            if (LOWORD(p) == IDCANCEL) { utag_search_window_close(w); return TRUE; }
            if (LOWORD(p) == kIdRSearchAll) { const std::string q = search_text(w); if (q.empty()) { status(w, "Enter a station name, song or genre to search the complete RCAST directory."); return TRUE; }load(w, *st, q, 1); return TRUE; }
            if (LOWORD(p) == kIdRBrowseAll) { SetDlgItemTextW(w, kIdRSearch, L""); load(w, *st, {}, 1); return TRUE; }
            if (LOWORD(p) == kIdRPrevious && st->browsingAll && st->page > 1) { load(w, *st, {}, st->page - 1); return TRUE; }
            if (LOWORD(p) == kIdRNext && st->browsingAll && st->page < st->pageCount) { load(w, *st, {}, st->page + 1); return TRUE; }
            if (LOWORD(p) == IDOK && GetFocus() == GetDlgItem(w, kIdRSearch)) { const std::string q = search_text(w); if (q.empty()) status(w, "Enter a station name, song or genre to search the complete RCAST directory."); else load(w, *st, q, 1); return TRUE; }
            if (LOWORD(p) == kIdRImport || LOWOD(p) == IDOK || (LOWORD(p) == kIdRList && HIWORD(p) == LBN_DBLCLK)) { import_selected(w, *st); return TRUE; }break;
        case WM_NOTIFY: { const NMHDR* nm = (const NMHDR*)lp; if (nm && nm->idFrom == kIdRList && nm->code == NM_DBLCLK) { SendMessageW(w, WM_COMMAND, MAKEWPARAM(IDOK, 0), 0); return TRUE; }
            if (nm && st && nm->idFrom == kIdRList && nm->code == LVN_COLUMNCLICK) { sort_by_column(w, *st, ((const NMLISTVIEW*)lp)->iSubItem); return TRUE; } break; }
        case WM_DESTROY: { const std::string widths = utag_listview_widths_text(GetDlgItem(w, kIdRList)); if (!widths.empty()) utag_pane_columns_save(w, utag_pane_columns::rcast, widths.c_str()); break; }
        case WM_NCDESTROY:SetWindowLongPtrW(w, DWLP_USER, 0); delete st; break;
        }return FALSE;
    }
    // Creates the RCAST pane: a child dialog of the unified Search window. It starts
    // empty: nothing is loaded until you search or press Browse all.
    HWND create_pane(HWND parent) {
        constexpr WORD B = 0x0080, E = 0x0081, S = 0x0082, L = 0x0083; dialog_template t; t.begin(WS_CHILD | DS_CONTROL, 0, 0, kUtagPaneWidth, kUtagPaneHeight, L"", L"Segoe UI", 8);
        t.item(S, SS_LEFT, 8, 6, 504, 10, kIdRTitle, L"RCAST Internet Radio Directory"); t.item(E, ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 8, 20, 504, 13, kIdRSearch, L""); t.item(S, SS_LEFT, 8, 194, 504, 10, kIdRStatus, L"Type a station name, song or genre and press Enter, or press Browse all to list stations.");
        t.item(B, BS_PUSHBUTTON | WS_TABSTOP, 8, 212, 88, 14, kIdRSearchAll, L"Search all"); t.item(B, BS_PUSHBUTTON | WS_TABSTOP, 100, 212, 88, 14, kIdRBrowseAll, L"Browse all"); t.item(B, BS_PUSHBUTTON | WS_TABSTOP, 192, 212, 82, 14, kIdRPrevious, L"Previous page"); t.item(B, BS_PUSHBUTTON | WS_TABSTOP, 278, 212, 82, 14, kIdRNext, L"Next page"); t.item(B, BS_PUSHBUTTON | WS_TABSTOP, 366, 212, 96, 14, kIdRImport, L"Import selected");
        auto* st = new rcast_state; HWND w = CreateDialogIndirectParamW(core_api::get_my_instance(), t.data(), parent, proc, (LPARAM)st); if (!w) { delete st; return nullptr; } return w;
    }
}
HWND utag_create_rcast_pane(HWND parent) { return create_pane(parent); }

bool rcast_search_directory(const std::string& query, abort_callback& abort,
    threaded_process_status* status, std::vector<rcast_hit>& hits, std::string& error)
{
    hits.clear();
    error.clear();

    std::vector<rcast_station> items;
    load_directory(query, abort, status, items, error);

    // "Nothing found" is a result, not a failure.
    if (items.empty() && error == kRcastNoStations)
        error.clear();

    if (!error.empty() && items.empty())
        return false;
    error.clear();

    for (rcast_station& item : items)
    {
        rcast_hit hit;
        hit.name = item.name;
        hit.song = item.song;
        hit.station = std::move(item.data);
        hits.push_back(std::move(hit));
    }

    return true;
}

bool rcast_import_stations(HWND parent, std::vector<json> stations,
    const std::wstring& folder, const std::string& description,
    bool searchAllPlaylist)
{
    if (stations.empty())
        return true;

    service_ptr_t<rcast_enrich_task> task =
        new service_impl_t<rcast_enrich_task>(std::move(stations));

    if (!utag_run_modal(task,
        threaded_process::flag_show_abort | threaded_process::flag_show_delayed,
        parent, "Fetching RCAST station metadata..."))
        return false;

    radio_start_import_stations("RCAST Directory", description, task->take(), folder,
        true, searchAllPlaylist);
    return true;
}
