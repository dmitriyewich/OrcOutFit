#include "orc_path.h"

#include <windows.h>

std::string OrcJoinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '\\' || a.back() == '/') return a + b;
    return a + "\\" + b;
}

bool OrcFileExistsA(const char* path) {
    if (!path) return false;
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

OrcFileSnapshot OrcProbeFileA(const char* path) {
    if (!path || !path[0]) return {OrcFilePresence::Unavailable, 0};
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) {
        const DWORD error = GetLastError();
        return {error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
            ? OrcFilePresence::Missing : OrcFilePresence::Unavailable, 0};
    }
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return {OrcFilePresence::Unavailable, 0};
    return {OrcFilePresence::Present, static_cast<uint64_t>(fad.ftLastWriteTime.dwLowDateTime) |
        (static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32u)};
}

uint64_t OrcFileLastWriteUtcTicks(const char* path) {
    return OrcProbeFileA(path).writeTicks;
}

std::string OrcBaseNameNoExt(const std::string& file) {
    size_t slash = file.find_last_of("\\/");
    size_t start = (slash == std::string::npos) ? 0 : (slash + 1);
    size_t dot = file.find_last_of('.');
    if (dot == std::string::npos || dot < start) dot = file.size();
    return file.substr(start, dot - start);
}

std::string OrcLowerExt(const std::string& file) {
    size_t dot = file.find_last_of('.');
    const size_t slash = file.find_last_of("\\/");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string ext = file.substr(dot);
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    return ext;
}

std::string OrcToLowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return s;
}

std::string OrcFindBestTxdPath(const std::string& dir, const std::string& base) {
    std::string mask = OrcJoinPath(dir, "*.*");
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA(mask.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return {};

    const std::string baseLo = OrcToLowerAscii(base);
    std::string fallbackSingle;
    int txdCount = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::string fname = fd.cFileName;
        if (OrcLowerExt(fname) != ".txd") continue;
        txdCount++;
        const std::string fbase = OrcBaseNameNoExt(fname);
        if (OrcToLowerAscii(fbase) == baseLo) {
            FindClose(h);
            return OrcJoinPath(dir, fname);
        }
        if (fallbackSingle.empty()) fallbackSingle = OrcJoinPath(dir, fname);
    } while (FindNextFileA(h, &fd));
    const DWORD enumerationError = GetLastError();
    FindClose(h);

    if (enumerationError != ERROR_NO_MORE_FILES) return {};
    if (txdCount == 1) return fallbackSingle;
    return {};
}
