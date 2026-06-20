#pragma once

#include "report.h"
#include <string>

class PdfGenerator {
public:
    static bool generate(const ReportData& data, const std::string& output_path,
                         const std::string& font_path);
};
