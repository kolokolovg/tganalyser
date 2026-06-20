#include "report.h"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <ctime>

static std::string format_time(std::int64_t timestamp) {
    if (!timestamp) return "—";
    std::time_t t = static_cast<std::time_t>(timestamp);
    struct tm lt;
    localtime_r(&t, &lt);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %z", &lt);
    return std::string(buf);
}

std::string ReportGenerator::format_timestamp(std::int64_t ts) {
    return format_time(ts);
}

std::string ReportGenerator::escape_md(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\\' || c == '`' || c == '*' || c == '_' || c == '{' || c == '}' ||
            c == '[' || c == ']' || c == '(' || c == ')' || c == '#' || c == '+' ||
            c == '-' || c == '.' || c == '!' || c == '|') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

std::string ReportGenerator::category_name(ParticipantCategory cat) {
    switch (cat) {
        case ParticipantCategory::Bot: return "Боты";
        case ParticipantCategory::Silent: return "Молчуны (0 сообщений)";
        case ParticipantCategory::Inactive: return "Неактивные (старше периода)";
        case ParticipantCategory::LowActivity: return "Низкая активность (<10 сообщений)";
        case ParticipantCategory::Active: return "Активные";
    }
    return "Неизвестно";
}

ReportData ReportGenerator::categorize(std::int64_t chat_id,
                                        const std::string& chat_title,
                                        std::int64_t since_ts,
                                        std::int64_t until_ts,
                                        int days,
                                        const std::vector<Participant>& participants) {
    ReportData data;
    data.chat_id = chat_id;
    data.chat_title = chat_title;
    data.since_ts = since_ts;
    data.until_ts = until_ts;
    data.days = days;

    for (const auto& p : participants) {
        CategorizedParticipant cp;
        static_cast<Participant&>(cp) = p;

        if (p.is_bot) {
            cp.category = ParticipantCategory::Bot;
        } else if (p.message_count == 0) {
            cp.category = ParticipantCategory::Silent;
        } else if (p.last_message_date > 0 && p.last_message_date < since_ts) {
            cp.category = ParticipantCategory::Inactive;
        } else if (p.message_count < 10) {
            cp.category = ParticipantCategory::LowActivity;
        } else {
            cp.category = ParticipantCategory::Active;
        }

        data.total_messages += p.message_count;
        data.participants.push_back(cp);
    }

    return data;
}

static std::string participant_row(const CategorizedParticipant& p) {
    std::ostringstream oss;
    std::string name = p.first_name;
    if (!p.last_name.empty()) name += " " + p.last_name;
    if (name.empty()) name = "—";

    oss << "| " << p.user_id
        << " | " << ReportGenerator::escape_md(name)
        << " | @" << ReportGenerator::escape_md(p.username)
        << " | " << p.message_count
        << " | " << format_time(p.last_message_date) << " |\n";
    return oss.str();
}

std::string ReportGenerator::generate_markdown(const ReportData& data) {
    std::ostringstream md;

    md << "# Отчёт по чату: " << escape_md(data.chat_title) << "\n\n";
    md << "- **ID чата:** " << data.chat_id << "\n";
    md << "- **Период выборки:** " << format_timestamp(data.since_ts)
       << " — " << format_timestamp(data.until_ts) << "\n";
    md << "- **Дней в периоде:** " << data.days << "\n";
    md << "- **Всего участников:** " << data.participants.size() << "\n";
    md << "- **Сообщений за период:** " << data.total_messages << "\n\n";

    std::map<ParticipantCategory, int> counts;
    for (const auto& p : data.participants) {
        counts[p.category]++;
    }

    auto by_activity = [](const CategorizedParticipant& a, const CategorizedParticipant& b) {
        if (a.message_count != b.message_count) return a.message_count > b.message_count;
        return a.last_message_date > b.last_message_date;
    };

    // Helper: print a category table
    auto print_category_table = [&](ParticipantCategory cat) {
        auto count = counts[cat];
        if (count == 0) return;

        std::vector<CategorizedParticipant> cat_participants;
        cat_participants.reserve(count);
        for (const auto& p : data.participants) {
            if (p.category == cat) cat_participants.push_back(p);
        }
        if (cat != ParticipantCategory::Silent) {
            std::sort(cat_participants.begin(), cat_participants.end(), by_activity);
        }

        md << "## " << category_name(cat) << " (" << count << ")\n\n";
        md << "| ID | Имя | Username | Сообщений | Последнее сообщение |\n";
        md << "|----|-----|----------|-----------|---------------------|\n";

        for (const auto& p : cat_participants) {
            md << participant_row(p);
        }
        md << "\n";
    };

    // Top active users
    print_category_table(ParticipantCategory::Active);

    // Low activity
    print_category_table(ParticipantCategory::LowActivity);

    // Inactive
    print_category_table(ParticipantCategory::Inactive);

    // Silent
    print_category_table(ParticipantCategory::Silent);

    // Bots
    print_category_table(ParticipantCategory::Bot);

    // Statistics table
    md << "## Статистика по категориям\n\n";
    md << "| Категория | Количество |\n";
    md << "|-----------|------------|\n";

    for (auto cat : {ParticipantCategory::Active, ParticipantCategory::LowActivity,
                     ParticipantCategory::Inactive, ParticipantCategory::Silent,
                     ParticipantCategory::Bot}) {
        md << "| " << category_name(cat) << " | " << counts[cat] << " |\n";
    }
    md << "\n";

    return md.str();
}

bool ReportGenerator::write_to_file(const std::string& path, const std::string& content) {
    std::ofstream f(path);
    if (!f.is_open()) {
        std::cerr << "Cannot write report to " << path << std::endl;
        return false;
    }
    f << content;
    return f.good();
}
