#pragma once
#include <filesystem>
#include <string>
#include "fss/fss.hpp"
#include <unordered_set>

inline const fs::path INDEX_REGISTER_PATH = appdata() / "registered_indices.txt";
inline const fs::path INDEX_CONFIG = appdata() / "config.json";

using Blacklist = std::unordered_set<std::string>;

void register_index(string root);
void clear_index_from_register(string root);
void registerd_indices();
void blacklist(const string& path);
Blacklist load_blacklist();
bool is_blacklisted(const fs::path& p, const Blacklist& bl);