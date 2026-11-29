#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace district {
constexpr int grid = 250;

// Four-way steps match the walkable grid, so a route cannot cut between two blocked corners.
struct StreetSearch {
    std::vector<int> cells;
    std::vector<int> parent;

    StreetSearch(const std::vector<uint8_t>& nav, int start, int goal = -1, int width = grid,
                 const std::vector<uint8_t>* edges = nullptr)
        : parent(nav.size(), -1) {
        if (start < 0 || start >= int(nav.size()) || !nav[start]) return;
        cells.push_back(start);
        parent[start] = start;
        for (std::size_t i = 0; i < cells.size(); ++i) {
            const int cell = cells[i];
            if (cell == goal) break;
            auto visit = [&](int next,int bit) {
                if ((!edges || ((*edges)[cell]&bit)) && nav[next] && parent[next] < 0) {
                    parent[next] = cell;
                    cells.push_back(next);
                }
            };
            if (cell % width > 0) visit(cell-1,1);
            if (cell % width < width-1) visit(cell+1,2);
            if (cell >= width) visit(cell-width,4);
            if (cell+width < int(nav.size())) visit(cell+width,8);
        }
    }

    // Keep the next street cell at the back so walking a route only pops visited cells.
    std::vector<int> routeTo(int goal) const {
        std::vector<int> route;
        if (goal < 0 || goal >= int(parent.size()) || parent[goal] < 0) return route;
        for (int cell = goal; parent[cell] != cell; cell = parent[cell])
            route.push_back(cell);
        return route;
    }
};
}
