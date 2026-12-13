#pragma once
#include "fss/fss.hpp"

bool FSCrawl(fs::path rootDir, std::vector<FileEntry>& entries, std::unordered_set<string> blacklist);


