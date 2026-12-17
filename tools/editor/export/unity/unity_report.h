#pragma once

// What the Unity export could not carry, one line per loss. Written as
// `report.txt` and as the `report` array of the `.wc3fx`.

#include <string>
#include <string_view>
#include <vector>

namespace whiteout::flakes::tools::unity_export {

class UnityReport {
public:
    /// One loss: @p area is the part of the model ("node", "texture", ...),
    /// @p item names it, @p text says what happened.
    void Add(std::string_view area, std::string_view item, std::string_view text);
    const std::vector<std::string>& Lines() const {
        return lines_;
    }

private:
    std::vector<std::string> lines_;
};

} // namespace whiteout::flakes::tools::unity_export
