#include "crawler.hpp"
#include "db.hpp"
#include "settings.hpp"
#include "fss/indexer.hpp"
#include "nlohmann/json.hpp"
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

    using json = nlohmann::json;



    /// @brief Reads the config file as a JSON object.
    /// @note A missing, empty or corrupt file yields an empty object, so callers
    ///       can always write into the result and persist it.
    json read_config_object(const fs::path& path) {
        std::ifstream in(path);
        if (!in.is_open()) return json::object();

        json parsed = json::parse(in, nullptr, false); // never throws
        if (parsed.is_discarded() || !parsed.is_object()) return json::object();
        return parsed;
    }

    /// @brief Writes `config` to `path` through a temp file, so an interrupted
    ///        write cannot leave a truncated config behind.
    FSS_RESULT write_config_object(const fs::path& path, const json& config) {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        if (ec)
            return {FSS_STATUS::OtherErr, "Could not create config directory: " + ec.message()};

        const fs::path tmp = path.string() + ".tmp";
        {
            std::ofstream out(tmp, std::ios::trunc);
            if (!out.is_open())
                return {FSS_STATUS::OtherErr, "Could not open config file for writing: " + tmp.string()};
            out << config.dump(2);
            if (!out)
                return {FSS_STATUS::OtherErr, "Could not write config file: " + tmp.string()};
        }

        fs::rename(tmp, path, ec); // atomic replace on both POSIX and Windows
        if (ec) {
            std::error_code ignored;
            fs::remove(tmp, ignored);
            return {FSS_STATUS::OtherErr, "Could not replace config file: " + ec.message()};
        }
        return {FSS_STATUS::Ok, ""};
    }

    /// @brief Stores `value` under `key`.
    /// @note When the key already holds a list, the value is appended instead
    ///       of replacing the list. `valueIsEmpty` lets callers skip the append
    ///       without reading the file twice; a scalar key is still overwritten.
    FSS_RESULT set_or_append(const fs::path& path, const string& key, const json& value, bool valueIsEmpty) {
        json config = read_config_object(path);

        auto it = config.find(key);
        if (it != config.end() && it->is_array()) {
            if (valueIsEmpty) return {FSS_STATUS::Ok, ""}; // nothing worth appending
            it->push_back(value);
        } else {
            config[key] = value; // missing or scalar: plain set/overwrite
        }

        return write_config_object(path, config);
    }

    /// @brief Replaces `key` with a JSON list. Used to seed list-valued keys
    ///        that are then grown with set_or_append().
    FSS_RESULT set_list(const fs::path& path, const string& key, const std::vector<string>& values) {
        json config = read_config_object(path);
        config[key] = values;
        return write_config_object(path, config);
    }

    /// @brief Default per-index config. This is the one place to add keys: the
    ///        constructor fills in whatever is missing and leaves existing
    ///        values alone. Lists start empty so update_config() can append.
    json default_config() {
        return {
            {"version", 1},
            {"blacklist", { "target", "node_modules", ".git", ".cargo", ".rustup", ".vscode", ".local"}},
        };
    }

    /// @brief Adds missing keys from `defaults`, keeping any value already set.
    /// @return `Ok` whether or not anything had to be written
    FSS_RESULT seed_default_config(const fs::path& path, const json& defaults) {
        json config = read_config_object(path);
        bool changed = false;

        for (auto it = defaults.begin(); it != defaults.end(); ++it) {
            if (config.find(it.key()) != config.end()) continue;
            config[it.key()] = it.value();
            changed = true;
        }

        // v1 -> v2: seed the default blacklist entries once
        if (config.value("version", 0) < 2) {
            auto& list = config["blacklist"];
            if (!list.is_array()) list = json::array();
            for (const char* name : {"target", "node_modules", ".git"})
                if (std::find(list.begin(), list.end(), name) == list.end())
                    list.push_back(name);
            config["version"] = 2;
            changed = true;
        }

        // v2 -> v3: indexes built before this version never knew about the
        // build/tooling directories below, so add them to existing configs.
        if (config.value("version", 0) < 3) {
            auto& list = config["blacklist"];
            if (!list.is_array()) list = json::array();
            for (const char* name : {".cargo", ".rustup", ".vscode", ".local"})
                if (std::find(list.begin(), list.end(), name) == list.end())
                    list.push_back(name);
            config["version"] = 3;
            changed = true;
        }

        if (!changed) return {FSS_STATUS::Ok, ""};
        return write_config_object(path, config);
    }

} // namespace

// =============================================== //
// =============================================== //


