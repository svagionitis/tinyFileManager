/// @file main.cpp
/// @brief Thin entry point for tfm-cli (zero Qt).
#include <cstddef>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "CliApp.h"
#include "HttpClientConfig.h"
#include "LocalFileSystem.h"

int main(int argc, char* argv[]) {
    std::vector<std::string> args{};
    if (argc > 1) {
        args.reserve(static_cast<std::size_t>(argc - 1));
        for (int i{1}; i < argc; ++i) {
            args.emplace_back(argv[i]);
        }
    }

    tfm::file::LocalFileSystem fs{};
    std::unique_ptr<tfm::scraper::IHttpClient> http{
        tfm::scraper::makeHttpClient(tfm::scraper::HttpClientConfig{})};
    tfm::cli::CliApp app{fs, std::cout, std::cerr};
    if (http) {
        app.setHttpClient(http.get());
    }
    return static_cast<int>(app.run(args));
}
