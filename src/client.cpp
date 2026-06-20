#include "client.h"
#include <iostream>
#include <chrono>
#include <thread>
#include <csignal>
#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <limits>

volatile std::sig_atomic_t shutdown_requested = 0;

static void handle_signal(int) {
    shutdown_requested = 1;
}

static std::string extract_username(const nlohmann::json& user) {
    std::string username = user.value("username", "");
    if (!username.empty()) return username;

    auto it = user.find("usernames");
    if (it == user.end() || !it->is_object()) return "";

    username = it->value("editable_username", "");
    if (!username.empty()) return username;

    auto active = it->find("active_usernames");
    if (active != it->end() && active->is_array()) {
        for (const auto& un : *active) {
            if (un.is_string()) {
                std::string s = un.get<std::string>();
                if (!s.empty()) return s;
            }
        }
    }
    return "";
}

static bool is_verbose() {
    const char* v = std::getenv("TGANALYSER_VERBOSE");
    if (!v) return false;
    std::string s(v);
    std::transform(s.begin(), s.end(), s.begin(), ::tolower);
    return s == "true" || s == "1" || s == "yes" || s == "on";
}

Client::Client(const Config& config) : config_(config), logger_(config.quiet) {}

Client::~Client() {
    shutdown();
}

bool Client::init() {
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    client_ = td_json_client_create();
    if (!client_) {
        std::cerr << "Failed to create TDLib client" << std::endl;
        return false;
    }

    td_json_client_execute(client_, nlohmann::json({
        {"@type", "setLogVerbosityLevel"},
        {"new_verbosity_level", is_verbose() ? 1 : 0}
    }).dump().c_str());

    setup_proxy();
    return true;
}

void Client::shutdown() {
    if (client_) {
        td_json_client_destroy(client_);
        client_ = nullptr;
    }
}

std::string Client::next_extra() {
    return "req_" + std::to_string(++extra_counter_);
}

void Client::send_json(const nlohmann::json& q) {
    if (!client_) return;
    std::string s = q.dump();
    td_json_client_send(client_, s.c_str());
}

std::optional<nlohmann::json> Client::receive(double timeout) {
    if (!client_) return std::nullopt;
    const char* raw = td_json_client_receive(client_, timeout);
    if (!raw) return std::nullopt;
    try {
        nlohmann::json j = nlohmann::json::parse(raw);
        process_updates(j);
        return j;
    } catch (const std::exception& e) {
        std::cerr << "Failed to parse TDLib response: " << e.what() << std::endl;
        return std::nullopt;
    }
}

static ChatInfo parse_chat_info(const nlohmann::json& chat) {
    ChatInfo info;
    info.id = chat.value("id", 0LL);
    info.title = chat.value("title", "");
    info.is_forum = chat.value("is_forum", false);

    if (chat.contains("type") && chat["type"].is_object()) {
        const auto& t = chat["type"];
        std::string ttype = t.value("@type", "");
        info.type = ttype;
        if (ttype == "chatTypeSupergroup") {
            info.supergroup_id = t.value("supergroup_id", 0LL);
            if (t.value("is_channel", false)) {
                info.type = "channel";
            } else {
                info.type = "supergroup";
            }
        } else if (ttype == "chatTypeBasicGroup") {
            info.type = "basic_group";
            info.basic_group_id = t.value("basic_group_id", 0LL);
        } else if (ttype == "chatTypePrivate") {
            info.type = "private";
        } else if (ttype == "chatTypeSecret") {
            info.type = "secret";
        }
    }
    return info;
}

void Client::process_updates(const nlohmann::json& j) {
    std::string type = j.value("@type", "");

    if (type == "updateNewChat") {
        chat_cache_[j["chat"]["id"].get<std::int64_t>()] = parse_chat_info(j["chat"]);
    } else if (type == "chat") {
        chat_cache_[j.value("id", 0LL)] = parse_chat_info(j);
    } else if (type == "updateUser") {
        const auto& user = j["user"];
        UserInfo info;
        info.id = user["id"].get<std::int64_t>();
        info.first_name = user.value("first_name", "");
        info.last_name = user.value("last_name", "");
        info.username = extract_username(user);
        std::string utype = user.value("@type", "");
        if (utype.empty() && user.contains("type")) {
            utype = user["type"].value("@type", "");
        }
        info.is_bot = (utype == "userTypeBot");
        info.is_deleted = (utype == "userTypeDeleted");
        user_cache_[info.id] = info;
    }
}

