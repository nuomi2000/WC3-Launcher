#pragma once
// ============================================================================
// OpenDzXlsx.h — Pure Open-Source C++17 Excel .xlsx Reader (ZIP + OOXML)
// Reuses first-party DeflateDecode.h — zero external libraries!
// Implements all 9 DzXlsx* natives from KKAPI.j:
//   DzXlsxOpen, DzXlsxClose, DzXlsxWorksheetGetRowCount,
//   DzXlsxWorksheetGetColumnCount, DzXlsxWorksheetGetCellType,
//   DzXlsxWorksheetGetCellString, DzXlsxWorksheetGetCellInteger,
//   DzXlsxWorksheetGetCellBoolean, DzXlsxWorksheetGetCellFloat
// ============================================================================
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "../dllloader/DeflateDecode.h"

namespace opendz_xlsx {

// DzXlsx cell types (KKAPI.j convention: 0=Empty, 1=Boolean, 2=Integer, 3=Float, 4=String, 5=Error)
enum CellType : int32_t {
    CELL_EMPTY   = 0,
    CELL_BOOLEAN = 1,
    CELL_INTEGER = 2,
    CELL_FLOAT   = 3,
    CELL_STRING  = 4,
    CELL_ERROR   = 5,
};

struct CellValue {
    CellType type = CELL_EMPTY;
    std::string strVal;
    int32_t intVal = 0;
    float floatVal = 0.0f;
    bool boolVal = false;
};

struct Worksheet {
    std::string name;
    int32_t maxRow = 0;
    int32_t maxCol = 0;
    // Key = (uint64_t(row) << 32) | uint32_t(col) (1-based Excel coordinates)
    std::unordered_map<uint64_t, CellValue> cells;

