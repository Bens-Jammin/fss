#pragma once
#include "fss/fss.hpp"
#include <sqlite3.h>
#include <vector>
#include <unordered_map>


void initDB(string root, string dbPath);

/// @brief Permanently deletes the index database at `dbPath`.
void clearDB(string dbPath);

bool DBExists(string dbPath);
sqlite3* openDB(string dbPath);
bool DBNeedsInit(const string& dbPath);
void clearFilesTable(const string& dbPath);
void execSQL(sqlite3* db, const char* command);
int execSQLWithSTDOUT(sqlite3* db, const char* command);

void insertFileEntries(const std::vector<FileEntry>& files, string dbPath);
void updateEntries(string dbPath, const std::vector<FileEntry>& entries);
void update_metadata_table(string dbPath, string root);
std::unordered_map<string, string> fetch_metadata_for(string dbPath);