#include "Reorder.h"
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
bool near(float a, float b) { return std::abs(a - b) < .01f; }
}

void reorderTests() {
    Reorder drag;
    check(!drag.advance(1000), "idle reorder needs no timer");
    drag.begin(4, 0);
    drag.move(54, 10, 1000);
    check(drag.target() == 0 && near(drag.offset(0), 44), "pointer grip and neighbor midpoint");
    drag.move(55, 10, 1010);
    check(drag.target() == 1 && near(drag.offset(1), 0), "crossing starts neighbor at its displayed position");
    drag.advance(1080);
    check(near(drag.offset(1), -38 * .875f), "140 ms cubic ease-out midpoint");
    drag.move(110, 10, 1080);
    check(drag.target() == 2 && near(drag.offset(2), 0), "second neighbor starts independently");
    drag.finish(true, 1080);
    check(!drag.dragging() && drag.lifted() == 2 && near(drag.offset(2), 24), "drop transfers visual position to new identity index");
    check(drag.advance(1130) && near(drag.offset(2), 3), "lifted row settles in 100 ms");
    check(!drag.advance(1220) && drag.lifted() == -1 && near(drag.offset(2), 0), "drop converges and timer stops");

    drag.begin(3, 2);
    drag.move(-90, 12, 2000);
    check(drag.target() == 0 && near(drag.offset(2), -76), "lifted row clamps at first slot");
    drag.advance(2070);
    drag.finish(false, 2070);
    check(drag.lifted() == 2 && near(drag.offset(0), 38 * .875f), "cancel retains order and current positions");
    check(drag.advance(2120) && near(drag.offset(2), -9.5f), "cancel eases lifted row back to origin");
    check(!drag.advance(2210) && near(drag.offset(0), 0), "cancel stops after siblings return");

    drag.begin(3, 1);
    drag.move(200, 17, 3000);
    check(drag.target() == 2 && near(drag.offset(1), 38), "lifted row clamps at last slot");
    drag.move(10, 17, 3070);
    check(drag.target() == 0 && near(drag.offset(2), -38 * .875f), "reversing preserves neighbor continuity");
    drag.finish(true, 3070);
    check(drag.lifted() == 0 && near(drag.offset(0), 0) && near(drag.offset(1), -38), "upward reorder carries positions with accounts");
    check(!drag.advance(3210), "upward reorder settles");
}
