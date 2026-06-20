#pragma once

#include <string>
#include <optional>
#include <cstdint>

struct ProxyConfig {
    std::string type;
    std::string server;
    int port = 0;
    std::string username;
    std::string password;
    std::string secret;
};

struct DatabaseConfig {
    std::string host = "localhost";
    int port = 5432;
    std::string dbname = "tganalyser";
    std::string user = "tganalyser";
    std::string password = "tganalyser";
    std::string sslmode = "disable";
};

struct Config {
    int api_id = 0;
    std::string api_hash;
    std::string phone;
    std::optional<ProxyConfig> proxy;
    bool proxy_enabled = true;
    std::string app_version = "1.0";
    std::string tdlib_path;
    std::string font_path = "Geneva.ttf";
    std::optional<DatabaseConfig> database;
    bool quiet = false;

    static Config load(const std::string& path);
};
