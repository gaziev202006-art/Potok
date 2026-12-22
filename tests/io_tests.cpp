#include <cstdio>
#include <string>
#include "io/csvimport.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL (строка %d): %s\n", __LINE__, #c); ++g_fail; } } while (0)

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

int main()
{
    { // заголовок + запятая
        auto r = io::parseEdgeListCsv("from,to,capacity\n1,2,10\n2,3,5\n");
        CHECK(r.ok); CHECK(r.hadHeader); CHECK(r.delimiter == ',');
        CHECK(r.edges.size() == 2); CHECK(r.nodeIds.size() == 3);
    }
    { // BOM + «;» + CRLF + пустые строки
        auto r = io::parseEdgeListCsv("\xEF\xBB\xBF" "1;2;10\r\n\r\n2;3;5\r\n");
        CHECK(r.ok); CHECK(!r.hadHeader); CHECK(r.delimiter == ';'); CHECK(r.edges.size() == 2);
    }
    { // русский заголовок, пробелы и кавычки
        auto r = io::parseEdgeListCsv("Откуда;Куда;Ёмкость\n \"1\" ; 2 ; 7 \n");
        CHECK(r.ok); CHECK(r.hadHeader); CHECK(r.edges.size() == 1); CHECK(r.edges[0].capacity == 7);
    }
    { // встречные рёбра допустимы
        auto r = io::parseEdgeListCsv("1,2,5\n2,1,6\n");
        CHECK(r.ok); CHECK(r.edges.size() == 2);
    }
    { // дубль на строке 3
        auto r = io::parseEdgeListCsv("from,to,capacity\n1,2,5\n1,2,9\n");
        CHECK(!r.ok); CHECK(has(r.error, "Строка 3")); CHECK(r.edges.empty());
    }
    { auto r = io::parseEdgeListCsv("1,2,0\n");        CHECK(!r.ok); CHECK(has(r.error, "Строка 1")); }
    { auto r = io::parseEdgeListCsv("1,2,-4\n");       CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("1,2,1000001\n");  CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("1,2,5.5\n");      CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("1,2,99999999999999999999\n"); CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("3,3,5\n");        CHECK(!r.ok); CHECK(has(r.error, "петля")); }
    { auto r = io::parseEdgeListCsv("1,2\n");          CHECK(!r.ok); CHECK(has(r.error, "3 столбца")); }
    { auto r = io::parseEdgeListCsv("abc,2,3\n");      CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("");               CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("from,to,capacity\n"); CHECK(!r.ok); }
    { auto r = io::parseEdgeListCsv("12\n");           CHECK(!r.ok); }

    if (g_fail == 0) std::printf("io_tests: all tests passed\n");
    return g_fail ? 1 : 0;
}