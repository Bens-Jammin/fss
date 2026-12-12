// misc helpers: maps a root path to its on-disk db file and returns current unix time
#include <filesystem>
#include <chrono>
#include <ctime>
#include <iostream>
#include <cstdint>
#include "utils.hpp"
namespace fs = std::filesystem;



std::int64_t epoch_now() {
    // 1. Get the current point in time
    auto now = std::chrono::system_clock::now();
    
    // 2. Extract duration since Jan 1, 1970
    auto duration = now.time_since_epoch();
    
    // 3. Cast duration specifically to seconds and extract the integer value
    return std::chrono::duration_cast<std::chrono::seconds>(duration).count();
}