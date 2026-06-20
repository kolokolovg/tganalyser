#include "pdf_generator.h"
#include "hpdf.h"
#include <iostream>
#include <iomanip>
#include <map>
#include <sstream>
#include <ctime>
#include <algorithm>

namespace {

static void error_handler(HPDF_STATUS error_no, HPDF_STATUS detail_no, void* user_data) {
    (void)user_data;
    std::cerr << "libharu error: " << error_no << ", detail: " << detail_no << std::endl;
}

static std::string format_pdf_time(std::int64_t ts) {
    if (!ts) return "—";
    std::time_t t = static_cast<std::time_t>(ts);
    struct tm lt;
    localtime_r(&t, &lt);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &lt);
    return std::string(buf);
}

static std::string participant_name(const CategorizedParticipant& p) {
    std::string name = p.first_name;
    if (!p.last_name.empty()) {
        if (!name.empty()) name += " ";
        name += p.last_name;
    }
    if (name.empty()) name = "—";
    return name;
}

class PdfDoc {
public:
    explicit PdfDoc(const std::string& font_path) : font_path_(font_path) {}

    bool init() {
        pdf_ = HPDF_New(error_handler, nullptr);
        if (!pdf_) {
            std::cerr << "Cannot create PDF document" << std::endl;
            return false;
        }

        HPDF_UseUTFEncodings(pdf_);

        if (!font_path_.empty()) {
            const char* font_name = HPDF_LoadTTFontFromFile(pdf_, font_path_.c_str(), HPDF_TRUE);
            if (!font_name) {
                std::cerr << "Cannot load font: " << font_path_ << std::endl;
                return false;
            }
            font_ = HPDF_GetFont(pdf_, font_name, "UTF-8");
        } else {
            font_ = HPDF_GetFont(pdf_, "Helvetica", nullptr);
        }

        if (!font_) {
            std::cerr << "Cannot get PDF font" << std::endl;
            return false;
        }

        return true;
    }

    ~PdfDoc() {
        if (pdf_) HPDF_Free(pdf_);
    }

    bool new_page() {
        page_ = HPDF_AddPage(pdf_);
        if (!page_) return false;
        HPDF_Page_SetSize(page_, HPDF_PAGE_SIZE_A4, HPDF_PAGE_PORTRAIT);
        width_ = HPDF_Page_GetWidth(page_);
        height_ = HPDF_Page_GetHeight(page_);
        y_ = height_ - margin_top_;
        return true;
    }

    void draw_text(float x, float y, float size, const std::string& text) {
        if (!page_ || !font_) return;
        HPDF_Page_BeginText(page_);
        HPDF_Page_SetFontAndSize(page_, font_, size);
        HPDF_Page_TextOut(page_, x, y, text.c_str());
        HPDF_Page_EndText(page_);
    }

    void draw_text_right(float x, float y, float size, const std::string& text) {
        if (!page_ || !font_) return;
        HPDF_Page_BeginText(page_);
        HPDF_Page_SetFontAndSize(page_, font_, size);
        float tw = HPDF_Page_TextWidth(page_, text.c_str());
        HPDF_Page_TextOut(page_, x - tw, y, text.c_str());
        HPDF_Page_EndText(page_);
    }

    void draw_line(float x1, float y1, float x2, float y2) {
        if (!page_) return;
        HPDF_Page_MoveTo(page_, x1, y1);
        HPDF_Page_LineTo(page_, x2, y2);
        HPDF_Page_Stroke(page_);
    }

    void set_fill_color(float r, float g, float b) {
        if (!page_) return;
        HPDF_Page_SetRGBFill(page_, r, g, b);
    }

    void set_stroke_color(float r, float g, float b) {
        if (!page_) return;
        HPDF_Page_SetRGBStroke(page_, r, g, b);
    }

    void fill_rect(float x, float y, float w, float h) {
        if (!page_) return;
        HPDF_Page_Rectangle(page_, x, y, w, h);
        HPDF_Page_Fill(page_);
    }

    float text_width(float size, const std::string& text) {
        if (!page_ || !font_) return 0;
        HPDF_Page_SetFontAndSize(page_, font_, size);
        return HPDF_Page_TextWidth(page_, text.c_str());
    }

    float font_ascent(float size) const {
        if (!font_) return size * 0.8f;
        return HPDF_Font_GetAscent(font_) * size / 1000.0f;
    }

    float font_descent(float size) const {
        if (!font_) return -size * 0.2f;
        return HPDF_Font_GetDescent(font_) * size / 1000.0f;
    }

    bool save(const std::string& path) {
        return HPDF_SaveToFile(pdf_, path.c_str()) == HPDF_OK;
    }

    void advance(float dy) {
        y_ -= dy;
        if (y_ < margin_bottom_) {
            new_page();
        }
    }

