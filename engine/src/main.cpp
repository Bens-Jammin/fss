// #include "fss/indexer.hpp"
#include "settings.hpp"
#include <vector>
#include "fss/indexer.hpp"
#include <iostream>
int main() {
    // std::cout << "hello from main!\n";

    // std::vector<string> blacklisted_files = {"release", "main.cpp"};
    // for (const string& name : blacklisted_files) {
    //     blacklist(name);
    // }

    Indexer indexer = Indexer("C:/Users/benem");
    // auto results = indexer.queryExtension(".cpp");
    // for (auto i : results) {
    //     std::cout << i << "\n";
    // }

    // std::cout << "==== metadata ====\n";
    // for (const auto& [key, value] : indexer.metadata()) {
    //     std::cout << key << ": " << value << "\n";
    // }
    registerd_indices();
    std::cout << "searching for a blacklisted file...." <<std::endl; 
    std::vector<string> results;
    results = indexer.queryExact("main.cpp");
    std::cout << "found " << results.size() << " result(s)" << std::endl;
    for(string s : results ) std::cout << " - " << s << std::endl;

    results = indexer.queryExact("main.rs");
    std::cout << "found " << results.size() << " result(s)" << std::endl; 
    for(string s : results ) std::cout << " - " << s << std::endl;

    return 0;
}