#pragma once

#include "db.h"
#include <cstdint>
#include <string>
#include <vector>

enum class ParticipantCategory {
    Bot,
    Silent,
    Inactive,
    LowActivity,
    Active
};

struct CategorizedParticipant : Participant {
    ParticipantCategory category;
};

struct ReportData {
    std::int64_t chat_id = 0;
    std::string chat_title;
    std::int64_t since_ts = 0;
    std::int64_t until_ts = 0;
    int days = 0;
    std::vector<CategorizedParticipant> participants;
    int total_messages = 0;
};

class ReportGenerator {
public:
    static ReportData categorize(std::int64_t chat_id,
                                  const std::string& chat_title,
                                  std::int64_t since_ts,
                                  std::int64_t until_ts,
                                  int days,
                                  const std::vector<Participant>& participants);

    static std::string generate_markdown(const ReportData& data);
    static bool write_to_file(const std::string& path, const std::string& content);
    static std::string escape_md(const std::string& s);
    static std::string category_name(ParticipantCategory cat);

private:
    static std::string format_timestamp(std::int64_t ts);
};
