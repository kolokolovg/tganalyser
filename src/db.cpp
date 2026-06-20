#include "db.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <algorithm>
#include <cstring>

namespace fs = std::filesystem;

static std::string build_conninfo(const DatabaseConfig& config) {
    std::ostringstream oss;
    oss << "host=" << config.host
        << " port=" << config.port
        << " dbname=" << config.dbname
        << " user=" << config.user
        << " password=" << config.password
        << " sslmode=" << config.sslmode;
    return oss.str();
}

Db::Db() = default;

Db::~Db() {
    close();
}

void Db::close() {
    if (conn_) {
        PQfinish(conn_);
        conn_ = nullptr;
    }
}

bool Db::connect(const DatabaseConfig& config) {
    close();
    conn_ = PQconnectdb(build_conninfo(config).c_str());
    if (PQstatus(conn_) != CONNECTION_OK) {
        std::cerr << "DB connection failed: " << PQerrorMessage(conn_) << std::endl;
        close();
        return false;
    }
    return true;
}

bool Db::exec_sql(const std::string& sql) {
    PGresult* res = PQexec(conn_, sql.c_str());
    bool ok = PQresultStatus(res) == PGRES_COMMAND_OK || PQresultStatus(res) == PGRES_TUPLES_OK;
    if (!ok) {
        std::cerr << "SQL error: " << PQerrorMessage(conn_) << std::endl;
        std::cerr << "Query: " << sql.substr(0, 200) << "..." << std::endl;
    }
    PQclear(res);
    return ok;
}

bool Db::exec_params(const std::string& sql, int n_params, const char* const* params,
                     const int* param_lengths, const int* param_formats) {
    PGresult* res = PQexecParams(conn_, sql.c_str(), n_params, nullptr, params,
                                 param_lengths, param_formats, 0);
    bool ok = PQresultStatus(res) == PGRES_COMMAND_OK || PQresultStatus(res) == PGRES_TUPLES_OK;
    if (!ok) {
        std::cerr << "SQL error: " << PQerrorMessage(conn_) << std::endl;
    }
    PQclear(res);
    return ok;
}

PGresult* Db::query_params(const std::string& sql, int n_params, const char* const* params,
                           const int* param_lengths, const int* param_formats) {
    PGresult* res = PQexecParams(conn_, sql.c_str(), n_params, nullptr, params,
                                 param_lengths, param_formats, 0);
    if (PQresultStatus(res) != PGRES_TUPLES_OK) {
        std::cerr << "SQL query error: " << PQerrorMessage(conn_) << std::endl;
        PQclear(res);
        return nullptr;
    }
    return res;
}

static std::string read_file(const fs::path& path) {
    std::ifstream f(path);
    if (!f.is_open()) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool Db::table_exists(const std::string& table_name) {
    const char* name = table_name.c_str();
    PGresult* res = query_params(
        "SELECT 1 FROM information_schema.tables "
        "WHERE table_schema = 'public' AND table_name = $1",
        1, &name);
    bool exists = res && PQntuples(res) > 0;
    if (res) PQclear(res);
    return exists;
}

bool Db::validate_tables() {
    static const std::vector<std::string> expected = {
        "schema_migrations", "chats", "participants", "messages", "chat_fetch_state"
    };
    bool ok = true;
    for (const auto& t : expected) {
        if (!table_exists(t)) {
            std::cerr << "Validation failed: table '" << t << "' does not exist" << std::endl;
            ok = false;
        }
    }
    return ok;
}

bool Db::apply_migrations(const std::string& migrations_dir) {
    if (!exec_sql("CREATE TABLE IF NOT EXISTS schema_migrations ("
                  "version INTEGER PRIMARY KEY,"
                  "applied_at TIMESTAMP DEFAULT NOW())")) {
        return false;
    }

    std::vector<fs::path> files;
    if (fs::exists(migrations_dir) && fs::is_directory(migrations_dir)) {
        for (const auto& entry : fs::directory_iterator(migrations_dir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".sql") {
                files.push_back(entry.path());
            }
        }
    }

    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
        return a.filename().string() < b.filename().string();
    });

    for (const auto& file : files) {
        std::string name = file.filename().string();
        int version = 0;
        try {
            version = std::stoi(name.substr(0, name.find('_')));
        } catch (...) {
            std::cerr << "Skipping migration file without numeric prefix: " << name << std::endl;
            continue;
        }

        const char* ver_param = nullptr;
        std::string ver_str = std::to_string(version);
        ver_param = ver_str.c_str();
        PGresult* check = query_params("SELECT 1 FROM schema_migrations WHERE version = $1",
                                       1, &ver_param);
        bool already_applied = check && PQntuples(check) > 0;
        if (check) PQclear(check);

        if (already_applied) continue;

        std::string sql = read_file(file);
        if (sql.empty()) {
            std::cerr << "Empty migration file: " << name << std::endl;
            continue;
        }

        if (!exec_sql("BEGIN")) return false;
        if (!exec_sql(sql)) {
            exec_sql("ROLLBACK");
            return false;
        }

        const char* v = ver_str.c_str();
        if (!exec_params("INSERT INTO schema_migrations (version) VALUES ($1)", 1, &v)) {
            exec_sql("ROLLBACK");
            return false;
        }

        if (!exec_sql("COMMIT")) {
            exec_sql("ROLLBACK");
            return false;
        }

        std::cout << "Applied migration " << version << ": " << name << std::endl;
    }

    return true;
}

