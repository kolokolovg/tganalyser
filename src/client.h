#pragma once

#include "config.h"
#include "db.h"
#include "progress_logger.h"
#include <td/telegram/td_json_client.h>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <map>

struct ChatInfo {
    std::int64_t id = 0;
    std::string title;
    std::string type;
    bool is_forum = false;
    std::int64_t supergroup_id = 0;
    std::int64_t basic_group_id = 0;
};

struct UserInfo {
    std::int64_t id = 0;
    bool is_bot = false;
    bool is_deleted = false;
    std::string first_name;
    std::string last_name;
    std::string username;
};

class Client {
public:
    explicit Client(const Config& config);
    ~Client();

    bool init();
    void shutdown();

    bool authorize();

    std::vector<ChatInfo> get_chats();
    std::optional<ChatInfo> get_chat(std::int64_t chat_id);
    void seed_user_cache(const std::vector<Participant>& participants);
    std::vector<Participant> get_supergroup_members(std::int64_t supergroup_id, std::int64_t chat_id);
    std::vector<Participant> get_basic_group_members(std::int64_t basic_group_id, std::int64_t chat_id);
    std::optional<UserInfo> get_user(std::int64_t user_id);
    std::vector<std::int64_t> get_forum_topics(std::int64_t chat_id);

    // Fetches messages for chat/thread within [since_ts, now].
    // Returns collected messages and updates max/min date seen.
    // last_known_min_id / last_known_max_id define the message_id range already
    // stored in DB (0 if not known). Forward pass fetches newer messages,
    // backward pass fetches older messages when since_ts extends before the
    // known range.
    std::vector<Message> fetch_messages(std::int64_t chat_id,
                                        std::int64_t message_thread_id,
                                        std::int64_t since_ts,
                                        std::int64_t last_known_min_id,
                                        std::int64_t last_known_max_id,
                                        std::int64_t& max_date,
                                        std::int64_t& min_date);

private:
    const Config& config_;
    ProgressLogger logger_;
    void* client_ = nullptr;
    int extra_counter_ = 0;
    bool authorized_ = false;
    bool need_restart_ = false;
    bool shutdown_ = false;

    std::map<std::int64_t, UserInfo> user_cache_;
    std::map<std::int64_t, ChatInfo> chat_cache_;

    std::string next_extra();
    void send_json(const nlohmann::json& q);
    std::optional<nlohmann::json> receive(double timeout);

    void setup_proxy();
    void handle_auth_state(const nlohmann::json& state);
    void process_updates(const nlohmann::json& j);

    std::optional<nlohmann::json> request(const nlohmann::json& q, double timeout = 10.0);
    std::optional<nlohmann::json> wait_for_extra(const std::string& extra, double timeout = 30.0);
};
