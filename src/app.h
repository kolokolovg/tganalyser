#pragma once

#include <string>
#include <cstdint>

struct Options {
    std::string mode = "members";
    std::int64_t chat_id = 0;
    int days = 30;
    std::string config_path = "config.json";
    std::string tdlib_path;
    std::string output_dir;
    bool force_update = false;
    bool no_pdf = false;
    bool quiet = false;
};

class App {
public:
    explicit App(const Options& opts);
    int run();

private:
    Options opts_;

    int run_members();
    void print_usage(const char* argv0);
};

Options parse_args(int argc, char* argv[]);
