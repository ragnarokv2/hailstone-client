// platform::InputState::release_keys: a key whose release the window never saw (Alt+Tab, a long zone load) is let go.
#include <doctest/doctest.h>

#include "platform/window.h"

using hailstone::platform::InputState;

TEST_CASE("Input state: release_keys lets go of held keys, or only of the modifiers") {
    InputState in;
    in.key_down[0x38] = true; // left Alt
    in.key_down[0x1d] = true; // left Ctrl
    in.key_down[0x11] = true; // W

    in.release_keys(true);
    CHECK_FALSE(in.key_down[0x38]);
    CHECK_FALSE(in.key_down[0x1d]);
    CHECK(in.key_down[0x11]);
    CHECK(in.key_released[0x38]);
    CHECK_FALSE(in.key_released[0x11]);
    REQUIRE(in.key_events.size() == 2);
    CHECK_FALSE(in.key_events[0].down);

    in.release_keys(false);
    CHECK_FALSE(in.key_down[0x11]);
    CHECK(in.key_released[0x11]);
    CHECK(in.key_events.size() == 3); // the modifiers were already up: no second release
}
