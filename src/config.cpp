#include "config.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <iostream>
#include <cstdlib>

Config Config::load(const std::string& path) {
    std::ifstream f(path);
    if (!f.is_open()) {
        std::cerr << "Error: cannot open config file '" << path << "'" << std::endl;
        std::exit(1);
    }

    nlohmann::json j;
    try {
        j = nlohmann::json::parse(f);
    } catch (const std::exception& e) {
        std::cerr << "Error parsing config: " << e.what() << std::endl;
        std::exit(1);
    }

    Config cfg;
    cfg.api_id = j.at("api_id").get<int>();
    cfg.api_hash = j.at("api_hash").get<std::string>();
    cfg.phone = j.at("phone").get<std::string>();

    cfg.proxy_enabled = j.value("proxy_enabled", true);
    cfg.app_version = j.value("app_version", "1.0");
    cfg.tdlib_path = j.value("tdlib_path", "tdlib");
    cfg.font_path = j.value("font_path", "Geneva.ttf");

    if (j.contains("database") && !j["database"].is_null()) {
        auto& dj = j["database"];
        DatabaseConfig d;
        d.host = dj.value("host", "localhost");
        d.port = dj.value("port", 5432);
        d.dbname = dj.value("dbname", "tganalyser");
        d.user = dj.value("user", "tganalyser");
        d.password = dj.value("password", "tganalyser");
        d.sslmode = dj.value("sslmode", "disable");
        cfg.database = std::move(d);
    }

    if (j.contains("proxy") && !j["proxy"].is_null()) {
        auto& pj = j["proxy"];
        ProxyConfig p;
        p.type = pj.at("type").get<std::string>();
        p.server = pj.at("server").get<std::string>();
        p.port = pj.at("port").get<int>();
        p.username = pj.value("username", "");
        p.password = pj.value("password", "");
        p.secret = pj.value("secret", "");
        cfg.proxy = std::move(p);
    }

    return cfg;
}
