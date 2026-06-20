#include "app.h"
#include "client.h"
#include "config.h"
#include "db.h"
#include "report.h"
#include "pdf_generator.h"
#include "path_utils.h"
#include "uuidv7.h"
#include <iostream>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <cstdlib>
#include <algorithm>

Options parse_args(int argc, char* argv[]) {
    Options opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            opts.mode = "help";
        } else if (arg == "--mode") {
            if (++i >= argc) { std::cerr << "Error: --mode requires a value" << std::endl; std::exit(1); }
            opts.mode = argv[i];
        } else if (arg == "--chat-id") {
            if (++i >= argc) { std::cerr << "Error: --chat-id requires a value" << std::endl; std::exit(1); }
            opts.chat_id = std::stoll(argv[i]);
        } else if (arg == "--days") {
            if (++i >= argc) { std::cerr << "Error: --days requires a value" << std::endl; std::exit(1); }
            opts.days = std::stoi(argv[i]);
        } else if (arg == "--config") {
            if (++i >= argc) { std::cerr << "Error: --config requires a value" << std::endl; std::exit(1); }
            opts.config_path = argv[i];
        } else if (arg == "--tdlib") {
            if (++i >= argc) { std::cerr << "Error: --tdlib requires a value" << std::endl; std::exit(1); }
            opts.tdlib_path = argv[i];
        } else if (arg == "--output") {
            if (++i >= argc) { std::cerr << "Error: --output requires a value" << std::endl; std::exit(1); }
            opts.output_dir = argv[i];
        } else if (arg == "--force-update") {
            opts.force_update = true;
        } else if (arg == "--no-pdf") {
            opts.no_pdf = true;
        } else if (arg == "--quiet" || arg == "-q") {
            opts.quiet = true;
        } else {
            std::cerr << "Unknown option: " << arg << std::endl;
            std::exit(1);
        }
    }
    return opts;
}

App::App(const Options& opts) : opts_(opts) {}

int App::run() {
    if (opts_.mode == "help") {
        print_usage("tganalyser");
        return 0;
    }
    if (opts_.mode == "members") return run_members();
    std::cerr << "Unknown mode: " << opts_.mode << std::endl;
    return 1;
}

void App::print_usage(const char* argv0) {
    std::cerr << "Usage: " << argv0 << " [options]" << std::endl;
    std::cerr << std::endl;
    std::cerr << "Options:" << std::endl;
    std::cerr << "  --mode MODE        Mode: members (default: members)" << std::endl;
    std::cerr << "  --chat-id ID       Chat/supergroup ID to analyze" << std::endl;
    std::cerr << "  --days N           Analysis period in days (default: 30)" << std::endl;
    std::cerr << "  --config FILE      Path to config.json (default: config.json)" << std::endl;
    std::cerr << "  --tdlib DIR        TDLib database directory (default: tdlib)" << std::endl;
    std::cerr << "  --output DIR       Directory for report (default: current directory)" << std::endl;
    std::cerr << "  --force-update     Refresh all user profiles from Telegram" << std::endl;
    std::cerr << "  --no-pdf           Do not generate PDF report" << std::endl;
    std::cerr << "  --quiet, -q        Suppress progress output" << std::endl;
    std::cerr << "  -h, --help         Show this help" << std::endl;
}