    float page_width() const { return width_; }
    float page_height() const { return height_; }
    float y() const { return y_; }
    void set_y(float y) { y_ = y; }
    float margin_left() const { return margin_left_; }
    float margin_right() const { return margin_right_; }
    float margin_bottom() const { return margin_bottom_; }

private:
    std::string font_path_;
    HPDF_Doc pdf_ = nullptr;
    HPDF_Font font_ = nullptr;
    HPDF_Page page_ = nullptr;
    float width_ = 595;
    float height_ = 842;
    float y_ = 0;
    static constexpr float margin_top_ = 50;
    static constexpr float margin_bottom_ = 50;
    static constexpr float margin_left_ = 50;
    static constexpr float margin_right_ = 50;
};

static std::size_t utf8_next_char(const std::string& s, std::size_t pos) {
    if (pos >= s.size()) return pos;
    unsigned char c = static_cast<unsigned char>(s[pos]);
    std::size_t len = 1;
    if ((c & 0x80) == 0) len = 1;
    else if ((c & 0xe0) == 0xc0) len = 2;
    else if ((c & 0xf0) == 0xe0) len = 3;
    else if ((c & 0xf8) == 0xf0) len = 4;
    return pos + len;
}

static std::string truncate_text_to_width(PdfDoc& doc, const std::string& text,
                                          float font_size, float max_width) {
    if (text.empty()) return text;
    if (doc.text_width(font_size, text) <= max_width) return text;

    std::string result;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t next = utf8_next_char(text, pos);
        if (next == pos) break;
        std::string candidate = text.substr(0, next);
        if (doc.text_width(font_size, candidate + "...") > max_width) {
            break;
        }
        result = std::move(candidate);
        pos = next;
    }

    if (result.empty()) {
        return text.substr(0, utf8_next_char(text, 0));
    }
    return result + "...";
}

struct Column {
    std::string header;
    float width;
    bool right_align = false;
};

static void draw_table_header(PdfDoc& doc, const std::vector<Column>& cols, float y_top,
                              float font_size, float padding) {
    const float ascent = doc.font_ascent(font_size);
    const float descent = doc.font_descent(font_size);
    const float row_height = ascent - descent + 2 * padding;
    const float baseline = y_top - padding - ascent;

    // Header background
    doc.set_fill_color(0.9f, 0.9f, 0.9f);
    doc.fill_rect(doc.margin_left(), y_top - row_height,
                  doc.page_width() - doc.margin_left() - doc.margin_right(), row_height);
    doc.set_fill_color(0.0f, 0.0f, 0.0f);

    // Header borders
    doc.draw_line(doc.margin_left(), y_top,
                  doc.page_width() - doc.margin_right(), y_top);
    doc.draw_line(doc.margin_left(), y_top - row_height,
                  doc.page_width() - doc.margin_right(), y_top - row_height);

    float x = doc.margin_left();
    for (const auto& col : cols) {
        if (col.right_align) {
            doc.draw_text_right(x + col.width - padding, baseline, font_size, col.header);
        } else {
            doc.draw_text(x + padding, baseline, font_size, col.header);
        }
        x += col.width;
    }
}

static void draw_table_row(PdfDoc& doc, const std::vector<std::string>& cells,
                           const std::vector<Column>& cols, float y_top,
                           float font_size, float padding) {
    const float ascent = doc.font_ascent(font_size);
    const float baseline = y_top - padding - ascent;
    float x = doc.margin_left();

    for (std::size_t i = 0; i < cells.size() && i < cols.size(); ++i) {
        if (cols[i].right_align) {
            doc.draw_text_right(x + cols[i].width - padding, baseline, font_size, cells[i]);
        } else {
            doc.draw_text(x + padding, baseline, font_size, cells[i]);
        }
        x += cols[i].width;
    }
}

static void draw_table_vertical_lines(PdfDoc& doc, const std::vector<Column>& cols,
                                      float y_top, float y_bottom) {
    float x = doc.margin_left();
    for (const auto& col : cols) {
        doc.draw_line(x, y_top, x, y_bottom);
        x += col.width;
    }
    // right border of the last column
    doc.draw_line(x, y_top, x, y_bottom);
}

static void finish_table_page(PdfDoc& doc, const std::vector<Column>& cols,
                              float y_top, float y_bottom) {
    doc.draw_line(doc.margin_left(), y_bottom,
                  doc.page_width() - doc.margin_right(), y_bottom);
    draw_table_vertical_lines(doc, cols, y_top, y_bottom);
}

