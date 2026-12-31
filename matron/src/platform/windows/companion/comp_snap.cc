/* P2c: see comp_snap.h */
#include "comp_snap.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

namespace {

#ifdef _WIN32
std::wstring wide(const std::string &u) {
    int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, NULL, 0);
    std::wstring w((size_t)(n > 0 ? n : 1), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u.c_str(), -1, &w[0], n);
    w.resize(wcslen(w.c_str()));
    for (auto &c : w) if (c == L'/') c = L'\\';
    return w;
}
bool exists(const std::string &p) { return GetFileAttributesW(wide(p).c_str()) != INVALID_FILE_ATTRIBUTES; }
bool mk1(const std::string &p) {
    if (CreateDirectoryW(wide(p).c_str(), NULL)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}
bool write_all(const std::string &p, const std::string &d) {
    FILE *f = _wfopen(wide(p).c_str(), L"wb");
    if (!f) return false;
    bool ok = d.empty() || fwrite(d.data(), 1, d.size(), f) == d.size();
    return fclose(f) == 0 && ok;
}
#else
bool exists(const std::string &p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}
bool mk1(const std::string &p) {
    if (mkdir(p.c_str(), 0755) == 0) return true;
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
bool write_all(const std::string &p, const std::string &d) {
    FILE *f = fopen(p.c_str(), "wb");
    if (!f) return false;
    bool ok = d.empty() || fwrite(d.data(), 1, d.size(), f) == d.size();
    return fclose(f) == 0 && ok;
}
#endif

// every folder on the way to `path` (its last part is the file)
bool make_parents(const std::string &path) {
    for (size_t i = 1; i < path.size(); i++) {
        if (path[i] == '/') {
            std::string d = path.substr(0, i);
            if (d.size() == 2 && d[1] == ':') continue; // "C:"
            if (!mk1(d)) return false;
        }
    }
    return true;
}

} // namespace

// P2d: the two entries that are the project's own state and not a setting of the folder (the saved params of the running script, the window's PIN)
extern "C" int csn_is_project_entry(const char *rel) {
    // P2f: and where the owner left the windows (the standalone's own files, size and place: main-window.conf, grid-window.conf, arc-window.conf)
    return rel && (strcmp(rel, "project-params.txt") == 0 || strcmp(rel, "project-window.txt") == 0 || strcmp(rel, "main-window.conf") == 0 || strcmp(rel, "grid-window.conf") == 0 || strcmp(rel, "arc-window.conf") == 0);
}

extern "C" int csn_path_ok(const char *rel) {
    if (!rel || !*rel) return 0;
    std::string r = rel;
    if (r.size() > 200) return 0;
    for (char c : r) {
        if (c == '\\' || c == ':' || c == '\0' || (unsigned char)c < 32 || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return 0;
    }
    if (r[0] == '/' || r.find("..") != std::string::npos || r.find("//") != std::string::npos) return 0;
    if (r == "audio.conf" || r == "ui.conf" || r == "box.conf" || r == "midimap.conf") return 1; // (P2l: box.conf and midimap.conf are the project's too)
    if (r == "midi_outputs.conf") return 1; // MIDI PORTS step 1: the output ports this instance switched on are the project's too (they were left out of this list at first: the file was dropped when a project was reopened)
    if (r == "restart/box.conf" || r == "restart/midimap.conf" || r == "restart/screen-window.conf") return 1; // P2k: for a restart of the companion only; written to the home under the name after "restart/"
    if (csn_is_project_entry(rel)) return 1;
    if (r.compare(0, 10, "dust/data/") != 0) return 0;
    int depth = 0;
    for (char c : r) if (c == '/') depth++;
    return depth <= 4 && r.back() != '/';
}

extern "C" int csn_restore(const char *snapshot, const char *home_utf8, char *report, size_t report_n) {
    auto say = [&](const std::string &t) { if (report && report_n) std::snprintf(report, report_n, "%s", t.c_str()); };
    if (!snapshot || strncmp(snapshot, "VSNAP1\n", 7) != 0 || !home_utf8 || !*home_utf8) {
        say("no snapshot to restore");
        return -1;
    }
    std::string home = home_utf8;
    for (auto &c : home) if (c == '\\') c = '/';
    while (home.size() > 1 && home.back() == '/') home.pop_back();
    const char *p = snapshot + 7;
    int written = 0, kept = 0, refused = 0, project = 0;
    while (*p) {
        if (strncmp(p, "@@ ", 3) != 0) break;
        p += 3;
        char *e = nullptr;
        unsigned long len = strtoul(p, &e, 10);
        if (e == p || *e != ' ') break;
        p = e + 1;
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        std::string rel(p, (size_t)(nl - p));
        p = nl + 1;
        if (strlen(p) < len) break; // cut short
        std::string data(p, len);
        p += len;
        if (*p == '\n') p++;
        if (!csn_path_ok(rel.c_str())) {
            refused++;
            continue;
        }
        std::string full = home + "/" + (rel.compare(0, 8, "restart/") == 0 ? rel.substr(8) : rel);
        if (rel.compare(0, 17, "dust/data/system.") == 0 && rel.find('/', 10) == std::string::npos) // P2e: the system's files (system.state, ...) are in this instance's own folder <home>/system/, dust/data is shared by every instance. The snapshot keeps its names (projects of earlier builds read the same way)
            full = home + "/system/" + rel.substr(10);
        if (csn_is_project_entry(rel.c_str())) { // P2d: always written, a file of an earlier start is not newer than the project (it is taken away when norns has read it)
            if (make_parents(full) && write_all(full, data)) project++;
            else refused++;
            continue;
        }
        if (exists(full)) {
            kept++;
            continue;
        }
        if (make_parents(full) && write_all(full, data)) written++;
        else refused++;
    }
    say("settings snapshot: " + std::to_string(written) + " file(s) restored, " + std::to_string(kept) + " already in the folder (kept as they are)" + (project ? ", " + std::to_string(project) + " project entr" + (project == 1 ? "y" : "ies") + " (saved params, window)" : "") + (refused ? ", " + std::to_string(refused) + " refused" : ""));
    return written;
}
