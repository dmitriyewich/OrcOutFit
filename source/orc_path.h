#pragma once

#include <cstdint>
#include <string>
#include <string_view>

std::string OrcJoinPath(const std::string& a, const std::string& b);
bool OrcFileExistsA(const char* path);
/// 0 если файла нет или ошибка; иначе `FILETIME` как uint64_t (для кеша INI по mtime).
uint64_t OrcFileLastWriteUtcTicks(const char* path);
enum class OrcFilePresence { Missing, Present, Unavailable };
struct OrcFileSnapshot { OrcFilePresence presence; uint64_t writeTicks; };
OrcFileSnapshot OrcProbeFileA(const char* path);
inline constexpr bool OrcSameAvailableFileSnapshot(OrcFileSnapshot a, OrcFileSnapshot b) {
    return a.presence != OrcFilePresence::Unavailable && a.presence == b.presence &&
        (a.presence == OrcFilePresence::Missing || a.writeTicks == b.writeTicks);
}
std::string OrcBaseNameNoExt(const std::string& file);
std::string OrcLowerExt(const std::string& file);
std::string OrcToLowerAscii(std::string s);
std::string OrcFindBestTxdPath(const std::string& dir, const std::string& base);

// DFF/model names may originate from third-party IDE files. Never permit them
// to introduce a second path component, NTFS stream or Windows device name.
inline bool OrcIsSafeWindowsFileStem(std::string_view stem) {
    if (stem.empty() || stem.size() > 240 || stem.back() == '.' || stem.back() == ' ')
        return false;
    for (unsigned char ch : stem) {
        if (ch < 32 || ch == 127 || std::string_view("\\/:*?\"<>|").find(static_cast<char>(ch)) != std::string_view::npos)
            return false;
    }
    const auto dot = stem.find('.');
    std::string name(stem.substr(0, dot));
    while (!name.empty() && name.back() == ' ') name.pop_back();
    for (char& ch : name)
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    if (name == "CON" || name == "PRN" || name == "AUX" || name == "NUL" ||
        name == "CONIN$" || name == "CONOUT$")
        return false;
    if (name.size() == 4 && (name.compare(0, 3, "COM") == 0 || name.compare(0, 3, "LPT") == 0) &&
        name[3] >= '1' && name[3] <= '9')
        return false;
    return true;
}