Indexer::Indexer(string root) : root(root), dbPath(DBPath(root).string()), debug(false) {
    const fs::path indexRoot = indexContentPath(root);
    const fs::path config = configPath(root);

    // 1. Create the appdata directory for this index. sqlite3_open cannot create
    //    missing parent directories. NOTE: this is *not* the indexed root — we
    //    never create that; a missing root simply yields an empty index.
    std::error_code ec;
    fs::create_directories(indexRoot, ec);
    if (ec) {
        throw FSSException(FSS_STATUS::OtherErr,"Could not create directory: "+ ec.message());
    }

    const bool cold = DBNeedsInit(dbPath);
    if (cold) {
        clearDB(dbPath); // discard an empty or non-sqlite file
        initDB(root, dbPath);
    }

    // 3. Create the per-index config file and fill in any missing defaults.
    //    Existing keys are preserved, so a hand-edited config is never reset.
    FSS_RESULT seeded = seed_default_config(config, default_config());
    if (seeded.status != FSS_STATUS::Ok)
        throw FSSException(seeded.status, "Could not initialise config: " + seeded.message);


    if (!fs::is_directory(root)) return;
    register_index(root);

    // A cold index is built eagerly; a warm one is left for update()
    if (cold) {
        FSS_RESULT res = build();
        if (res.status != FSS_STATUS::Ok)
            throw FSSException(res.status, res.message);
    }
}


/// @brief Permanently deletes all appdata for this index (db + config).
/// Does not touch the indexed root. The Indexer is unusable afterwards.
FSS_RESULT Indexer::permanently_delete() {
    std::error_code ec;
    std::string errors;

    const fs::path indexRoot = indexContentPath(root);
    const fs::path config    = configPath(root);

    fs::remove_all(indexRoot, ec);
    if (ec) errors += "index dir: " + ec.message() + "; ";

    fs::remove(config, ec);   // returns false without error if already gone
    if (ec) errors += "config: " + ec.message() + "; ";

    if (!errors.empty())
        return {FSS_STATUS::OtherErr, "Failed to delete index data: " + errors};
    return {FSS_STATUS::Ok, ""};
}


// --- per-index config ------------------------------------------------------
// Each index has its own config.json next to index.db. These overloads all do
// the same thing; they exist so call sites can pass a literal without having
// to care about the JSON type mapping.
//
// Scalars overwrite. A key that already holds a list appends instead, except
// for empty strings (nothing to append). Seed a list with the vector overload.

FSS_RESULT Indexer::update_config(const string& key, const string& value) {
    return set_or_append(configPath(root), key, value, value.empty());
}

FSS_RESULT Indexer::update_config(const string& key, const char* value) {
    return update_config(key, string(value ? value : ""));
}

FSS_RESULT Indexer::update_config(const string& key, bool value) {
    return set_or_append(configPath(root), key, value, false);
}

FSS_RESULT Indexer::update_config(const string& key, int value) {
    return set_or_append(configPath(root), key, value, false);
}

FSS_RESULT Indexer::update_config(const string& key, int64_t value) {
    return set_or_append(configPath(root), key, value, false);
}

FSS_RESULT Indexer::update_config(const string& key, double value) {
    return set_or_append(configPath(root), key, value, false);
}

FSS_RESULT Indexer::update_config(const string& key, const std::vector<string>& values) {
    return set_list(configPath(root), key, values);
}


/// @brief Builds the index.
/// @throws `filesystem_error` if the root does not exist
FSS_RESULT Indexer::build() {
    if (!fs::is_directory(root))
    return {FSS_STATUS::CrawlErr, "Root path does not exist: " + root};
    try {
        std::vector<FileEntry> files;
        const string dbPath = DBPath(root).string();

        // make sure the schema exists and start from a clean table so a rebuild
        // never keeps rows for files that are gone
        initDB(root, dbPath);
        clearFilesTable(dbPath);

        FSCrawl(fs::path(root), files, blacklist());
        insertFileEntries(files, dbPath);
        update_metadata_table(dbPath, root);
        return {FSS_STATUS::Ok, ""};
    } catch (const FSSException& e) {
        return {e.status, e.what()};
    } catch (const std::exception& e) {
        return {FSS_STATUS::OtherErr, e.what()};
    }
}

std::unordered_set<string> Indexer::blacklist() const {
    const json config = read_config_object(configPath(root));

    auto it = config.find("blacklist");
    if (it == config.end() || !it->is_array()) return {};

    std::unordered_set<string> names;
    names.reserve(it->size());
    for (const auto& entry : *it) {
        if (entry.is_string()) names.insert(entry.get<string>());
    }
    return names;
}


// --- stubs -------------------------------------------------------------
// Declarations were restored in indexer.hpp so the existing call sites
// (ffi, tests, main) keep compiling/linking. Fill these in as the new
// Indexer API is built out.
// NOTE: update() lives in update.cpp and the query* methods in query.cpp,
// so they are intentionally not defined here.

/// @brief Cleanup all artifacts for this index.
void Indexer::done() { clearDB(dbPath); }

/// @brief Returns the index_metadata table as a key/value map.
std::unordered_map<string, string> Indexer::metadata() const { return fetch_metadata_for(dbPath); }

void Indexer::refresh() {}
std::unordered_map<string,string> Indexer::fetchMetaData() const {throw std::logic_error("fetching metadata (indexer.cpp) not yet implemented"); }

std::vector<string> Indexer::search(const string& text) const {
    std::vector<string> results;
    std::unordered_set<string> seen;

    auto add = [&](const std::vector<string>& found) {
        for (const auto& p : found)
            if (seen.insert(p).second) results.push_back(p);
    };

    add(queryExact(text.c_str()));
    add(querySubstr(text.c_str()));
    add(queryExtension(text.c_str()));
    return results;
}
