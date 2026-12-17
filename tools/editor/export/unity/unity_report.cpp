#include "unity_report.h"

namespace whiteout::flakes::tools::unity_export {

void UnityReport::Add(std::string_view area, std::string_view item, std::string_view text) {
    std::string line(area);
    line += ' ';
    line += item;
    line += ": ";
    line += text;
    lines_.push_back(std::move(line));
}

} // namespace whiteout::flakes::tools::unity_export