    static uint64_t MakeKey(int32_t row, int32_t col) noexcept {
        return (static_cast<uint64_t>(static_cast<uint32_t>(row)) << 32) | static_cast<uint32_t>(col);
    }
};

struct Workbook {
    std::unordered_map<std::string, Worksheet> sheets;
    std::vector<std::string> sheetOrder;
};

inline uint16_t ReadLe16(const uint8_t* p) noexcept {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t ReadLe32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline std::string NormalizeZipPath(std::string_view p) {
    std::string out;
    out.reserve(p.size());
    for (char c : p) {
        if (c == '\\') c = '/';
        if (c == '/' && out.empty()) continue;
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

inline bool ExtractZipEntries(
    const uint8_t* data,
    size_t size,
    std::unordered_map<std::string, std::vector<uint8_t>>& outFiles) {
    outFiles.clear();
    if (!data || size < 22u) return false;

    // Locate End of Central Directory (PK\x05\x06) scanning backwards up to 65KB + 22 bytes
    const size_t minOff = (size > 65557u) ? (size - 65557u) : 0u;
    size_t eocd = size;
    for (size_t i = size - 22u;; --i) {
        if (ReadLe32(data + i) == 0x06054B50u) {
            eocd = i;
            break;
        }
        if (i == minOff) break;
    }
    if (eocd == size) return false;

    const uint16_t entryCount = ReadLe16(data + eocd + 10u);
    const uint32_t cdSize = ReadLe32(data + eocd + 12u);
    const uint32_t cdOff = ReadLe32(data + eocd + 16u);
    if (cdOff > size || cdSize > size - cdOff) return false;

    size_t pos = cdOff;
    for (uint16_t idx = 0; idx < entryCount && pos + 46u <= cdOff + cdSize; ++idx) {
        if (ReadLe32(data + pos) != 0x02014B50u) break;
        const uint16_t method = ReadLe16(data + pos + 10u);
        const uint32_t compSize = ReadLe32(data + pos + 20u);
        const uint32_t uncompSize = ReadLe32(data + pos + 24u);
        const uint16_t nameLen = ReadLe16(data + pos + 28u);
        const uint16_t extraLen = ReadLe16(data + pos + 30u);
        const uint16_t commentLen = ReadLe16(data + pos + 32u);
        const uint32_t localOff = ReadLe32(data + pos + 42u);
        if (pos + 46u + nameLen + extraLen + commentLen > cdOff + cdSize) break;

        const std::string name = NormalizeZipPath(std::string_view(
            reinterpret_cast<const char*>(data + pos + 46u), nameLen));
        pos += 46u + nameLen + extraLen + commentLen;

        if (uncompSize > 32u * 1024u * 1024u) continue;
        if (localOff + 30u > size || ReadLe32(data + localOff) != 0x04034B50u) continue;
        const uint16_t lNameLen = ReadLe16(data + localOff + 26u);
        const uint16_t lExtraLen = ReadLe16(data + localOff + 28u);
        const size_t dataOff = static_cast<size_t>(localOff) + 30u + lNameLen + lExtraLen;
        if (dataOff > size || compSize > size - dataOff) continue;

        if (method == 0u) {
            outFiles[name].assign(data + dataOff, data + dataOff + compSize);
        } else if (method == 8u) {
            std::vector<uint8_t> inflated(uncompSize);
            size_t actualOut = 0u;
            if (DeflateDecode::InflateRaw(data + dataOff, compSize, inflated.data(), uncompSize, &actualOut)) {
                inflated.resize(actualOut);
                outFiles[name] = std::move(inflated);
            }
        }
    }
    return !outFiles.empty();
}

inline std::string DecodeXmlEntities(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '&') {
            const size_t semi = s.find(';', i + 1u);
            if (semi != std::string_view::npos && semi - i <= 10u) {
                const std::string_view ent = s.substr(i + 1u, semi - i - 1u);
                if (ent == "amp") { out.push_back('&'); i = semi + 1u; continue; }
                if (ent == "lt") { out.push_back('<'); i = semi + 1u; continue; }
                if (ent == "gt") { out.push_back('>'); i = semi + 1u; continue; }
                if (ent == "quot") { out.push_back('"'); i = semi + 1u; continue; }
                if (ent == "apos") { out.push_back('\''); i = semi + 1u; continue; }
                if (!ent.empty() && ent[0] == '#') {
                    uint32_t cp = 0u;
                    if (ent.size() > 1u && (ent[1] == 'x' || ent[1] == 'X')) {
                        cp = static_cast<uint32_t>(std::strtoul(std::string(ent.substr(2)).c_str(), nullptr, 16));
                    } else {
                        cp = static_cast<uint32_t>(std::strtoul(std::string(ent.substr(1)).c_str(), nullptr, 10));
                    }
                    if (cp > 0u && cp < 0x80u) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800u) {
                        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    } else if (cp < 0x10000u) {
                        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
                    }
                    i = semi + 1u;
                    continue;
                }
            }
        }
        out.push_back(s[i++]);
    }
    return out;
}

inline std::string ExtractXmlAttr(std::string_view tag, std::string_view attrName) {
    size_t pos = 0;
    while (pos < tag.size()) {
        const size_t hit = tag.find(attrName, pos);
        if (hit == std::string_view::npos) return {};
        const bool boundaryOk = (hit == 0u || std::isspace(static_cast<unsigned char>(tag[hit - 1u])));
        const size_t after = hit + attrName.size();
        if (boundaryOk && after + 1u < tag.size() && tag[after] == '=') {
            const char q = tag[after + 1u];
            if (q == '"' || q == '\'') {
                const size_t endQ = tag.find(q, after + 2u);
                if (endQ != std::string_view::npos) {
                    return DecodeXmlEntities(tag.substr(after + 2u, endQ - (after + 2u)));
                }
            }
        }
        pos = after;
    }
    return {};
}

inline void ParseSharedStrings(std::string_view xml, std::vector<std::string>& outStrings) {
    outStrings.clear();
    size_t pos = 0;
    while (pos < xml.size()) {
        const size_t siStart = xml.find("<si", pos);
        if (siStart == std::string_view::npos) break;
        const size_t siOpenEnd = xml.find('>', siStart);
        if (siOpenEnd == std::string_view::npos) break;
        const size_t siEnd = xml.find("</si>", siOpenEnd);
        if (siEnd == std::string_view::npos) break;

        std::string_view body = xml.substr(siOpenEnd + 1u, siEnd - (siOpenEnd + 1u));
        std::string combined;
        size_t tPos = 0;
        while (tPos < body.size()) {
            const size_t tStart = body.find("<t", tPos);
            if (tStart == std::string_view::npos) break;
            if (tStart + 2u < body.size() && body[tStart + 2u] != '>' && !std::isspace(static_cast<unsigned char>(body[tStart + 2u]))) {
                tPos = tStart + 2u;
                continue;
            }
            const size_t tOpenEnd = body.find('>', tStart);
            if (tOpenEnd == std::string_view::npos) break;
            if (tOpenEnd > tStart && body[tOpenEnd - 1u] == '/') {
                tPos = tOpenEnd + 1u;
                continue;
            }
            const size_t tEnd = body.find("</t>", tOpenEnd);
            if (tEnd == std::string_view::npos) break;
            combined.append(DecodeXmlEntities(body.substr(tOpenEnd + 1u, tEnd - (tOpenEnd + 1u))));
            tPos = tEnd + 4u;
        }
        outStrings.push_back(std::move(combined));
        pos = siEnd + 5u;
    }
}

inline bool ParseCellRef(std::string_view ref, int32_t& outRow, int32_t& outCol) noexcept {
    outRow = 0;
    outCol = 0;
    size_t i = 0;
    while (i < ref.size() && std::isalpha(static_cast<unsigned char>(ref[i]))) {
        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ref[i])));
        outCol = outCol * 26 + (ch - 'A' + 1);
        ++i;
    }
    while (i < ref.size() && std::isdigit(static_cast<unsigned char>(ref[i]))) {
        outRow = outRow * 10 + (ref[i] - '0');
        ++i;
    }
    return outRow > 0 && outCol > 0;
}