bool Db::migrate(const std::string& migrations_dir) {
    if (!apply_migrations(migrations_dir)) return false;

    if (validate_tables()) return true;

    std::cerr << "Some tables are missing. Clearing migration history and reapplying..." << std::endl;

    if (!exec_sql("TRUNCATE TABLE schema_migrations")) return false;

    if (!apply_migrations(migrations_dir)) return false;

    if (!validate_tables()) {
        std::cerr << "Fatal: tables are still missing after reapplying migrations" << std::endl;
        return false;
    }

    std::cout << "Migrations reapplied successfully" << std::endl;
    return true;
}

bool Db::upsert_chat(std::int64_t chat_id, const std::string& title,
                     const std::string& type, bool is_forum) {
    std::string id = std::to_string(chat_id);
    const char* params[4] = { id.c_str(), title.c_str(), type.c_str(), nullptr };
    std::string forum_str = is_forum ? "true" : "false";
    params[3] = forum_str.c_str();
    return exec_params(
        "INSERT INTO chats (id, title, type, is_forum, updated_at) "
        "VALUES ($1::bigint, $2, $3, $4::boolean, NOW()) "
        "ON CONFLICT (id) DO UPDATE SET "
        "title = EXCLUDED.title, type = EXCLUDED.type, is_forum = EXCLUDED.is_forum, updated_at = NOW()",
        4, params);
}

bool Db::upsert_participant(const Participant& p) {
    return upsert_participants({p});
}

bool Db::upsert_participants(const std::vector<Participant>& participants) {
    if (participants.empty()) return true;

    std::ostringstream sql;
    sql << "INSERT INTO participants (user_id, chat_id, is_bot, is_deleted, first_name, last_name, username, joined_date, updated_at) VALUES ";

    std::vector<std::string> values;
    std::vector<const char*> params;

    for (std::size_t i = 0; i < participants.size(); ++i) {
        const auto& p = participants[i];
        std::size_t base = i * 8;
        if (i > 0) sql << ", ";
        sql << "($" << (base + 1) << "::bigint, $" << (base + 2) << "::bigint, $"
            << (base + 3) << "::boolean, $" << (base + 4) << "::boolean, $"
            << (base + 5) << ", $" << (base + 6) << ", $" << (base + 7)
            << ", $" << (base + 8) << "::bigint, NOW())";
    }

    sql << " ON CONFLICT (chat_id, user_id) DO UPDATE SET "
        "is_bot = EXCLUDED.is_bot, is_deleted = EXCLUDED.is_deleted, "
        "first_name = EXCLUDED.first_name, last_name = EXCLUDED.last_name, "
        "username = EXCLUDED.username, joined_date = EXCLUDED.joined_date, "
        "updated_at = NOW()";

    std::vector<std::string> param_storage;
    param_storage.reserve(participants.size() * 8);
    for (const auto& p : participants) {
        param_storage.push_back(std::to_string(p.user_id));
        param_storage.push_back(std::to_string(p.chat_id));
        param_storage.push_back(p.is_bot ? "true" : "false");
        param_storage.push_back(p.is_deleted ? "true" : "false");
        param_storage.push_back(p.first_name);
        param_storage.push_back(p.last_name);
        param_storage.push_back(p.username);
        param_storage.push_back(std::to_string(p.joined_date));
    }

    params.reserve(param_storage.size());
    for (const auto& s : param_storage) {
        params.push_back(s.c_str());
    }

    return exec_params(sql.str().c_str(), static_cast<int>(params.size()), params.data());
}

