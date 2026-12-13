#include "crawler.hpp"
#include "db.hpp"
#include "settings.hpp"
#include "fss/indexer.hpp"
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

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

    // 2. Create the schema when the db is missing/corrupt/uninitialised, then
    //    build a cold index so the first query already has data.
    const bool cold = DBNeedsInit(dbPath);
    if (cold) {
        clearDB(dbPath); // discard an empty or non-sqlite file
        initDB(root, dbPath);
    }

    // 3. Create the per-index config file
    std::ofstream file(config);
    if (!file) {
        std::cerr << "Failed to create config file: " << config << '\n';
        return;
    }

    // 4. Only register roots that actually exist on disk
    if (!fs::is_directory(root)) return;
    register_index(root);

    // 5. A cold index is built eagerly; a warm one is left for update()
    if (cold) {
        FSS_RESULT res = build();
        if (res.status != FSS_STATUS::Ok)
            throw FSSException(res.status, res.message);
    }
}


// indexer.cpp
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

        FSCrawl(fs::path(root), files);
        insertFileEntries(files, dbPath);
        update_metadata_table(dbPath, root);
        return {FSS_STATUS::Ok, ""};
    } catch (const FSSException& e) {
        return {e.status, e.what()};
    } catch (const std::exception& e) {
        return {FSS_STATUS::OtherErr, e.what()};
    }
    return {FSS_STATUS::Ok, "success"};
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
std::unordered_map<string, string> Indexer::metadata() {
    return fetch_metadata_for(dbPath);
}

void Indexer::refresh() {}
void Indexer::fetchMetaData() {}
void Indexer::search() {}
