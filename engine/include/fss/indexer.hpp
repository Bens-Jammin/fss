#pragma once
#include "types.hpp"
#include "db.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sqlite3.h>
#include <string>
#include <unordered_map>
#include <vector>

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

/// @brief Get the hash of a root path
inline string fileHash(fs::path root) { return std::to_string( fs::hash_value(root) ); }

/// @brief Returns the os-specific directory path for a given index
/// @param root the root of the index
inline fs::path indexContentPath(fs::path root) { return appdata() / fileHash(root); }


/// @brief returns the configuration path of an index root  
inline fs::path configPath(fs::path root) { return indexContentPath(root) / "config.json"; }
/// @brief returns the database path of an index root 
inline fs::path DBPath(fs::path root)     { return indexContentPath(root) / "index.db"; }


class Indexer {
    private:
        fs::path config;
        string root;
        string dbPath;
        bool debug;

        /// @brief Checks if the indexes config path exists
        /// @return `true` if the config file exists
        bool configExists() { return fs::exists( configPath(root) ); }

        FSS_RESULT permanently_delete();
    public:
        Indexer(string root);
        ~Indexer() { permanently_delete(); }


        /// @brief Permanently deletes the index data for the index.
        /// @note This should ONLY be called if you want it ALL gone, or for tests.
        void destroy() { permanently_delete(); }


        void refresh();

        void fetchMetaData();
        
        void search();

        // FSS_STATUS build()
        FSS_RESULT build();
        FSS_RESULT update();
        void done();

        std::unordered_map<string, string> metadata();
        std::vector<string> queryExtension(const char* name);
        std::vector<string> queryExact(const char* name);
        std::vector<string> querySubstr(const char* name);
        std::vector<string> queryFuzzy(string name);
};