#include <algorithm>
#include <iostream>
#include <limits>
#include <vector>

namespace {

struct Point {
    int x, y, z;
};

std::vector<int> minimumAssignment(const std::vector<int>& costs, int rows, int columns) {
    const int infinity = std::numeric_limits<int>::max() / 2;
    std::vector<int> rowPrice(rows + 1), columnPrice(columns + 1);
    std::vector<int> rowForColumn(columns + 1), previousColumn(columns + 1);
    std::vector<int> distance(columns + 1);
    std::vector<char> visited(columns + 1);
    for (int row = 1; row <= rows; ++row) {
        rowForColumn[0] = row;
        int col = 0;
        std::fill(visited.begin(), visited.end(), 0);
        std::fill(distance.begin(), distance.end(), infinity);
        while (rowForColumn[col] != 0) {
            visited[col] = true;
            const int matchedRow = rowForColumn[col];
            const auto* rowCosts = costs.data() + (matchedRow - 1) * columns;
            int delta = infinity;
            int closest = 0;
            for (int candidate = 1; candidate <= columns; ++candidate) {
                if (visited[candidate]) continue;
                const int cost = rowCosts[candidate - 1] - rowPrice[matchedRow] - columnPrice[candidate];
                if (cost < distance[candidate]) {
                    distance[candidate] = cost;
                    previousColumn[candidate] = col;
                }
                if (distance[candidate] < delta) {
                    delta = distance[candidate];
                    closest = candidate;
                }
            }
            for (int candidate = 0; candidate <= columns; ++candidate) {
                if (visited[candidate]) {
                    rowPrice[rowForColumn[candidate]] += delta;
                    columnPrice[candidate] -= delta;
                } else {
                    distance[candidate] -= delta;
                }
            }
            col = closest;
        }
        // Update the matching along the augmenting path.
        while (col != 0) {
            const int previous = previousColumn[col];
            rowForColumn[col] = rowForColumn[previous];
            col = previous;
        }
    }

    return rowForColumn;
}

// Reserve one distinct point for every point on the smaller shape. The Hungarian
// algorithm minimizes the cost of that reservation above the nearest-point cost.
std::vector<int> matchPoints(const std::vector<Point>& small, const std::vector<Point>& large) {
    const int rows = small.size(), columns = large.size();
    std::vector<int> costs(rows * columns), result(columns);
    for (int j = 0; j < columns; ++j) {
        int nearestCost = std::numeric_limits<int>::max();
        for (int i = 0; i < rows; ++i) {
            const int dx = small[i].x - large[j].x;
            const int dy = small[i].y - large[j].y;
            const int dz = small[i].z - large[j].z;
            const int cost = dx * dx + dy * dy + dz * dz;
            costs[i * columns + j] = cost;
            if (cost < nearestCost) {
                nearestCost = cost;
                result[j] = i;
            }
        }
        for (int i = 0; i < rows; ++i) costs[i * columns + j] -= nearestCost;
    }
    const auto reserved = minimumAssignment(costs, rows, columns);
    for (int j = 0; j < columns; ++j)
        if (reserved[j + 1]) result[j] = reserved[j + 1] - 1;
    return result;
}

} // namespace

int main() {
    int shapeCount;
    if (!(std::cin >> shapeCount) || shapeCount < 2) return 1;
    std::vector<std::vector<Point>> shapes(shapeCount);
    for (auto& shape : shapes) {
        int pointCount;
        if (!(std::cin >> pointCount) || pointCount < 1) return 1;
        shape.resize(pointCount);
        for (auto& p : shape)
            if (!(std::cin >> p.x >> p.y >> p.z)) return 1;
    }

    // Row high*(high-1)/2 + low also serves the reverse transition.
    for (int high = 1; high < shapeCount; ++high) {
        for (int low = 0; low < high; ++low) {
            const bool lowIsLarge = shapes[low].size() >= shapes[high].size();
            const auto& large = shapes[lowIsLarge ? low : high];
            const auto& small = shapes[lowIsLarge ? high : low];
            const auto mapping = matchPoints(small, large);
            for (int index : mapping) std::cout << index << ' ';
            std::cout << '\n';
        }
    }
}
