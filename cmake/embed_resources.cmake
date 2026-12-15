# Generates a C++ translation unit embedding binary/text resources into memory.
# Inputs:
#   OUTPUT_CPP    - path to generated .cpp file
#   MANIFEST_FILE - newline-separated "virtual_path=disk_path" pairs

file(STRINGS "${MANIFEST_FILE}" RESOURCE_LINES)

set(OUT_CONTENT "#include \"core/resources.h\"\n#include <cstdint>\n#include <string_view>\n#include <unordered_map>\n#include <vector>\n\nnamespace {\n\n")

set(ENTRY_INDEX 0)
set(MAP_LINES "")

foreach(PAIR IN LISTS RESOURCE_LINES)
    if("${PAIR}" STREQUAL "")
        continue()
    endif()
    string(FIND "${PAIR}" "=" EQ_POS)
    if(EQ_POS LESS 0)
        message(FATAL_ERROR "Invalid resource manifest entry: ${PAIR}")
    endif()
    string(SUBSTRING "${PAIR}" 0 ${EQ_POS} VPATH)
    math(EXPR REST_POS "${EQ_POS} + 1")
    string(SUBSTRING "${PAIR}" ${REST_POS} -1 DPATH)

    file(READ "${DPATH}" HEX_DATA HEX)
    string(LENGTH "${HEX_DATA}" HEX_LEN)
    math(EXPR BYTE_LEN "${HEX_LEN} / 2")

    if(BYTE_LEN GREATER 0)
        string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," C_ARRAY "${HEX_DATA}")
        string(APPEND OUT_CONTENT "static const uint8_t res_${ENTRY_INDEX}[${BYTE_LEN}] = {${C_ARRAY}};\n")
        string(APPEND MAP_LINES "        {\"${VPATH}\", {res_${ENTRY_INDEX}, ${BYTE_LEN}}},\n")
    else()
        string(APPEND OUT_CONTENT "static const uint8_t res_${ENTRY_INDEX}[1] = {0};\n")
        string(APPEND MAP_LINES "        {\"${VPATH}\", {res_${ENTRY_INDEX}, 0}},\n")
    endif()

    math(EXPR ENTRY_INDEX "${ENTRY_INDEX} + 1")
endforeach()

string(APPEND OUT_CONTENT "
const std::unordered_map<std::string_view, std::span<const uint8_t>> &table() {
    static const std::unordered_map<std::string_view, std::span<const uint8_t>> map = {
${MAP_LINES}    };
    return map;
}

} // namespace

namespace Resources {

std::optional<std::span<const uint8_t>> get(std::string_view path) {
    const auto &t = table();
    auto it = t.find(path);
    if (it == t.end()) return std::nullopt;
    return it->second;
}

std::string text(std::string_view path) {
    auto data = get(path);
    if (!data) return {};
    return std::string(reinterpret_cast<const char *>(data->data()), data->size());
}

std::vector<std::string> list(std::string_view prefix) {
    std::vector<std::string> out;
    for (const auto &[k, _] : table()) {
        if (k.starts_with(prefix)) out.emplace_back(k);
    }
    return out;
}

} // namespace Resources
")

file(WRITE "${OUTPUT_CPP}" "${OUT_CONTENT}")
