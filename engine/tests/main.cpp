#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../include/fss/fss.hpp"
#include "../src/db.hpp"
#include "../src/ffi.h"
#include "../src/utils.hpp"
#include "../src/settings.hpp"
#include <fstream>
#include <thread>
#include <chrono>
#include <filesystem>
#include <string>
#include "doctest.h"
#include "nlohmann/json.hpp"
#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;


// --- fixtures -------------------------------------------------------------
// Every test owns a root under the system temp directory. A previous aborted
// run may have left a directory behind whose permissions were narrowed (see
// the permission-denied test), so cleanup widens them again first and never
// throws: cleanup problems must not fail the assertions that follow.

void forceRemoveAll(const fs::path& p) {
    std::error_code ec;
    if (!fs::exists(p, ec)) return;

    fs::permissions(p, fs::perms::owner_all, fs::perm_options::replace, ec);
    for (auto it = fs::recursive_directory_iterator(
             p, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code ignored;
        fs::permissions(it->path(), fs::perms::owner_all,
                        fs::perm_options::replace, ignored);
    }

    fs::remove_all(p, ec);
}

/// @brief Creates an empty temp root for a test, clearing any stale leftovers.
fs::path makeTempRoot(const char* name) {
    fs::path root = fs::temp_directory_path() / name;
    forceRemoveAll(root);
    fs::create_directories(root);
    return root;
}

void touchFile(const fs::path& p, const std::string& contents = "x") {
    fs::create_directories(p.parent_path());
    std::ofstream out(p);
    out << contents;
}

long long queryInt(sqlite3* db, const char* sql) {
    sqlite3_stmt* stmt = nullptr;
    REQUIRE(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_step(stmt) == SQLITE_ROW);
    long long val = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return val;
}

std::string queryText(sqlite3* db, const char* sql) {
    sqlite3_stmt* stmt = nullptr;
    REQUIRE(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK);
    REQUIRE(sqlite3_step(stmt) == SQLITE_ROW);
    const unsigned char* text = sqlite3_column_text(stmt, 0);
    std::string val = text ? reinterpret_cast<const char*>(text) : "";
    sqlite3_finalize(stmt);
    return val;
}


TEST_CASE("indexer finds files by extension") {
    // Self-contained fixture: never index the repo (or its parent) here, or
    // unrelated files on the machine change the expected counts.
    fs::path root = makeTempRoot("fss_test_extensions");
    for (const char* name : {"one.cpp", "two.cpp", "three.cpp", "four.cpp",
                             "five.cpp", "six.cpp", "notes.md", "app.js"})
        touchFile(root / name);

    Indexer indexer(root.string());
    CHECK(indexer.build().status == FSS_STATUS::Ok);

    CHECK(indexer.search(".cpp").size() == 6);
    CHECK(indexer.search(".md").size() == 1);
    CHECK(indexer.search(".js").size() == 1);
    CHECK(indexer.search(".rs").empty());

    forceRemoveAll(root);
}

TEST_CASE("indexer finds files by exact name") {
    fs::path root = makeTempRoot("fss_test_exact_name");

    for (auto p : {"a/main.cpp", "b/main.cpp", "c/main.cpp",
                   "Makefile", "x/Makefile", "doctest.h"})
        touchFile(root / p);

    {
        Indexer indexer(root.string());
        
        CHECK(indexer.search("doctest.h").size() == 1);
        CHECK(indexer.search("main.cpp").size() == 3);
        CHECK(indexer.search("Makefile").size() == 2);
        CHECK(indexer.search("main.js").empty());
    }
    forceRemoveAll(root);
}
    
TEST_CASE("indexers on different root stay independent") {
        
    fs::path rootA = fs::temp_directory_path() / "fss_test_root1";
    fs::path rootB = fs::temp_directory_path() / "fss_test_root2";

    forceRemoveAll(rootA);
    forceRemoveAll(rootB);
    fs::create_directories(rootA);
    fs::create_directories(rootB);

    {
        std::ofstream out(rootA / "only_in_a.rootA_marker");
        out << "belongs to root A\n";
    }
    {
        std::ofstream out(rootB / "only_in_b.rootB_marker");
        out << "belongs to root B\n";
    }

    Indexer indexerA(rootA.string());
    indexerA.build();

    Indexer indexerB(rootB.string());
    indexerB.build();


    // Sanity: they resolved to different DB files
    CHECK(DBPath(rootA.string()) != DBPath(rootB.string()));

    // Each indexer finds its own file...
    CHECK(indexerA.search(".rootA_marker").size() == 1);
    CHECK(indexerB.search(".rootB_marker").size() == 1);

    // ...and does NOT see the other root's file
    CHECK(indexerA.search(".rootB_marker").empty());
    CHECK(indexerB.search(".rootA_marker").empty());


    // Cleanup
    forceRemoveAll(rootA);
    forceRemoveAll(rootB);
}


TEST_CASE("a nonexistent root is tolerated, and build/update report it") {
    fs::path badRoot = fs::temp_directory_path() / "fss_test_does_not_exist_xyz";
    forceRemoveAll(badRoot); // make sure it really doesn't exist

    Indexer indexer(badRoot.string()); // constructing must not throw

    CHECK(indexer.build().status == FSS_STATUS::CrawlErr);
    CHECK(indexer.update().status == FSS_STATUS::CrawlErr);
}


TEST_CASE("indexer skips permission-denied subdirectories without failing the whole update") {
    fs::path root = makeTempRoot("fss_test_perm_root");
    fs::path lockedDir = root / "locked";
    fs::path lockedFile = lockedDir / "secret.txt";
    fs::path visibleFile = root / "visible.marker";

    fs::create_directories(lockedDir);
    touchFile(lockedFile, "should not be indexed\n");
    touchFile(visibleFile, "should be indexed\n");

    fs::permissions(lockedDir, fs::perms::none, fs::perm_options::replace);

    int markerCount = 0;
    {
        Indexer indexer(root.string());
        FSS_RESULT r = indexer.build();

        // overall update should still succeed even though one subdir was unreadable
        CHECK(r.status == FSS_STATUS::Ok);

        // the file we could reach is indexed
        markerCount = static_cast<int>(indexer.search(".marker").size());
    }
    CHECK(markerCount == 1);

    // restore perms so cleanup can actually delete the directory
    fs::permissions(lockedDir, fs::perms::owner_all, fs::perm_options::replace);
    forceRemoveAll(root);
}

TEST_CASE("update is a no-op when nothing changed since last index") {
    fs::path root = fs::temp_directory_path() / "fss_test_noop_root";
    forceRemoveAll(root);
    fs::create_directories(root);
    { std::ofstream out(root / "file1.txt"); out << "hello\n"; }

    Indexer indexer(root.string());
    FSS_RESULT first = indexer.build();
    CHECK(first.status == FSS_STATUS::Ok);

    size_t countAfterFirst = indexer.search(".txt").size();

    // run again immediately, nothing on disk changed
    FSS_RESULT second = indexer.update();
    CHECK(second.status == FSS_STATUS::Ok);

    
    // index contents should be identical, not duplicated or emptied
    CHECK(indexer.search(".txt").size() == countAfterFirst);

    forceRemoveAll(root);
}


TEST_CASE("a corrupt/non-sqlite file at the db path is discarded and rebuilt") {
    fs::path root = makeTempRoot("fss_test_corrupt_root");
    touchFile(root / "file.txt", "hello\n");

    fs::path dbPath = DBPath(root.string());
    fs::create_directories(dbPath.parent_path());
    { std::ofstream bogus(dbPath); bogus << "not a real sqlite file"; }

    // Constructing must recover instead of failing: the bogus file is dropped
    // and a fresh schema + cold build take its place.
    Indexer indexer(root.string());

    CHECK(DBExists(dbPath.string()));
    CHECK_FALSE(DBNeedsInit(dbPath.string()));
    CHECK(indexer.search(".txt").size() == 1);

    sqlite3* db = openDB(dbPath.string());
    CHECK(queryText(db, "PRAGMA integrity_check;") == "ok");
    sqlite3_close(db);

    forceRemoveAll(root);
}


TEST_CASE("ffi handle reuses one index and queries never update it") {
    fs::path root = fs::temp_directory_path() / "fss_test_ffi_root";
    forceRemoveAll(root);
    fs::create_directories(root);
    { std::ofstream out(root / "first.marker"); out << "one\n"; }

    fss_handle* handle = fss_open(root.string().c_str());
    REQUIRE(handle != nullptr);

    auto query = [&](const std::string& text) {
        char* raw = fss_search(handle, text.c_str());
        REQUIRE(raw != nullptr);
        std::string results(raw);
        fss_free(raw);
        return results;
    };

    // opening a cold index builds it, so the first query already sees the file
    CHECK(query(".marker").find("first.marker") != std::string::npos);

    // a file added after opening is invisible until an explicit update: the
    // query must neither rebuild nor error on the now-stale index
    { std::ofstream out(root / "second.marker"); out << "two\n"; }
    CHECK(query(".marker").find("second.marker") == std::string::npos);

    // an explicit update is allowed and does not disturb the handle
    fss_handle_update(handle);
    CHECK(query(".marker").find("first.marker") != std::string::npos);

    fss_close(handle);
    forceRemoveAll(root);
}

TEST_CASE("check a metadata table is created when an index is made") {
    fs::path root = makeTempRoot("fss_test_metadata_root");
    touchFile(root / "file1.txt", "hello\n");

    Indexer indexer = Indexer(root.string());
    indexer.build();

    std::string dbPath = DBPath(root.string()).string();
    sqlite3* db = openDB(dbPath);

    auto row_count = queryInt(db, "SELECT COUNT(*) FROM index_metadata");
    CHECK(row_count == 1);

    auto root_val = queryText(db, "SELECT root FROM index_metadata WHERE id = 1");
    CHECK(root_val == root);

    auto last_update = queryInt(db, "SELECT last_update FROM index_metadata WHERE id = 1");
    CHECK(last_update > 0);

    sqlite3_close(db);
    forceRemoveAll(root);
}


TEST_CASE("same normalized path (lowercase) is not registered more than once") {
    fs::path root = fs::temp_directory_path() / "fss_test_reg_root";
    forceRemoveAll(root);
    fs::create_directories(root);
    { std::ofstream out(root / "file.txt"); out << "hello\n"; }

    // Create indexer twice with different case variations
    {
        Indexer indexer1(root.string());
    }
    {
        std::string rootUpper = root.string();
        for (char& c : rootUpper) {
            if (std::isalpha((unsigned char)c)) c = std::toupper((unsigned char)c);
        }
        Indexer indexer2(rootUpper);
    }

    // Count occurrences of the normalized path in the register
    std::ifstream reg(INDEX_REGISTER_PATH);
    REQUIRE(reg.is_open());
    std::string line;
    int count = 0;
    fs::path absRoot = fs::absolute(root).lexically_normal();
    std::string normalized = absRoot.string();
    for (char& c : normalized) {
        if ((unsigned char)c < 128 && std::isalpha((unsigned char)c)) c = std::tolower((unsigned char)c);
    }
    while (std::getline(reg, line)) {
        std::string lowerLine = line;
        // trim whitespace
        while (!lowerLine.empty() && (lowerLine.back() == '\r' || lowerLine.back() == '\n')) lowerLine.pop_back();
        for (char& c : lowerLine) {
            if ((unsigned char)c < 128 && std::isalpha((unsigned char)c)) c = std::tolower((unsigned char)c);
        }
        if (lowerLine == normalized) {
            count++;
        }
    }
    CHECK(count == 1);

    // cleanup
    try { fs::remove(DBPath(root.string())); } catch (...) {}
    forceRemoveAll(root);
}


TEST_CASE("a new index is created with the default config structure") {
    fs::path root = makeTempRoot("fss_test_config_defaults");

    Indexer indexer(root.string());

    std::ifstream in(configPath(root));
    REQUIRE(in.is_open());
    nlohmann::json cfg = nlohmann::json::parse(in, nullptr, false);

    REQUIRE_FALSE(cfg.is_discarded());
    CHECK(cfg["version"] == 3); // defaults say 1, the migrations bump it to 3
    CHECK(cfg["blacklist"] == nlohmann::json({"target", "node_modules", ".git", ".cargo", ".rustup", ".vscode", ".local"}));

    forceRemoveAll(root);
}


TEST_CASE("config defaults never overwrite values the user already set") {
    fs::path root = makeTempRoot("fss_test_config_keep");
    fs::create_directories(configPath(root).parent_path());
    { std::ofstream out(configPath(root)); out << R"({"version": 42, "theme": "dark"})"; }

    Indexer indexer(root.string());

    std::ifstream in(configPath(root));
    REQUIRE(in.is_open());
    nlohmann::json cfg = nlohmann::json::parse(in, nullptr, false);

    REQUIRE_FALSE(cfg.is_discarded());
    CHECK(cfg["version"] == 42);        // existing value wins
    CHECK(cfg["theme"] == "dark");      // unrelated key survives
    CHECK(cfg["blacklist"].is_array()); // missing key still gets the default

    forceRemoveAll(root);
}


TEST_CASE("an empty root builds an empty index without errors") {
    fs::path root = makeTempRoot("fss_test_empty_root");

    Indexer indexer(root.string());
    CHECK(indexer.build().status == FSS_STATUS::Ok);

    CHECK(indexer.search("anything").empty());

    // still writes index_metadata even with nothing to index
    sqlite3* db = openDB(DBPath(root.string()).string());
    CHECK(queryText(db, "SELECT root FROM index_metadata WHERE id = 1") == root.string());
    sqlite3_close(db);

    forceRemoveAll(root);
}


TEST_CASE("rebuilding the same root does not duplicate or lose entries") {
    fs::path root = makeTempRoot("fss_test_rebuild_root");
    touchFile(root / "a.txt");
    touchFile(root / "sub" / "b.txt");

    Indexer indexer(root.string());

    CHECK(indexer.build().status == FSS_STATUS::Ok);
    CHECK(indexer.search(".txt").size() == 2);

    // build() starts from a clean table, so a second build must be stable
    CHECK(indexer.build().status == FSS_STATUS::Ok);
    CHECK(indexer.search(".txt").size() == 2);

    // a second indexer on the same root sees the same rows, not copies
    Indexer second(root.string());
    CHECK(second.build().status == FSS_STATUS::Ok);
    CHECK(indexer.search(".txt").size() == 2);

    forceRemoveAll(root);
}


TEST_CASE("permanently_delete removes index data but leaves the indexed root") {
    fs::path root = makeTempRoot("fss_test_delete_root");
    touchFile(root / "keep.txt", "keep me\n");

    Indexer indexer(root.string());
    indexer.build();

    const fs::path dbPath = DBPath(root.string());
    const fs::path cfgPath = configPath(root.string());
    CHECK(fs::exists(dbPath));
    CHECK(fs::exists(cfgPath));

    indexer.destroy(); // permanently_delete() is private; destroy() is the public entry point
    CHECK_FALSE(fs::exists(dbPath));
    CHECK_FALSE(fs::exists(cfgPath));
    // the indexed root itself must never be touched
    CHECK(fs::exists(root));
    CHECK(fs::exists(root / "keep.txt"));

    forceRemoveAll(root);
}


TEST_CASE("substring query matches anywhere in the name, case-insensitively") {
    fs::path root = makeTempRoot("fss_test_substr_root");
    touchFile(root / "reports" / "Q3_SUMMARY.txt");
    touchFile(root / "summary_draft.md");
    touchFile(root / "unrelated.log");

    Indexer indexer(root.string());

    CHECK(indexer.search("summary").size() == 2);
    CHECK(indexer.search("SUMMARY").size() == 2);
    CHECK(indexer.search("draft").size() == 1);
    CHECK(indexer.search("missing").empty());

    forceRemoveAll(root);
}