void Client::setup_proxy() {
    if (!client_) return;

    if (config_.proxy_enabled && config_.proxy) {
        const auto& p = *config_.proxy;
        nlohmann::json type;
        if (p.type == "socks5") {
            type = {{"@type", "proxyTypeSocks5"}, {"username", p.username}, {"password", p.password}};
        } else if (p.type == "http") {
            type = {{"@type", "proxyTypeHttp"}, {"username", p.username}, {"password", p.password}, {"http_only", true}};
        } else if (p.type == "mtproto") {
            type = {{"@type", "proxyTypeMtproto"}, {"secret", p.secret}};
        }
        if (!type.is_null()) {
            send_json({
                {"@type", "addProxy"},
                {"proxy", {{"@type", "proxy"}, {"server", p.server}, {"port", p.port}, {"type", type}}},
                {"enable", true}
            });
        }
    } else if (!config_.proxy_enabled) {
        send_json({{"@type", "disableProxy"}});
    }
}

void Client::handle_auth_state(const nlohmann::json& state) {
    std::string st = state.value("@type", "");

    if (st == "authorizationStateReady") {
        authorized_ = true;
    } else if (st == "authorizationStateClosed") {
        if (!shutdown_requested) need_restart_ = true;
    } else if (st == "authorizationStateWaitTdlibParameters") {
        send_json({
            {"@type", "setTdlibParameters"},
            {"@extra", next_extra()},
            {"database_directory", config_.tdlib_path},
            {"use_message_database", true},
            {"use_secret_chats", false},
            {"api_id", config_.api_id},
            {"api_hash", config_.api_hash},
            {"system_language_code", "en"},
            {"device_model", "Desktop"},
            {"application_version", config_.app_version}
        });
    } else if (st == "authorizationStateWaitEncryptionKey") {
        send_json({
            {"@type", "checkDatabaseEncryptionKey"},
            {"@extra", next_extra()},
            {"encryption_key", ""}
        });
    } else if (st == "authorizationStateWaitPhoneNumber") {
        send_json({
            {"@type", "setAuthenticationPhoneNumber"},
            {"@extra", next_extra()},
            {"phone_number", config_.phone}
        });
    } else if (st == "authorizationStateWaitCode") {
        std::cerr << "Enter auth code: " << std::flush;
        std::string code;
        std::getline(std::cin, code);
        send_json({
            {"@type", "checkAuthenticationCode"},
            {"@extra", next_extra()},
            {"code", code}
        });
    } else if (st == "authorizationStateWaitPassword") {
        std::cerr << "Enter 2FA password: " << std::flush;
        std::string password;
        std::getline(std::cin, password);
        send_json({
            {"@type", "checkAuthenticationPassword"},
            {"@extra", next_extra()},
            {"password", password}
        });
    } else if (st == "authorizationStateWaitEmailAddress") {
        std::cerr << "Enter email address: " << std::flush;
        std::string email;
        std::getline(std::cin, email);
        send_json({
            {"@type", "setAuthenticationEmailAddress"},
            {"@extra", next_extra()},
            {"email_address", email}
        });
    } else if (st == "authorizationStateWaitEmailCode") {
        std::cerr << "Enter email code: " << std::flush;
        std::string code;
        std::getline(std::cin, code);
        send_json({
            {"@type", "checkAuthenticationEmailCode"},
            {"@extra", next_extra()},
            {"code", {{"@type", "emailAddressAuthenticationCode"}, {"code", code}}}
        });
    } else if (st == "authorizationStateWaitRegistration") {
        std::cerr << "Enter first name: " << std::flush;
        std::string first;
        std::getline(std::cin, first);
        std::cerr << "Enter last name: " << std::flush;
        std::string last;
        std::getline(std::cin, last);
        send_json({
            {"@type", "registerUser"},
            {"@extra", next_extra()},
            {"first_name", first},
            {"last_name", last}
        });
    } else if (st == "authorizationStateWaitOtherDeviceConfirmation") {
        std::cerr << "Scan QR to log in: " << state.value("link", "") << std::endl;
    } else if (st == "authorizationStateWaitPremiumPurchase") {
        std::cerr << "Premium purchase required" << std::endl;
        shutdown_requested = 1;
    }
}

