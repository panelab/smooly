#pragma once
#include "config.h"
#include <cmath>
#include <deque>
#include <utility>

// Count displacement from the press. Summing path length makes a resting hand
// cross the drag threshold on high-resolution mice, even if it never moved away.
struct DragStart {
    double x = 0, y = 0;
    bool feed(int dx, int dy, int zone) {
        x += dx;
        y += dy;
        return std::abs(x) + std::abs(y) >= zone;
    }
};

// Once the wheel claims a press, incidental motion cannot start a new drag.
inline bool dragLive(bool wheelUsed, bool dragging) { return dragging || !wheelUsed; }

// Custom wheel directions can mean unrelated commands. Keep each notch and its
// binding in order, even when another button takes over before the next frame.
class WheelActions {
public:
    struct Action { int action, combo; std::wstring text; };
    void push(const BtnMap& map, int notches) {
        const int slot = notches > 0 ? T_SUP : T_SDN;
        if (!map.act[slot]) return;
        while (notches && queue_.size() < 64) {
            queue_.push_back({map.act[slot], map.key[slot], map.txt[slot]});
            notches += notches > 0 ? -1 : 1;
        }
    }
    bool empty() const { return queue_.empty(); }
    void clear() { queue_.clear(); }
    Action pop() {
        Action a = std::move(queue_.front());
        queue_.pop_front();
        return a;
    }
private:
    std::deque<Action> queue_;
};