inline void ParseWorksheetXml(
    std::string_view xml,
    const std::vector<std::string>& sharedStrings,
    Worksheet& sheet) {
    size_t pos = 0;
    while (pos < xml.size()) {
        const size_t cStart = xml.find("<c ", pos);
        if (cStart == std::string_view::npos) break;
        const size_t cTagEnd = xml.find('>', cStart);
        if (cTagEnd == std::string_view::npos) break;

        const bool selfClosing = (cTagEnd > cStart && xml[cTagEnd - 1u] == '/');
        const std::string_view cTag = xml.substr(cStart, cTagEnd - cStart + 1u);
        const std::string refAttr = ExtractXmlAttr(cTag, "r");
        const std::string typeAttr = ExtractXmlAttr(cTag, "t");

        size_t nextPos = cTagEnd + 1u;
        std::string_view cellBody;
        if (!selfClosing) {
            const size_t cClose = xml.find("</c>", cTagEnd + 1u);
            if (cClose == std::string_view::npos) break;
            cellBody = xml.substr(cTagEnd + 1u, cClose - (cTagEnd + 1u));
            nextPos = cClose + 4u;
        }

        int32_t row = 0, col = 0;
        if (ParseCellRef(refAttr, row, col)) {
            if (row > sheet.maxRow) sheet.maxRow = row;
            if (col > sheet.maxCol) sheet.maxCol = col;

            std::string rawVal;
            bool hasVal = false;
            if (typeAttr == "inlineStr") {
                const size_t tStart = cellBody.find("<t");
                if (tStart != std::string_view::npos) {
                    const size_t tGt = cellBody.find('>', tStart);
                    const size_t tEnd = (tGt != std::string_view::npos) ? cellBody.find("</t>", tGt + 1u) : std::string_view::npos;
                    if (tEnd != std::string_view::npos) {
                        rawVal = DecodeXmlEntities(cellBody.substr(tGt + 1u, tEnd - (tGt + 1u)));
                        hasVal = true;
                    }
                }
            } else {
                const size_t vStart = cellBody.find("<v>");
                if (vStart != std::string_view::npos) {
                    const size_t vEnd = cellBody.find("</v>", vStart + 3u);
                    if (vEnd != std::string_view::npos) {
                        rawVal = DecodeXmlEntities(cellBody.substr(vStart + 3u, vEnd - (vStart + 3u)));
                        hasVal = true;
                    }
                }
            }

            if (hasVal) {
                CellValue cell{};
                if (typeAttr == "s") {
                    const size_t sIdx = static_cast<size_t>(std::strtoull(rawVal.c_str(), nullptr, 10));
                    cell.type = CELL_STRING;
                    cell.strVal = (sIdx < sharedStrings.size()) ? sharedStrings[sIdx] : std::string{};
                    cell.intVal = static_cast<int32_t>(std::strtol(cell.strVal.c_str(), nullptr, 10));
                    cell.floatVal = static_cast<float>(std::strtod(cell.strVal.c_str(), nullptr));
                    cell.boolVal = (!cell.strVal.empty() && cell.strVal != "0" && cell.strVal != "false" && cell.strVal != "FALSE");
                } else if (typeAttr == "str" || typeAttr == "inlineStr") {
                    cell.type = CELL_STRING;
                    cell.strVal = rawVal;
                    cell.intVal = static_cast<int32_t>(std::strtol(rawVal.c_str(), nullptr, 10));
                    cell.floatVal = static_cast<float>(std::strtod(rawVal.c_str(), nullptr));
                    cell.boolVal = (!rawVal.empty() && rawVal != "0" && rawVal != "false" && rawVal != "FALSE");
                } else if (typeAttr == "b") {
                    cell.type = CELL_BOOLEAN;
                    cell.boolVal = (rawVal == "1" || rawVal == "true" || rawVal == "TRUE");
                    cell.intVal = cell.boolVal ? 1 : 0;
                    cell.floatVal = cell.boolVal ? 1.0f : 0.0f;
                    cell.strVal = cell.boolVal ? "true" : "false";
                } else if (typeAttr == "e") {
                    cell.type = CELL_ERROR;
                    cell.strVal = rawVal;
                } else {
                    const double dv = std::strtod(rawVal.c_str(), nullptr);
                    const bool hasDotOrExp = (rawVal.find('.') != std::string::npos ||
                                              rawVal.find('e') != std::string::npos ||
                                              rawVal.find('E') != std::string::npos);
                    cell.type = hasDotOrExp ? CELL_FLOAT : CELL_INTEGER;
                    cell.floatVal = static_cast<float>(dv);
                    cell.intVal = static_cast<int32_t>(dv);
                    cell.boolVal = (dv != 0.0);
                    cell.strVal = rawVal;
                }
                sheet.cells[Worksheet::MakeKey(row, col)] = std::move(cell);
            }
        }
        pos = nextPos;
    }
}