bool Client::authorize() {
    authorized_ = false;
    need_restart_ = false;

    while (!authorized_ && !shutdown_requested) {
        if (need_restart_) {
            td_json_client_destroy(client_);
            client_ = td_json_client_create();
            need_restart_ = false;
            setup_proxy();
        }

        auto j = receive(0.5);
        if (!j) continue;

        std::string type = j->value("@type", "");
        if (type == "updateAuthorizationState") {
            handle_auth_state((*j)["authorization_state"]);
        }
    }

    return authorized_;
}

std::optional<nlohmann::json> Client::request(const nlohmann::json& q, double timeout) {
    nlohmann::json query = q;
    std::string extra = next_extra();
    query["@extra"] = extra;
    send_json(query);
    return wait_for_extra(extra, timeout);
}

std::optional<nlohmann::json> Client::wait_for_extra(const std::string& extra, double timeout) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::duration<double>(timeout);

    while (std::chrono::steady_clock::now() < deadline && !shutdown_requested) {
        double remaining = std::chrono::duration<double>(deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0) break;
        double wait = std::min(remaining, 1.0);

        auto j = receive(wait);
        if (!j) continue;

        if (j->value("@extra", "") == extra) {
            return j;
        }
    }

    return std::nullopt;
}

std::vector<ChatInfo> Client::get_chats() {
    std::vector<ChatInfo> result;

    auto res = request({
        {"@type", "getChats"},
        {"limit", 200}
    }, 30.0);

    if (!res || res->value("@type", "") != "chats") {
        return result;
    }

    for (auto& cid : (*res)["chat_ids"]) {
        std::int64_t id = cid.get<std::int64_t>();
        auto info = get_chat(id);
        if (info) result.push_back(*info);
    }

    return result;
}

std::optional<ChatInfo> Client::get_chat(std::int64_t chat_id) {
    auto it = chat_cache_.find(chat_id);
    if (it != chat_cache_.end()) return it->second;

    auto res = request({
        {"@type", "getChat"},
        {"chat_id", chat_id}
    }, 30.0);

    if (!res || res->value("@type", "") != "chat") {
        return std::nullopt;
    }

    process_updates(*res);
    auto it2 = chat_cache_.find(chat_id);
    if (it2 != chat_cache_.end()) return it2->second;
    return std::nullopt;
}

void Client::seed_user_cache(const std::vector<Participant>& participants) {
    for (const auto& p : participants) {
        UserInfo info;
        info.id = p.user_id;
        info.is_bot = p.is_bot;
        info.is_deleted = p.is_deleted;
        info.first_name = p.first_name;
        info.last_name = p.last_name;
        info.username = p.username;
        user_cache_[info.id] = info;
    }
    std::cout << "[members] Seeded user cache with " << participants.size() << " known participants" << std::endl;
}

std::optional<UserInfo> Client::get_user(std::int64_t user_id) {
    auto it = user_cache_.find(user_id);
    if (it != user_cache_.end()) return it->second;

    auto res = request({
        {"@type", "getUser"},
        {"user_id", user_id}
    }, 30.0);

    if (!res || res->value("@type", "") != "user") {
        return std::nullopt;
    }

    process_updates(*res);
    auto it2 = user_cache_.find(user_id);
    if (it2 != user_cache_.end()) return it2->second;
    return std::nullopt;
}

