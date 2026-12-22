#pragma once
// Разбор CSV со списком рёбер. Без Qt: только STL, как и ядро
// Формат: from,to,capacity (разделитель «,» «;» или табуляция определяется автоматически,
// BOM и строка-заголовок допускаются)
#include <string>
#include <vector>

namespace io {

struct CsvEdge {
    int from = 0;
    int to = 0;
    int capacity = 0;
};

struct CsvImportResult {
    bool ok = false;
    std::string error;            // UTF-8, с номером строки; пусто, если ok
    std::vector<CsvEdge> edges;   // в порядке файла
    std::vector<int> nodeIds;     // уникальные номера узлов по возрастанию
    char delimiter = ',';
    bool hadHeader = false;
};

// Проверяет весь текст целиком. При любой ошибке возвращает ok = false и пустые списки
CsvImportResult parseEdgeListCsv(const std::string& text);

} // namespace io