inline bool ParseXlsxFromMemory(const uint8_t* bytes, size_t size, Workbook& outWb) {
    outWb = {};
    std::unordered_map<std::string, std::vector<uint8_t>> files;
    if (!ExtractZipEntries(bytes, size, files)) return false;

    std::vector<std::string> sharedStrings;
    if (auto it = files.find("xl/sharedstrings.xml"); it != files.end()) {
        ParseSharedStrings(std::string_view(reinterpret_cast<const char*>(it->second.data()), it->second.size()), sharedStrings);
    }

    // Map rId -> target path from xl/_rels/workbook.xml.rels
    std::unordered_map<std::string, std::string> rels;
    if (auto it = files.find("xl/_rels/workbook.xml.rels"); it != files.end()) {
        std::string_view relXml(reinterpret_cast<const char*>(it->second.data()), it->second.size());
        size_t pos = 0;
        while (pos < relXml.size()) {
            const size_t start = relXml.find("<Relationship", pos);
            if (start == std::string_view::npos) break;
            const size_t end = relXml.find('>', start);
            if (end == std::string_view::npos) break;
            std::string_view tag = relXml.substr(start, end - start + 1u);
            std::string id = ExtractXmlAttr(tag, "Id");
            std::string target = NormalizeZipPath(ExtractXmlAttr(tag, "Target"));
            if (!id.empty() && !target.empty()) {
                if (target.rfind("xl/", 0) != 0) target = "xl/" + target;
                rels[id] = target;
            }
            pos = end + 1u;
        }
    }

    // Parse xl/workbook.xml sheet list
    if (auto it = files.find("xl/workbook.xml"); it != files.end()) {
        std::string_view wbXml(reinterpret_cast<const char*>(it->second.data()), it->second.size());
        size_t pos = 0;
        int sheetIdx = 1;
        while (pos < wbXml.size()) {
            const size_t start = wbXml.find("<sheet ", pos);
            if (start == std::string_view::npos) break;
            const size_t end = wbXml.find('>', start);
            if (end == std::string_view::npos) break;
            std::string_view tag = wbXml.substr(start, end - start + 1u);
            std::string name = ExtractXmlAttr(tag, "name");
            std::string rid = ExtractXmlAttr(tag, "r:id");
            std::string targetPath;
            if (!rid.empty() && rels.count(rid)) {
                targetPath = rels[rid];
            } else {
                targetPath = "xl/worksheets/sheet" + std::to_string(sheetIdx) + ".xml";
            }
            if (!name.empty()) {
                Worksheet ws;
                ws.name = name;
                if (auto sit = files.find(targetPath); sit != files.end()) {
                    ParseWorksheetXml(std::string_view(reinterpret_cast<const char*>(sit->second.data()), sit->second.size()), sharedStrings, ws);
                }
                outWb.sheetOrder.push_back(name);
                outWb.sheets.emplace(name, std::move(ws));
            }
            ++sheetIdx;
            pos = end + 1u;
        }
    }

    // Fallback if workbook.xml omitted: directly index xl/worksheets/sheet1.xml
    if (outWb.sheets.empty()) {
        if (auto sit = files.find("xl/worksheets/sheet1.xml"); sit != files.end()) {
            Worksheet ws;
            ws.name = "Sheet1";
            ParseWorksheetXml(std::string_view(reinterpret_cast<const char*>(sit->second.data()), sit->second.size()), sharedStrings, ws);
            outWb.sheetOrder.push_back("Sheet1");
            outWb.sheets.emplace("Sheet1", std::move(ws));
        }
    }
    return !outWb.sheets.empty();
}