std::vector<Participant> Client::get_supergroup_members(std::int64_t supergroup_id, std::int64_t chat_id) {
    std::vector<Participant> result;
    int offset = 0;
    const int limit = 200;

    logger_.log("Загрузка участников чата...");

    while (!shutdown_requested) {
        auto res = request({
            {"@type", "getSupergroupMembers"},
            {"supergroup_id", supergroup_id},
            {"filter", {{"@type", "supergroupMembersFilterRecent"}}},
            {"offset", offset},
            {"limit", limit}
        }, 60.0);

        if (!res) {
            std::cerr << "[members] getSupergroupMembers request timed out" << std::endl;
            break;
        }

        if (res->value("@type", "") == "error") {
            std::cerr << "[members] getSupergroupMembers error: "
                      << res->value("message", "") << " (code "
                      << res->value("code", 0) << ")" << std::endl;
            break;
        }

        if (res->value("@type", "") != "chatMembers") {
            std::cerr << "[members] unexpected response type: " << res->value("@type", "") << std::endl;
            break;
        }

        auto& members = (*res)["members"];
        if (members.empty()) break;
        logger_.progress("Загружено " + std::to_string(result.size() + members.size()) + " участников");

        for (auto& member : members) {
            auto& mid = member["member_id"];
            std::string mid_type = mid.value("@type", "");
            if (mid_type != "messageSenderUser") {
                std::cout << "[members] skipping member_id type: " << mid_type << std::endl;
                continue;
            }

            std::int64_t user_id = mid["user_id"].get<std::int64_t>();
            auto user = get_user(user_id);
            if (!user) {
                std::cerr << "[members] cannot get user " << user_id << std::endl;
                continue;
            }

            Participant p;
            p.user_id = user_id;
            p.chat_id = chat_id;
            p.is_bot = user->is_bot;
            p.is_deleted = user->is_deleted;
            p.first_name = user->first_name;
            p.last_name = user->last_name;
            p.username = user->username;
            if (member.contains("joined_chat_date")) {
                p.joined_date = member["joined_chat_date"].get<std::int64_t>();
            }
            result.push_back(p);
        }

        if (members.size() < static_cast<std::size_t>(limit)) break;
        offset += limit;
    }

    logger_.log("Загрузка участников завершена: " + std::to_string(result.size()));
    return result;
}

std::vector<Participant> Client::get_basic_group_members(std::int64_t basic_group_id, std::int64_t chat_id) {
    std::vector<Participant> result;

    logger_.log("Загрузка участников чата...");

    auto res = request({
        {"@type", "getBasicGroupFullInfo"},
        {"basic_group_id", basic_group_id}
    }, 60.0);

    if (!res) {
        std::cerr << "[members] getBasicGroupFullInfo request timed out" << std::endl;
        return result;
    }

    if (res->value("@type", "") == "error") {
        std::cerr << "[members] getBasicGroupFullInfo error: "
                  << res->value("message", "") << " (code "
                  << res->value("code", 0) << ")" << std::endl;
        return result;
    }

    if (res->value("@type", "") != "basicGroupFullInfo") {
        std::cerr << "[members] unexpected response type: " << res->value("@type", "") << std::endl;
        return result;
    }

    auto& members = (*res)["members"];
    logger_.progress("Загружено " + std::to_string(members.size()) + " участников");

    for (auto& member : members) {
        auto& mid = member["member_id"];
        if (mid.value("@type", "") != "messageSenderUser") continue;

        std::int64_t user_id = mid["user_id"].get<std::int64_t>();
        auto user = get_user(user_id);
        if (!user) continue;

        Participant p;
        p.user_id = user_id;
        p.chat_id = chat_id;
        p.is_bot = user->is_bot;
        p.is_deleted = user->is_deleted;
        p.first_name = user->first_name;
        p.last_name = user->last_name;
        p.username = user->username;
        if (member.contains("joined_chat_date")) {
            p.joined_date = member["joined_chat_date"].get<std::int64_t>();
        }
        result.push_back(p);
    }

    logger_.log("Загрузка участников завершена: " + std::to_string(result.size()));
    return result;
}

std::vector<std::int64_t> Client::get_forum_topics(std::int64_t chat_id) {
    std::vector<std::int64_t> result;
    int offset = 0;
    const int limit = 100;

    while (!shutdown_requested) {
        auto res = request({
            {"@type", "getForumTopics"},
            {"chat_id", chat_id},
            {"offset", offset},
            {"limit", limit}
        }, 60.0);

        if (!res || res->value("@type", "") != "forumTopics") {
            break;
        }

        auto& topics = (*res)["topics"];
        if (topics.empty()) break;

        for (auto& topic : topics) {
            std::int64_t thread_id = topic["message_thread_id"].get<std::int64_t>();
            if (thread_id) result.push_back(thread_id);
        }

        if (topics.size() < static_cast<std::size_t>(limit)) break;
        offset += limit;
    }

    return result;
}

static Message parse_message(std::int64_t chat_id, std::int64_t message_thread_id,
                             const nlohmann::json& msg) {
    Message m;
    m.chat_id = chat_id;
    m.message_id = msg["id"].get<std::int64_t>();
    m.message_thread_id = message_thread_id;
    m.date = msg["date"].get<std::int64_t>();

    auto& sender = msg["sender_id"];
    if (sender.value("@type", "") == "messageSenderUser") {
        m.sender_user_id = sender["user_id"].get<std::int64_t>();
    }

    auto& content = msg["content"];
    m.media_type = content.value("@type", "");
    return m;
}

