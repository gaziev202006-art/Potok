#include "io/csvimport.h"

#include <cctype>
#include <set>
#include <utility>

namespace io {
namespace {

constexpr long long kMaxCap = 1000000;
constexpr long long kMaxId = 1000000;
constexpr size_t kMaxNodes = 5000;
constexpr size_t kMaxEdges = 50000;

std::string trim(const std::string& s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

// Убирает пробелы и одну пару кавычек вокруг поля
std::string cleanField(const std::string& raw)
{
    std::string s = trim(raw);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        s = trim(s.substr(1, s.size() - 2));
    return s;
}

std::vector<std::string> splitFields(const std::string& line, char delim)
{
    std::vector<std::string> out;
    std::string cur;
    for (char ch : line) {
        if (ch == delim) { out.push_back(cleanField(cur)); cur.clear(); }
        else cur += ch;
    }
    out.push_back(cleanField(cur));
    return out;
}

// Целое число с необязательным знаком. Слишком длинные числа не переполняются,
// а получают большое значение и отсекаются проверкой диапазона
bool parseInteger(const std::string& s, long long& out)
{
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) { neg = (s[i] == '-'); ++i; }
    if (i >= s.size()) return false;
    long long v = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        if (v < 100000000000000LL) v = v * 10 + (s[i] - '0');
    }
    out = neg ? -v : v;
    return true;
}

} // namespace

CsvImportResult parseEdgeListCsv(const std::string& input)
{
    CsvImportResult r;
    auto fail = [&r](size_t line, const std::string& msg) {
        r.ok = false;
        r.error = line ? "Строка " + std::to_string(line) + ": " + msg : msg;
        r.edges.clear();
        r.nodeIds.clear();
        return r;
    };

    std::string text = input;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);                                   // BOM

    std::vector<std::string> lines;
    {
        std::string cur;
        for (char ch : text) {
            if (ch == '\n') { lines.push_back(cur); cur.clear(); }
            else if (ch != '\r') cur += ch;
        }
        lines.push_back(cur);
    }

    size_t first = lines.size();
    for (size_t i = 0; i < lines.size(); ++i)
        if (!trim(lines[i]).empty()) { first = i; break; }
    if (first == lines.size()) return fail(0, "Файл пуст.");

    // разделитель определяем по первой непустой строке
    size_t nSemi = 0, nComma = 0, nTab = 0;
    for (char ch : lines[first]) {
        if (ch == ';') ++nSemi;
        else if (ch == ',') ++nComma;
        else if (ch == '\t') ++nTab;
    }
    char delim;
    if (nSemi > 0 && nSemi >= nComma && nSemi >= nTab) delim = ';';
    else if (nComma > 0 && nComma >= nTab) delim = ',';
    else if (nTab > 0) delim = '\t';
    else return fail(first + 1, "не найден разделитель столбцов (ожидается «,» или «;»).");
    r.delimiter = delim;

    std::set<std::pair<int, int>> pairs;
    std::set<int> ids;
    bool firstRow = true;

    for (size_t i = first; i < lines.size(); ++i) {
        if (trim(lines[i]).empty()) continue;
        const size_t ln = i + 1;

        const std::vector<std::string> f = splitFields(lines[i], delim);
        if (f.size() != 3)
            return fail(ln, "ожидалось 3 столбца (from, to, capacity), найдено " +
                            std::to_string(f.size()) + ".");

        long long a = 0, b = 0, c = 0;
        const bool okA = parseInteger(f[0], a), okB = parseInteger(f[1], b), okC = parseInteger(f[2], c);

        if (firstRow) {
            firstRow = false;
            if (!okA && !okB && !okC) { r.hadHeader = true; continue; }   // строка-заголовок
        }

        if (!okA) return fail(ln, "«" + f[0] + "» – не целое число (столбец from).");
        if (!okB) return fail(ln, "«" + f[1] + "» – не целое число (столбец to).");
        if (!okC) return fail(ln, "«" + f[2] + "» – не целое число (столбец capacity).");
        if (a < 1 || a > kMaxId || b < 1 || b > kMaxId)
            return fail(ln, "номер узла должен быть целым числом от 1 до 1 000 000.");
        if (a == b)
            return fail(ln, "петля (ребро из узла " + std::to_string(a) + " в себя) запрещена.");
        if (c < 1 || c > kMaxCap)
            return fail(ln, "пропускная способность должна быть целым числом от 1 до 1 000 000.");
        if (!pairs.insert({static_cast<int>(a), static_cast<int>(b)}).second)
            return fail(ln, "дубль ребра " + std::to_string(a) + " → " + std::to_string(b) + ".");

        ids.insert(static_cast<int>(a));
        ids.insert(static_cast<int>(b));
        if (ids.size() > kMaxNodes) return fail(ln, "слишком много узлов (максимум 5000).");
        if (r.edges.size() >= kMaxEdges) return fail(ln, "слишком много рёбер (максимум 50000).");
        r.edges.push_back({static_cast<int>(a), static_cast<int>(b), static_cast<int>(c)});
    }

    if (r.edges.empty()) return fail(0, "Файл не содержит рёбер.");
    r.nodeIds.assign(ids.begin(), ids.end());
    r.ok = true;
    return r;
}

} // namespace io