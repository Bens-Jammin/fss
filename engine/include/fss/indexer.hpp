#pragma once
#include "types.hpp"
#include "db.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sqlite3.h>
#include <string>
#include <unordered_set>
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

        /// @brief Updates a single key in this index's config.json.
        /// @param key plain string key; creates it when missing
        /// @param value the JSON value to store
        /// @return `Ok` on success, `OtherErr` when the file cannot be written
        /// @note A missing, empty or corrupt config file is treated as an empty
        ///       object, so the first call creates a valid one.
        /// @note Scalars are overwritten. If the key already holds a list, the
        ///       value is appended instead; empty strings are not appended.
        ///       Seed a list with the vector<string> overload below.
        FSS_RESULT update_config(const string& key, const string& value);
        FSS_RESULT update_config(const string& key, const char* value);
        FSS_RESULT update_config(const string& key, bool value);
        FSS_RESULT update_config(const string& key, int value);
        FSS_RESULT update_config(const string& key, int64_t value);
        FSS_RESULT update_config(const string& key, double value);
        
        /// @brief Replaces `key` with a JSON list of strings (empty list allowed).
        /// @note Use this to create/seed a list, then grow it with the
        ///       single-value overloads, which append to existing lists.
        FSS_RESULT update_config(const string& key, const std::vector<string>& values);
        
        std::unordered_map<string, string> metadata() const;
        std::vector<string> queryFuzzy(string name) const;
    public: 
        Indexer(string root);

        /// @note Closing an index keeps its data: dropping an Indexer must not
        ///       throw away a crawl. Use destroy() to remove it on purpose.
        ~Indexer() = default;


        /// @brief Permanently deletes the index data for the index.
        /// @note This should ONLY be called if you want it ALL gone, or for tests.
        void destroy() { permanently_delete(); }

        std::unordered_set<string> blacklist() const; 

        /// @todo Update using a merkle tree ???
        void refresh();

        std::unordered_map<string,string> fetchMetaData() const;
        
        std::vector<string> search(const string& text) const;

        /// @brief Paths whose filename matches `name` exactly (case-insensitive).
        std::vector<string> queryExact(const char* name) const;

        /// @brief Paths whose filename contains `name` as a substring (case-insensitive).
        std::vector<string> querySubstr(const char* name) const;

        /// @brief Paths whose extension matches `name` exactly.
        std::vector<string> queryExtension(const char* name) const;

        // FSS_STATUS build()
        FSS_RESULT build();
        FSS_RESULT update();
        void done();
};