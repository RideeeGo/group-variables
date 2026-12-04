#pragma once

#include <charconv>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace circuit {
inline int number(std::string_view value, int min = 1, int max = 9999) {
    auto first = value.find_first_not_of(" ");
    if (first == value.npos) throw std::runtime_error("Enter a number.");
    value = value.substr(first, value.find_last_not_of(" ") - first + 1);
    int result = 0;
    auto end = value.data() + value.size();
    auto [ptr, error] = std::from_chars(value.data(), end, result);
    if (error != std::errc{} || ptr != end || result < min || result > max)
        throw std::runtime_error("Number out of range: " + std::string(value));
    return result;
}

inline std::vector<int> list(std::string_view value) {
    std::vector<int> result;
    if (value.find_first_not_of(" ") == value.npos) return result;
    for (;;) {
        auto comma = value.find(',');
        auto token = value.substr(0, comma);
        auto dash = token.find('-');
        int first = number(token.substr(0, dash));
        int last = dash == token.npos ? first : number(token.substr(dash + 1));
        if (first > last) throw std::runtime_error("Enter ranges in ascending order.");
        for (int id = first; id <= last; ++id) result.push_back(id);
        if (comma == value.npos) return result;
        value.remove_prefix(comma + 1);
    }
}

struct Mapping {
    int original1 = 100;
    int original2 = 101;
    std::vector<int> targets1;
    std::vector<int> targets2;
    int item1 = 1;
    int item2 = 2;
    int item3 = 3;
    bool operator==(Mapping const&) const = default;
};

struct Groups {
    int start, first, second, dispatch, cleanup, action;
    std::vector<int> branches1;
    std::vector<int> branches2;
};

inline Groups allocate(Mapping const& map, std::set<int> used) {
    used.insert({map.item1, map.item2, map.item3, map.original1, map.original2});
    used.insert(map.targets1.begin(), map.targets1.end());
    used.insert(map.targets2.begin(), map.targets2.end());
    int candidate = 1;
    auto next = [&] {
        while (used.contains(candidate)) ++candidate;
        if (candidate > 9999) throw std::runtime_error("Not enough free group IDs.");
        return candidate++;
    };
    Groups groups{next(), next(), next(), next(), next(), next(), {}, {}};
    for (std::size_t i = 0; i < map.targets1.size(); ++i) groups.branches1.push_back(next());
    for (std::size_t i = 0; i < map.targets2.size(); ++i) groups.branches2.push_back(next());
    return groups;
}

struct Objects {
    std::string data;
    int count = 0;
    int originX = 0;
    int originY = 0;

    void object(int type, int x, int y, int group, std::string const& properties) {
        data += "1," + std::to_string(type) + ",2," + std::to_string(x + originX)
             + ",3," + std::to_string(y + originY) + ",36,1";
        if (group) data += ",57," + std::to_string(group) + ",62,1,87,1";
        data += properties + ";";
        ++count;
    }

    static std::string field(int key, int value) {
        return "," + std::to_string(key) + "," + std::to_string(value);
    }

    void spawn(int x, int y, int group, int target, std::string extra = {}) {
        object(1268, x, y, group, field(51, target) + extra);
    }

    void check(int x, int y, int group, int item, int value, int target) {
        object(1811, x, y, group, field(51, target) + field(80, item)
               + field(77, value) + ",56,1");
    }

    void pickup(int x, int y, int group, int item, int value) {
        object(1817, x, y, group, field(80, item) + field(77, value) + ",139,1,449,1");
    }
};

inline Objects remapping(Mapping const& map, Groups const& groups, int x = 0, int y = 0) {
    Objects out;
    out.originX = x;
    out.originY = y;
    out.spawn(0, 30, groups.start, groups.first, ",63,0.0001");
    constexpr std::size_t pairsPerColumn = 100;
    constexpr int rowSpacing = 30;
    constexpr int columnSpacing = 90;
    auto width = [=](std::size_t count) {
        return static_cast<int>((count + pairsPerColumn - 1) / pairsPerColumn) * columnSpacing;
    };
    auto placePairs = [&](int left, std::vector<int> const& targets,
                          std::vector<int> const& branches, int checkGroup, int nextGroup,
                          int item, int original) {
        for (std::size_t i = 0; i < targets.size(); ++i) {
            int column = left + static_cast<int>(i / pairsPerColumn) * columnSpacing;
            int row = (static_cast<int>(i % pairsPerColumn) + 1) * rowSpacing;
            out.check(column, row, checkGroup, item, static_cast<int>(i) + 1, branches[i]);
            out.spawn(column + rowSpacing, row, branches[i], nextGroup,
                      Objects::field(442, original) + "." + std::to_string(targets[i]));
        }
    };

    int variable1Left = 30;
    int variable2Left = variable1Left + width(map.targets1.size());
    placePairs(variable1Left, map.targets1, groups.branches1, groups.first,
               groups.second, map.item1, map.original1);
    // Keep the Item 2 bypass outside the rows for the numbered pairs.
    out.check(variable2Left, 0, groups.second, map.item2, 0, groups.dispatch);
    placePairs(variable2Left, map.targets2, groups.branches2, groups.second,
               groups.dispatch, map.item2, map.original2);

    int cleanupLeft = variable2Left + (map.targets2.empty() ? columnSpacing : width(map.targets2.size()));
    out.spawn(cleanupLeft, 90, groups.dispatch, groups.cleanup, ",63,0.0001,581,1");
    out.pickup(cleanupLeft + 30, 90, groups.cleanup, map.item1, 0);
    out.pickup(cleanupLeft + 60, 90, groups.cleanup, map.item2, 0);
    out.pickup(cleanupLeft + 90, 90, groups.cleanup, map.item3, 0);
    return out;
}

inline Objects actions(Mapping const& map, Groups const& groups, int first, int second,
                       int selected, int x = 0, int y = 0) {
    Objects out;
    out.originX = x;
    out.originY = y;
    out.spawn(30, 30, 0, groups.start, ",11,1");
    out.pickup(90, 30, groups.start, map.item1, first);
    out.pickup(120, 30, groups.start, map.item2, second);
    out.pickup(150, 30, groups.start, map.item3, selected);
    out.check(210, 30, groups.dispatch, map.item3, selected, groups.action);
    // A targetless Spawn is a placeholder. Give the replacement trigger this group.
    out.spawn(240, 30, groups.action, 0);
    return out;
}
}
