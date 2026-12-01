#pragma once

#include <string_view>
#include <unordered_map>
#include <vector>

namespace wave {

// The indexed collection must remain unchanged for the lifetime of this lookup.
template<typename T>
class IdIndex {
public:
    struct Match {
        const T* first = nullptr;
        bool ambiguous = false;
    };

    explicit IdIndex(const std::vector<T>& items)
    {
        entries_.reserve(items.size());
        for (const auto& item : items) {
            const auto [entry, inserted] = entries_.try_emplace(item.id, Match{&item, false});
            if (!inserted) entry->second.ambiguous = true;
            if (!inserted || item.id.empty()) stable_ = false;
        }
    }

    [[nodiscard]] Match find(std::string_view id) const
    {
        const auto it = entries_.find(id);
        return it == entries_.end() ? Match{} : it->second;
    }

    [[nodiscard]] bool allUniqueAndNonempty() const { return stable_; }

private:
    std::unordered_map<std::string_view, Match> entries_;
    bool stable_ = true;
};

} // namespace wave