bool Db::mark_left_participants(std::int64_t chat_id,
                                const std::vector<std::int64_t>& current_user_ids) {
    std::ostringstream oss;
    oss << "UPDATE participants SET left_at = NOW() "
        "WHERE chat_id = " << chat_id << " AND left_at IS NULL";

    if (!current_user_ids.empty()) {
        oss << " AND user_id NOT IN (";
        for (std::size_t i = 0; i < current_user_ids.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << current_user_ids[i];
        }
        oss << ")";
    }

    return exec_sql(oss.str());
}

bool Db::upsert_message(const Message& msg) {
    return upsert_messages({msg});
}

bool Db::upsert_messages(const std::vector<Message>& messages) {
    if (messages.empty()) return true;

    // PostgreSQL limit: 65535 parameters per query. Each message uses 7 params.
    constexpr std::size_t batch_size = 5000;

    for (std::size_t offset = 0; offset < messages.size(); offset += batch_size) {
        std::size_t end = std::min(offset + batch_size, messages.size());
        std::size_t count = end - offset;

        std::ostringstream sql;
        sql << "INSERT INTO messages (id, chat_id, message_id, message_thread_id, sender_user_id, date, media_type) VALUES ";

        for (std::size_t i = 0; i < count; ++i) {
            std::size_t base = i * 7;
            if (i > 0) sql << ", ";
            sql << "($" << (base + 1) << ", $" << (base + 2) << "::bigint, $"
                << (base + 3) << "::bigint, $" << (base + 4) << "::bigint, $"
                << (base + 5) << "::bigint, $" << (base + 6) << "::bigint, $"
                << (base + 7) << ")";
        }

        sql << " ON CONFLICT (chat_id, message_id) DO NOTHING";

        std::vector<std::string> param_storage;
        param_storage.reserve(count * 7);
        for (std::size_t i = offset; i < end; ++i) {
            const auto& m = messages[i];
            param_storage.push_back(m.id);
            param_storage.push_back(std::to_string(m.chat_id));
            param_storage.push_back(std::to_string(m.message_id));
            param_storage.push_back(std::to_string(m.message_thread_id));
            param_storage.push_back(std::to_string(m.sender_user_id));
            param_storage.push_back(std::to_string(m.date));
            param_storage.push_back(m.media_type);
        }

        std::vector<const char*> params;
        params.reserve(param_storage.size());
        for (const auto& s : param_storage) {
            params.push_back(s.c_str());
        }

        if (!exec_params(sql.str().c_str(), static_cast<int>(params.size()), params.data())) {
            return false;
        }
    }

    return true;
}

FetchState Db::get_fetch_state(std::int64_t chat_id, std::int64_t message_thread_id) {
    FetchState state;
    state.chat_id = chat_id;
    state.message_thread_id = message_thread_id;

    std::string cid = std::to_string(chat_id);
    std::string tid = std::to_string(message_thread_id);
    const char* params[2] = { cid.c_str(), tid.c_str() };
    PGresult* res = query_params("SELECT min_message_id, max_message_id, min_date, max_date, message_count "
                                 "FROM chat_fetch_state WHERE chat_id = $1::bigint AND message_thread_id = $2::bigint",
                                 2, params);
    if (!res) return state;

    if (PQntuples(res) > 0) {
        state.exists = true;
        state.min_message_id = std::stoll(PQgetvalue(res, 0, 0));
        state.max_message_id = std::stoll(PQgetvalue(res, 0, 1));
        state.min_date = std::stoll(PQgetvalue(res, 0, 2));
        state.max_date = std::stoll(PQgetvalue(res, 0, 3));
        state.message_count = std::atoi(PQgetvalue(res, 0, 4));
    }

    PQclear(res);
    return state;
}

bool Db::update_fetch_state(const FetchState& state) {
    std::string cid = std::to_string(state.chat_id);
    std::string tid = std::to_string(state.message_thread_id);
    std::string min_id = std::to_string(state.min_message_id);
    std::string max_id = std::to_string(state.max_message_id);
    std::string min_date = std::to_string(state.min_date);
    std::string max_date = std::to_string(state.max_date);
    std::string count = std::to_string(state.message_count);

    const char* params[7] = { cid.c_str(), tid.c_str(), min_id.c_str(), max_id.c_str(),
                              min_date.c_str(), max_date.c_str(), count.c_str() };

    return exec_params(
        "INSERT INTO chat_fetch_state (chat_id, message_thread_id, min_message_id, max_message_id, min_date, max_date, message_count, updated_at) "
        "VALUES ($1::bigint, $2::bigint, $3::bigint, $4::bigint, $5::bigint, $6::bigint, $7::int, NOW()) "
        "ON CONFLICT (chat_id, message_thread_id) DO UPDATE SET "
        "min_message_id = EXCLUDED.min_message_id, max_message_id = EXCLUDED.max_message_id, "
        "min_date = EXCLUDED.min_date, max_date = EXCLUDED.max_date, "
        "message_count = EXCLUDED.message_count, updated_at = NOW()",
        7, params);
}

