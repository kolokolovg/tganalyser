#pragma once

#include "config.h"
#include <libpq-fe.h>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>

struct Participant {
    std::int64_t user_id = 0;
    std::int64_t chat_id = 0;
    bool is_bot = false;
    bool is_deleted = false;
    std::string first_name;
    std::string last_name;
    std::string username;
    std::int64_t joined_date = 0;
    std::int64_t last_message_date = 0;
    int message_count = 0;
};

struct Message {
    std::string id;
    std::int64_t chat_id = 0;
    std::int64_t message_id = 0;
    std::int64_t message_thread_id = 0;
    std::int64_t sender_user_id = 0;
    std::int64_t date = 0;
    std::string media_type;
};

struct FetchState {
    std::int64_t chat_id = 0;
    std::int64_t message_thread_id = 0;
    std::int64_t min_message_id = 0;
    std::int64_t max_message_id = 0;
    std::int64_t min_date = 0;
    std::int64_t max_date = 0;
    int message_count = 0;
    bool exists = false;
};

class Db {
public:
    Db();
    ~Db();

    bool connect(const DatabaseConfig& config);
    void close();
    bool migrate(const std::string& migrations_dir);

private:
    bool apply_migrations(const std::string& migrations_dir);
    bool validate_tables();
    bool table_exists(const std::string& table_name);

public:
    bool upsert_chat(std::int64_t chat_id, const std::string& title,
                     const std::string& type, bool is_forum);
    bool upsert_participant(const Participant& p);
    bool upsert_participants(const std::vector<Participant>& participants);
    bool mark_left_participants(std::int64_t chat_id,
                                const std::vector<std::int64_t>& current_user_ids);
    bool upsert_message(const Message& msg);
    bool upsert_messages(const std::vector<Message>& messages);

    FetchState get_fetch_state(std::int64_t chat_id, std::int64_t message_thread_id = 0);
    bool update_fetch_state(const FetchState& state);

    std::vector<Participant> fetch_participants(std::int64_t chat_id);
    std::vector<Participant> analyze_participants(std::int64_t chat_id, std::int64_t since_ts);
    std::optional<std::string> get_chat_title(std::int64_t chat_id);

private:
    PGconn* conn_ = nullptr;

    bool exec_sql(const std::string& sql);
    bool exec_params(const std::string& sql, int n_params, const char* const* params,
                     const int* param_lengths = nullptr, const int* param_formats = nullptr);
    PGresult* query_params(const std::string& sql, int n_params, const char* const* params,
                           const int* param_lengths = nullptr, const int* param_formats = nullptr);
    std::string escape(const std::string& s);
};
