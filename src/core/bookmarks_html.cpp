#include "core/bookmarks_html.h"

#include <algorithm>
#include <map>

#include "core/text.h"
#include "core/url.h"

namespace ghost {
namespace {

char Lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f'; }

void AppendUtf8(std::string& out, uint32_t c) {
    if (c == 0 || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return;
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 63)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (c & 63)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 63)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
        out.push_back(static_cast<char>(0x80 | (c & 63)));
    }
}

// Decodes entities and folds whitespace.
std::string Clean(std::string_view in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (IsSpace(in[i])) {
            if (!out.empty() && out.back() != ' ') out.push_back(' ');
            continue;
        }
        if (in[i] == '&') {
            const auto end = in.substr(i, 12).find(';');
            if (end != std::string_view::npos && end > 1) {
                const auto name = in.substr(i + 1, end - 1);
                if (name[0] == '#' && name.size() > 1) {
                    const bool hex = Lower(name[1]) == 'x';
                    uint32_t code = 0;
                    bool valid = name.size() > (hex ? 2u : 1u);
                    for (const char raw : name.substr(hex ? 2 : 1)) {
                        const char c = Lower(raw);
                        const int digit = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                        if (digit < 0 || code > 0x10FFFF) { valid = false; break; }
                        code = code * (hex ? 16 : 10) + static_cast<uint32_t>(digit);
                    }
                    if (valid) { AppendUtf8(out, code); i += end; continue; }
                } else {
                    const char c = name == "amp" ? '&' : name == "lt" ? '<' : name == "gt" ? '>' : name == "quot" ? '"' : name == "apos" ? '\'' : '\0';
                    if (c) { out.push_back(c); i += end; continue; }
                }
            }
        }
        out.push_back(in[i]);
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

struct Tag {
    std::string name;  // lower case, with a leading '/' for end tags
    std::string href;
    size_t end = 0;    // position after '>'
};

// `at` points to '<'.
Tag ReadTag(std::string_view s, size_t at) {
    Tag tag;
    size_t i = at + 1;
    while (i < s.size() && !IsSpace(s[i]) && s[i] != '>' && tag.name.size() < 16) tag.name.push_back(Lower(s[i++]));
    while (i < s.size() && s[i] != '>') {
        if (IsSpace(s[i]) || s[i] == '=') { ++i; continue; }
        const size_t start = i;
        while (i < s.size() && !IsSpace(s[i]) && s[i] != '=' && s[i] != '>') ++i;
        std::string key;
        for (const char c : s.substr(start, std::min<size_t>(i - start, 8))) key.push_back(Lower(c));
        while (i < s.size() && IsSpace(s[i])) ++i;
        if (i >= s.size() || s[i] != '=') continue;
        ++i;
        while (i < s.size() && IsSpace(s[i])) ++i;
        std::string_view value;
        if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
            const auto close = s.find(s[i], i + 1);
            const size_t stop = close == s.npos ? s.size() : close;
            value = s.substr(i + 1, stop - i - 1);
            i = std::min(stop + 1, s.size());
        } else {
            const size_t from = i;
            while (i < s.size() && !IsSpace(s[i]) && s[i] != '>') ++i;
            value = s.substr(from, i - from);
        }
        if (key == "href" && tag.href.empty()) tag.href = Clean(value);
    }
    tag.end = std::min(i + 1, s.size());
    return tag;
}

std::string Escape(std::string_view in) {
    std::string out;
    for (const char c : in) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c);
        }
    }
    return out;
}

}  // namespace

std::vector<Bookmark> ParseBookmarksHtml(std::string_view html) {
    std::vector<Bookmark> out;
    std::vector<std::string> folders;  // full path at each <DL> level
    size_t ignored_depth = 0;          // levels beyond the limit
    std::string next_folder;
    size_t i = 0;
    while (out.size() < kMaxImportedBookmarks && (i = html.find('<', i)) != html.npos) {
        const auto tag = ReadTag(html, i);
        i = tag.end;
        if (tag.name == "dl") {
            if (folders.size() >= 32) { ++ignored_depth; continue; }
            std::string path = folders.empty() ? std::string() : folders.back();
            if (!next_folder.empty() && path.size() < 1024) path += (path.empty() ? "" : " / ") + next_folder;
            next_folder.clear();
            folders.push_back(std::move(path));
        } else if (tag.name == "/dl") {
            if (ignored_depth) --ignored_depth;
            else if (!folders.empty()) folders.pop_back();
        } else if (tag.name == "h3" || tag.name == "a") {
            const auto stop = std::min(html.find('<', i), html.size());
            auto text = CutUtf8(Clean(html.substr(i, stop - i)), 512);
            i = stop;
            if (tag.name == "h3") next_folder = std::move(text);
            else if (tag.href.size() <= 8192 && url::IsWebUrl(tag.href)) {
                Bookmark b;
                b.url = tag.href;
                b.title = text.empty() ? tag.href : std::move(text);
                b.folder = folders.empty() ? std::string() : folders.back();
                out.push_back(std::move(b));
            }
        }
    }
    return out;
}

std::string WriteBookmarksHtml(const std::vector<Bookmark>& bookmarks) {
    std::map<std::string, std::string> folders;
    for (const auto& b : bookmarks)
        folders[b.folder] += "    <DT><A HREF=\"" + Escape(b.url) + "\">" + Escape(b.title) + "</A>\n";
    std::string out = "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n<DL><p>\n";
    for (const auto& [folder, items] : folders) {
        if (folder.empty()) out += items;
        else out += "    <DT><H3>" + Escape(folder) + "</H3>\n    <DL><p>\n" + items + "    </DL><p>\n";
    }
    return out + "</DL><p>\n";
}

}  // namespace ghost
