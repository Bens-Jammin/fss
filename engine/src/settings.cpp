#include "settings.hpp"
#include <fstream>
#include <iostream>
#include <vector>
#include <string>
#include <cctype>
#include "nlohmann/json.hpp"
#include <fstream>
#include <unordered_set>

using json = nlohmann::json;

void register_index(string root) {

    // the register's parent data dir may not exist yet
    std::error_code dirErr;
    fs::create_directories(INDEX_REGISTER_PATH.parent_path(), dirErr);
    if (dirErr) {
        std::cerr << "FATAL: Could not create index register directory: "
                  << dirErr.message() << std::endl;
        return;
    }


    fs::path absolute_root = fs::absolute( fs::path(root) ).lexically_normal();
    string entry = absolute_root.string();
    for (char& c : entry) {
        if ((unsigned char)c < 128 && std::isalpha((unsigned char)c)) {
            c = std::tolower((unsigned char)c);
        }
    }

    // don't append a root that's already registered
    {
        std::ifstream existing(INDEX_REGISTER_PATH);
        string line;
        while (std::getline(existing, line)) {
            std::string lowerLine = line;
            for (char& c : lowerLine) {
                if ((unsigned char)c < 128 && std::isalpha((unsigned char)c)) {
                    c = std::tolower((unsigned char)c);
                }
            }
            if (lowerLine == entry) return;
        }
    }

    // app(end) to the file
    std::ofstream index_file(INDEX_REGISTER_PATH, std::ios::app);
    if (!index_file.is_open()) {
        std::cerr << "FATAL: Could not open index register!" << std::endl;
        return;
    }

    index_file << entry << std::endl;
}


void clear_index_from_register(string root);
void registerd_indices() {
    std::ifstream index_file(INDEX_REGISTER_PATH);
    if (!index_file.is_open()) {
        std::cerr << "FATAL: Could not open index register!" << std::endl;
    }

    std::stringstream buff;
    buff << index_file.rdbuf();


    std::vector<string> index_list;
    string line;

    int i = 0;
    // Read line-by-line from the stringstream into the vector
    while (std::getline(buff, line)) {
        index_list.push_back(line);
        std::cout << "- " << line << std::endl;
        i++;
    }
    std::cout << i << " total indexes registered." << std::endl;
}



Blacklist load_blacklist() {
    Blacklist set;
    std::ifstream in(INDEX_CONFIG);
    if (!in.is_open()) return set;

    json config = json::parse(in, nullptr, false);
    if (config.is_discarded() || !config.is_object()) return set;

    auto it = config.find("blacklist");
    if (it == config.end() || !it->is_array()) return set;

    for (const auto& v : *it)
        if (v.is_string()) set.insert(v.get<std::string>());
    return set;
}

bool is_blacklisted(const fs::path& p, const Blacklist& bl) {
    return bl.count(p.filename().string()) > 0;
}

// void blacklist(const std::string& name) {
//     if (name.empty()) return;

//     fs::create_directories(INDEX_CONFIG.parent_path());
//     json config = json::object();
//     std::ifstream in(INDEX_CONFIG);
//     if (in.is_open()) {
//         config = json::parse(in, nullptr, false);
//         if (config.is_discarded() || !config.is_object()) config = json::object();
//     }
//     in.close();

//     auto& list = config["blacklist"];
//     if (!list.is_array()) list = json::array();

//     // find if already exists
//     for (const auto& v : list)
//         if (v.is_string() && v.get<std::string>() == name) return;
//     list.push_back(name);

//     std::ofstream out(INDEX_CONFIG);
//     if (!out.is_open()) return;
//     out << config.dump(2);
// }