static void print_category_table(PdfDoc& doc, const std::string& title,
                                 const std::vector<CategorizedParticipant>& list,
                                 const std::vector<Column>& cols) {
    const float font_size = 9;
    const float padding = 3;
    const float row_height = doc.font_ascent(font_size) - doc.font_descent(font_size) + 2 * padding;
    const float section_gap = 16;

    doc.advance(section_gap);
    doc.draw_text(doc.margin_left(), doc.y(), 12, title);
    doc.advance(row_height);

    float page_top = doc.y();
    draw_table_header(doc, cols, page_top, font_size, padding);
    float next_row_top = page_top - row_height;
    float table_bottom = next_row_top; // default for empty table

    for (const auto& p : list) {
        if (next_row_top - row_height < doc.margin_bottom()) {
            // Finish current page at the bottom of the last drawn row
            finish_table_page(doc, cols, page_top, next_row_top);
            doc.new_page();
            page_top = doc.y();
            draw_table_header(doc, cols, page_top, font_size, padding);
            next_row_top = page_top - row_height;
        }

        const float name_max_width = cols[1].width - 2 * padding;
        std::vector<std::string> cells = {
            std::to_string(p.user_id),
            truncate_text_to_width(doc, participant_name(p), font_size, name_max_width),
            p.username.empty() ? "—" : p.username,
            std::to_string(p.message_count),
            format_pdf_time(p.last_message_date)
        };
        draw_table_row(doc, cells, cols, next_row_top, font_size, padding);
        table_bottom = next_row_top - row_height;
        next_row_top -= row_height;
    }

    finish_table_page(doc, cols, page_top, table_bottom);
    doc.set_y(table_bottom);
}

} // namespace

bool PdfGenerator::generate(const ReportData& data, const std::string& output_path,
                            const std::string& font_path) {
    PdfDoc doc(font_path);
    if (!doc.init()) return false;
    if (!doc.new_page()) return false;

    const float line_height = 16;

    // Title
    doc.draw_text(doc.margin_left(), doc.y(), 16, "Отчёт по чату: " + data.chat_title);
    doc.advance(line_height + 4);

    // Metadata
    doc.draw_text(doc.margin_left(), doc.y(), 10, "ID чата: " + std::to_string(data.chat_id));
    doc.advance(line_height);

    doc.draw_text(doc.margin_left(), doc.y(), 10,
                  "Период: " + format_pdf_time(data.since_ts) + " — " + format_pdf_time(data.until_ts));
    doc.advance(line_height);

    doc.draw_text(doc.margin_left(), doc.y(), 10, "Дней: " + std::to_string(data.days));
    doc.advance(line_height);

    doc.draw_text(doc.margin_left(), doc.y(), 10, "Сообщений за период: " + std::to_string(data.total_messages));
    doc.advance(line_height);

    // Stats
    std::map<ParticipantCategory, int> counts;
    for (const auto& p : data.participants) counts[p.category]++;

    doc.advance(line_height);
    doc.draw_text(doc.margin_left(), doc.y(), 12, "Статистика по категориям");
    doc.advance(line_height);

    for (auto cat : {ParticipantCategory::Active, ParticipantCategory::LowActivity,
                     ParticipantCategory::Inactive, ParticipantCategory::Silent,
                     ParticipantCategory::Bot}) {
        doc.draw_text(doc.margin_left(), doc.y(), 10,
                      ReportGenerator::category_name(cat) + ": " + std::to_string(counts[cat]));
        doc.advance(line_height);
    }

    // Column layout
    float table_width = doc.page_width() - doc.margin_left() - doc.margin_right();
    std::vector<Column> cols = {
        {"ID", table_width * 0.18f, false},
        {"Имя", table_width * 0.28f, false},
        {"Username", table_width * 0.20f, false},
        {"Сообщений", table_width * 0.14f, true},
        {"Последнее", table_width * 0.20f, false}
    };

    auto by_activity = [](const CategorizedParticipant& a, const CategorizedParticipant& b) {
        if (a.message_count != b.message_count) return a.message_count > b.message_count;
        return a.last_message_date > b.last_message_date;
    };

    // Active
    std::vector<CategorizedParticipant> active;
    for (const auto& p : data.participants) {
        if (p.category == ParticipantCategory::Active) active.push_back(p);
    }
    std::sort(active.begin(), active.end(), by_activity);
    if (active.size() > 15) active.resize(15);
    print_category_table(doc, "Топ-15 активных участников", active, cols);

    // Low activity
    std::vector<CategorizedParticipant> low;
    for (const auto& p : data.participants) {
        if (p.category == ParticipantCategory::LowActivity) low.push_back(p);
    }
    std::sort(low.begin(), low.end(), by_activity);
    print_category_table(doc, "Низкая активность (<10 сообщений)", low, cols);

    // Inactive
    std::vector<CategorizedParticipant> inactive;
    for (const auto& p : data.participants) {
        if (p.category == ParticipantCategory::Inactive) inactive.push_back(p);
    }
    std::sort(inactive.begin(), inactive.end(), by_activity);
    print_category_table(doc, "Неактивные (старше периода)", inactive, cols);

    // Silent
    std::vector<CategorizedParticipant> silent;
    for (const auto& p : data.participants) {
        if (p.category == ParticipantCategory::Silent) silent.push_back(p);
    }
    print_category_table(doc, "Молчуны (0 сообщений)", silent, cols);

    // Bots
    std::vector<CategorizedParticipant> bots;
    for (const auto& p : data.participants) {
        if (p.category == ParticipantCategory::Bot) bots.push_back(p);
    }
    std::sort(bots.begin(), bots.end(), by_activity);
    print_category_table(doc, "Боты", bots, cols);

    if (!doc.save(output_path)) {
        std::cerr << "Cannot save PDF to " << output_path << std::endl;
        return false;
    }

    return true;
}