int App::run_members() {
    Config config = Config::load(opts_.config_path);
    config.quiet = opts_.quiet;
    if (!opts_.tdlib_path.empty()) config.tdlib_path = opts_.tdlib_path;

    if (!config.database) {
        std::cerr << "Error: database configuration is required" << std::endl;
        return 1;
    }

    Db db;
    if (!db.connect(*config.database)) {
        std::cerr << "Error: failed to connect to database" << std::endl;
        return 1;
    }
    if (!db.migrate("migrations")) {
        std::cerr << "Error: failed to apply migrations" << std::endl;
        return 1;
    }

    Client client(config);
    if (!client.init()) {
        std::cerr << "Error: failed to create TDLib client" << std::endl;
        return 1;
    }

    if (!client.authorize()) {
        std::cerr << "Error: authorization failed" << std::endl;
        return 1;
    }

    if (opts_.chat_id == 0) {
        auto chats = client.get_chats();
        std::cout << "Available chats:" << std::endl;
        std::cout << std::left << std::setw(30) << "ID"
                  << " | " << std::setw(12) << "Type"
                  << " | " << "Title" << std::endl;
        std::cout << std::string(80, '-') << std::endl;
        for (const auto& chat : chats) {
            std::cout << std::left << std::setw(30) << chat.id
                      << " | " << std::setw(12) << chat.type
                      << " | " << chat.title << std::endl;
        }
        return 0;
    }

    auto chat_opt = client.get_chat(opts_.chat_id);
    if (!chat_opt) {
        std::cerr << "Error: cannot get chat " << opts_.chat_id << std::endl;
        return 1;
    }

    const auto& chat = *chat_opt;
    db.upsert_chat(chat.id, chat.title, chat.type, chat.is_forum);

    std::cout << "Analyzing chat: " << chat.title << " (" << chat.id << ")" << std::endl;

    std::cout << "Chat type: " << chat.type
              << ", supergroup_id: " << chat.supergroup_id
              << ", basic_group_id: " << chat.basic_group_id
              << ", is_forum: " << chat.is_forum << std::endl;

    if (!opts_.force_update) {
        auto known_participants = db.fetch_participants(chat.id);
        client.seed_user_cache(known_participants);
    } else {
        std::cout << "Force update enabled: skipping user cache" << std::endl;
    }

    std::vector<Participant> participants;
    if (chat.type == "supergroup" && chat.supergroup_id != 0) {
        participants = client.get_supergroup_members(chat.supergroup_id, chat.id);
    } else if (chat.type == "basic_group" && chat.basic_group_id != 0) {
        participants = client.get_basic_group_members(chat.basic_group_id, chat.id);
    } else {
        std::cerr << "Error: chat type '" << chat.type << "' is not supported for member analysis" << std::endl;
        return 1;
    }

    if (participants.empty()) {
        std::cerr << "Warning: no participants fetched. Aborting analysis." << std::endl;
        return 1;
    }

    if (!db.upsert_participants(participants)) {
        std::cerr << "Error: failed to save participants" << std::endl;
        return 1;
    }

    std::vector<std::int64_t> current_user_ids;
    current_user_ids.reserve(participants.size());
    for (const auto& p : participants) current_user_ids.push_back(p.user_id);
    db.mark_left_participants(chat.id, current_user_ids);

    std::vector<std::int64_t> thread_ids = {0};
    if (chat.is_forum) {
        auto topics = client.get_forum_topics(chat.id);
        thread_ids.insert(thread_ids.end(), topics.begin(), topics.end());
        std::cout << "Found " << topics.size() << " forum topics" << std::endl;
    }

    auto now_ts = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::int64_t since_ts = now_ts - static_cast<std::int64_t>(opts_.days) * 86400;

    int total_messages = 0;

    for (std::int64_t thread_id : thread_ids) {
        auto state = db.get_fetch_state(chat.id, thread_id);

        std::int64_t last_known_min_id = 0;
        std::int64_t last_known_max_id = 0;
        if (state.exists) {
            last_known_max_id = state.max_message_id;
            if (since_ts < state.min_date) {
                last_known_min_id = state.min_message_id;
                std::cout << "Thread " << thread_id << ": extending backward from message " << last_known_min_id << std::endl;
            } else {
                std::cout << "Thread " << thread_id << ": resuming from message " << last_known_max_id << std::endl;
            }
        }

        std::int64_t max_date = 0, min_date = 0;
        auto messages = client.fetch_messages(chat.id, thread_id, since_ts, last_known_min_id, last_known_max_id, max_date, min_date);

        bool saved = true;
        if (!messages.empty()) {
            std::vector<Message> msgs;
            msgs.reserve(messages.size());
            for (const auto& m : messages) {
                Message dbm = m;
                dbm.id = generate_uuidv7();
                msgs.push_back(dbm);
            }
            saved = db.upsert_messages(msgs);
            if (!saved) {
                std::cerr << "Error: failed to save messages for thread " << thread_id << std::endl;
            }
        }

        if (saved) {
            FetchState new_state;
            new_state.chat_id = chat.id;
            new_state.message_thread_id = thread_id;

            if (!messages.empty()) {
                // searchChatMessages returns messages from newest to oldest
                new_state.min_message_id = state.exists ? std::min(state.min_message_id, messages.back().message_id) : messages.back().message_id;
                new_state.max_message_id = state.exists ? std::max(state.max_message_id, messages.front().message_id) : messages.front().message_id;
                new_state.min_date = state.exists ? std::min(state.min_date, min_date) : min_date;
                new_state.max_date = state.exists ? std::max(state.max_date, max_date) : max_date;
                new_state.message_count = state.exists ? state.message_count + static_cast<int>(messages.size()) : static_cast<int>(messages.size());
            } else if (state.exists) {
                new_state = state;
            }

            db.update_fetch_state(new_state);
        }

        total_messages += messages.size();
        std::cout << "Thread " << thread_id << ": fetched " << messages.size() << " messages" << std::endl;
    }

    std::cout << "Total messages fetched: " << total_messages << std::endl;

    auto analyzed = db.analyze_participants(chat.id, since_ts);
    auto report_data = ReportGenerator::categorize(chat.id, chat.title, since_ts, now_ts, opts_.days, analyzed);

    std::string output_dir = opts_.output_dir.empty() ? "." : opts_.output_dir;
    std::ostringstream filename;
    filename << output_dir << "/report_" << chat.id << "_" << now_ts << ".md";

    std::string md = ReportGenerator::generate_markdown(report_data);
    if (!ReportGenerator::write_to_file(filename.str(), md)) {
        std::cerr << "Error: failed to write report" << std::endl;
        return 1;
    }

    std::cout << "Report saved to: " << filename.str() << std::endl;

    if (!opts_.no_pdf) {
        std::string resolved_font = resolve_path(config.font_path);
        std::string pdf_path = output_dir + "/report_" + std::to_string(chat.id) + "_" + std::to_string(now_ts) + ".pdf";

        if (PdfGenerator::generate(report_data, pdf_path, resolved_font)) {
            std::cout << "PDF saved to: " << pdf_path << std::endl;
        } else {
            std::cerr << "Warning: failed to generate PDF" << std::endl;
        }
    }

    client.shutdown();
    return 0;
}