std::vector<Message> Client::fetch_messages(std::int64_t chat_id,
                                            std::int64_t message_thread_id,
                                            std::int64_t since_ts,
                                            std::int64_t last_known_min_id,
                                            std::int64_t last_known_max_id,
                                            std::int64_t& max_date,
                                            std::int64_t& min_date) {
    std::vector<Message> result;
    max_date = 0;
    min_date = std::numeric_limits<std::int64_t>::max();

    logger_.log("Выгрузка сообщений за период...");
    std::size_t last_logged_count = 0;

    auto log_progress = [&]() {
        if (result.size() >= last_logged_count + 100) {
            last_logged_count = result.size();
            logger_.progress("Выгружено " + std::to_string(last_logged_count) + " сообщений");
        }
    };

    auto fetch_batch = [&](std::int64_t from_message_id) -> std::optional<nlohmann::json> {
        nlohmann::json query = {
            {"@type", "searchChatMessages"},
            {"chat_id", chat_id},
            {"from_message_id", from_message_id},
            {"limit", 100},
            {"offset", 0}
        };
        if (message_thread_id != 0) {
            query["message_thread_id"] = message_thread_id;
        }
        return request(query, 60.0);
    };

    auto process_batch = [&](const nlohmann::json& messages,
                             std::int64_t from_message_id,
                             bool forward,
                             bool& should_stop) -> std::int64_t {
        should_stop = false;
        std::int64_t next_from_message_id = from_message_id;
        for (auto& msg : messages) {
            std::int64_t msg_id = msg["id"].get<std::int64_t>();
            std::int64_t msg_date = msg["date"].get<std::int64_t>();

            if (msg_date > max_date) max_date = msg_date;
            if (msg_date < min_date) min_date = msg_date;
            next_from_message_id = msg_id;

            if (forward) {
                if (last_known_max_id > 0 && msg_id <= last_known_max_id) {
                    should_stop = true;
                    continue;
                }
            } else {
                if (last_known_min_id > 0 && msg_id >= last_known_min_id) {
                    continue;
                }
                if (msg_date < since_ts) {
                    continue;
                }
            }

            result.push_back(parse_message(chat_id, message_thread_id, msg));
        }
        return next_from_message_id;
    };

    // Forward pass: newer messages than what we already have.
    if (last_known_max_id > 0) {
        std::int64_t from_message_id = 0;
        while (!shutdown_requested) {
            auto res = fetch_batch(from_message_id);
            if (!res) break;
            if (res->value("@type", "") == "error") {
                std::cerr << "searchChatMessages error: "
                          << (*res).value("message", "") << " (code "
                          << (*res).value("code", 0) << ")" << std::endl;
                break;
            }

            auto& messages = (*res)["messages"];
            if (messages.empty()) break;

            bool stop = false;
            from_message_id = process_batch(messages, from_message_id, true, stop);
            log_progress();
            if (stop) break;
            if (messages.size() < 100) break;
        }
    }

    // Backward pass: older messages when the requested window extends before
    // the known range, or when there is no known range at all.
    if (last_known_min_id > 0 || last_known_max_id == 0) {
        std::int64_t anchor = last_known_min_id > 0 ? last_known_min_id : 0;
        std::int64_t from_message_id = anchor;
        bool first_batch = true;
        while (!shutdown_requested) {
            auto res = fetch_batch(from_message_id);
            if (!res) break;
            if (res->value("@type", "") == "error") {
                std::cerr << "searchChatMessages error: "
                          << (*res).value("message", "") << " (code "
                          << (*res).value("code", 0) << ")" << std::endl;
                break;
            }

            auto& messages = (*res)["messages"];
            if (messages.empty()) break;

            bool stop = false;
            from_message_id = process_batch(messages, from_message_id, false, stop);
            log_progress();

            if (messages.size() < 100) break;
            if (min_date < since_ts) break;

            // Safety: if the anchor somehow returns the same batch, stop.
            if (first_batch && messages.size() == 100) {
                first_batch = false;
            }
        }
    }

    logger_.log("Выгрузка сообщений завершена: " + std::to_string(result.size()));
    return result;
}
