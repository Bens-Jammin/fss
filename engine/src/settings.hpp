#pragma once
#include <filesystem>
#include <string>
#include "fss/fss.hpp"
#include <unordered_set>

namespace fs = std::filesystem;

inline fs::path appdata() {
const string DATADIR = "fssdata";
#ifdef _WIN32
    if (const char* p = std::getenv("LOCALAPPDATA")) return fs::path(p) / DATADIR;
    if (const char* p = std::getenv("APPDATA"))     return fs::path(p) / DATADIR;
#elif defined(__APPLE__)
    return fs::path(std::getenv("HOME")) / "Library" / "Application Support" / DATADIR;
#else
    if (const char* p = std::getenv("XDG_DATA_HOME")) return fs::path(p) / DATADIR;
    return fs::path(std::getenv("HOME")) / ".local" / "share" / DATADIR;
#endif
    return fs::current_path() / DATADIR;
}

inline const fs::path INDEX_REGISTER_PATH = appdata() / "registered_indices.txt";
inline const fs::path INDEX_CONFIG = appdata() / "config.json";


using Blacklist = std::unordered_set<std::string>;

void register_index(string root);
void clear_index_from_register(string root);
void registerd_indices();
void blacklist(const string& path);
Blacklist load_blacklist();
bool is_blacklisted(const fs::path& p, const Blacklist& bl);