std::vector<Participant> Db::fetch_participants(std::int64_t chat_id) {
    std::vector<Participant> result;
    std::string id = std::to_string(chat_id);
    const char* params[1] = { id.c_str() };
    PGresult* res = query_params("SELECT user_id, chat_id, is_bot, is_deleted, first_name, last_name, "
                                 "username, joined_date, last_message_date, message_count "
                                 "FROM participants WHERE chat_id = $1::bigint",
                                 1, params);
    if (!res) return result;

    int rows = PQntuples(res);
    result.reserve(rows);
    for (int i = 0; i < rows; ++i) {
        Participant p;
        p.user_id = std::stoll(PQgetvalue(res, i, 0));
        p.chat_id = std::stoll(PQgetvalue(res, i, 1));
        p.is_bot = PQgetvalue(res, i, 2)[0] == 't';
        p.is_deleted = PQgetvalue(res, i, 3)[0] == 't';
        p.first_name = PQgetvalue(res, i, 4);
        p.last_name = PQgetvalue(res, i, 5);
        p.username = PQgetvalue(res, i, 6);
        p.joined_date = std::stoll(PQgetvalue(res, i, 7));
        if (!PQgetisnull(res, i, 8)) p.last_message_date = std::stoll(PQgetvalue(res, i, 8));
        p.message_count = std::atoi(PQgetvalue(res, i, 9));
        result.push_back(p);
    }

    PQclear(res);
    return result;
}

std::vector<Participant> Db::analyze_participants(std::int64_t chat_id, std::int64_t since_ts) {
    std::vector<Participant> result;
    std::string cid = std::to_string(chat_id);
    std::string since = std::to_string(since_ts);
    const char* params[2] = { cid.c_str(), since.c_str() };

    PGresult* res = query_params(
        "SELECT p.user_id, p.chat_id, p.is_bot, p.is_deleted, p.first_name, p.last_name, "
        "p.username, p.joined_date, COALESCE(s.msg_count, 0) AS message_count, s.last_msg_date "
        "FROM participants p "
        "LEFT JOIN ("
        "  SELECT sender_user_id, COUNT(*) AS msg_count, MAX(date) AS last_msg_date "
        "  FROM messages WHERE chat_id = $1::bigint AND date >= $2::bigint "
        "  GROUP BY sender_user_id"
        ") s ON p.user_id = s.sender_user_id "
        "WHERE p.chat_id = $1::bigint",
        2, params);

    if (!res) return result;

    int rows = PQntuples(res);
    result.reserve(rows);
    for (int i = 0; i < rows; ++i) {
        Participant p;
        p.user_id = std::stoll(PQgetvalue(res, i, 0));
        p.chat_id = std::stoll(PQgetvalue(res, i, 1));
        p.is_bot = PQgetvalue(res, i, 2)[0] == 't';
        p.is_deleted = PQgetvalue(res, i, 3)[0] == 't';
        p.first_name = PQgetvalue(res, i, 4);
        p.last_name = PQgetvalue(res, i, 5);
        p.username = PQgetvalue(res, i, 6);
        p.joined_date = std::stoll(PQgetvalue(res, i, 7));
        p.message_count = std::atoi(PQgetvalue(res, i, 8));
        if (!PQgetisnull(res, i, 9)) p.last_message_date = std::stoll(PQgetvalue(res, i, 9));
        result.push_back(p);
    }

    PQclear(res);
    return result;
}

std::optional<std::string> Db::get_chat_title(std::int64_t chat_id) {
    std::string id = std::to_string(chat_id);
    const char* params[1] = { id.c_str() };
    PGresult* res = query_params("SELECT title FROM chats WHERE id = $1::bigint", 1, params);
    if (!res) return std::nullopt;

    std::optional<std::string> title;
    if (PQntuples(res) > 0) {
        title = PQgetvalue(res, 0, 0);
    }
    PQclear(res);
    return title;
}
