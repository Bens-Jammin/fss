// C ABI (extern"C") layer exposing the indexer (init/update/query/metadata) to other languages
#include "ffi.h"
#include "db.hpp"
#include "fss/fss.hpp"
#include <cstring>
#include <cstdlib>
#include <sstream>

namespace {

char* to_owned_cstr(const std::string& s) {
    char* output = static_cast<char*>(std::malloc(s.size() + 1));
    if (!output) return nullptr;
    std::memcpy(output, s.c_str(), s.size() + 1);
    return output;
}

char* paths_to_cstr(const std::vector<std::string>& paths) {
    std::ostringstream oss;
    for (const auto& p : paths) {
        if (!p.empty()) oss << p << '\n';
    }
    return to_owned_cstr(oss.str());
}

} // namespace

struct fss_handle {
    Indexer index;
};


extern "C" bool fss_needs_build(const char* root) noexcept {
    if (root == nullptr) return false;
    try {
        return DBNeedsInit(DBPath(root).string());
    } catch (...) {
        // Unknown state: let fss_open() surface the real error.
        return true;
    }
}


extern "C" fss_handle* fss_open(const char* root) noexcept {
    try {
        return new fss_handle { Indexer(root) };
    } catch (...) { return nullptr; }
}


extern "C" void fss_close(fss_handle* handle) noexcept {
    delete handle; 
}

extern "C" void fss_handle_update(fss_handle* handle) noexcept {
    if (handle == nullptr) return;
    handle->index.update();   
}



extern "C" char* fss_search(fss_handle* handle, const char* msg) noexcept {
    if (handle == nullptr) return nullptr;
    try {
        auto results = handle->index.search(msg);

        std::ostringstream oss;
        for (auto& r : results) oss << r << '\n';
        return to_owned_cstr(oss.str());
    } catch (...) {
        return nullptr;
    }
}


extern "C" char* fss_handle_query_for(fss_handle* handle, const char* name) noexcept {
    if (handle == nullptr || name == nullptr) return nullptr;
    try {
        return paths_to_cstr(handle->index.queryExact(name));
    } catch (...) {
        return nullptr;
    }
}


extern "C" char* fss_handle_query_like(fss_handle* handle, const char* pattern) noexcept {
    if (handle == nullptr || pattern == nullptr) return nullptr;
    try {
        return paths_to_cstr(handle->index.querySubstr(pattern));
    } catch (...) {
        return nullptr;
    }
}


extern "C" char* fss_handle_query_extension(fss_handle* handle, const char* ext) noexcept {
    if (handle == nullptr || ext == nullptr) return nullptr;
    try {
        return paths_to_cstr(handle->index.queryExtension(ext));
    } catch (...) {
        return nullptr;
    }
}


extern "C" char* fetch_index_metadata(fss_handle* handle) noexcept {
    if (handle == nullptr) return nullptr;
    try {
        std::unordered_map<std::string, std::string> metadata = handle->index.fetchMetaData();

        std::ostringstream oss;
        for (const auto& [key, value] : metadata) {
            oss << key << '=' << value << '\n';
        }
        return to_owned_cstr(oss.str());
    } catch (...) {
        return nullptr;
    }
}


extern "C" void fss_free(char* str) noexcept {
    std::free(str);
}