class XlsxManager {
public:
    int32_t OpenFromMemory(const uint8_t* bytes, size_t size) {
        Workbook wb;
        if (!ParseXlsxFromMemory(bytes, size, wb)) return 0;
        std::lock_guard<std::mutex> lock(m_mutex);
        const int32_t id = m_nextHandle++;
        m_books.emplace(id, std::move(wb));
        return id;
    }

    bool Close(int32_t handle) {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_books.erase(handle) > 0u;
    }

    void Clear() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_books.clear();
        m_nextHandle = 1;
    }

    int32_t GetRowCount(int32_t handle, const char* sheetName) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const Worksheet* ws = FindSheetLocked(handle, sheetName);
        return ws ? ws->maxRow : 0;
    }

    int32_t GetColumnCount(int32_t handle, const char* sheetName) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const Worksheet* ws = FindSheetLocked(handle, sheetName);
        return ws ? ws->maxCol : 0;
    }

    CellValue GetCell(int32_t handle, const char* sheetName, int32_t row, int32_t col) {
        std::lock_guard<std::mutex> lock(m_mutex);
        const Worksheet* ws = FindSheetLocked(handle, sheetName);
        if (!ws || row <= 0 || col <= 0) return {};
        auto it = ws->cells.find(Worksheet::MakeKey(row, col));
        return (it != ws->cells.end()) ? it->second : CellValue{};
    }

private:
    const Worksheet* FindSheetLocked(int32_t handle, const char* sheetName) const {
        auto bit = m_books.find(handle);
        if (bit == m_books.end()) return nullptr;
        if (sheetName && *sheetName) {
            auto sit = bit->second.sheets.find(sheetName);
            if (sit != bit->second.sheets.end()) return &sit->second;
            return nullptr;
        }
        if (!bit->second.sheetOrder.empty()) {
            auto sit = bit->second.sheets.find(bit->second.sheetOrder.front());
            if (sit != bit->second.sheets.end()) return &sit->second;
        }
        return nullptr;
    }

    std::mutex m_mutex;
    int32_t m_nextHandle = 1;
    std::unordered_map<int32_t, Workbook> m_books;
};

} // namespace opendz_xlsx
