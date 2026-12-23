/*
 * Source of sample_cpp.elf: C++ scopes, inheritance and code that the linker
 * discards. See sample.c.
 */
#include <stdint.h>

namespace app {

struct Base
{
    uint32_t id;
};

class Motor : public Base
{
public:
    static uint32_t s_count;

    void start();

    int16_t speed;
    Motor *next;
};

uint32_t Motor::s_count = 3;
Motor g_motor;

namespace detail {
volatile uint8_t g_level = 9;
}

void Motor::start()
{
    static uint32_t s_starts;
    s_starts++;
    s_count++;
    speed = static_cast<int16_t>(s_starts);
    next = this;
    id = detail::g_level;
}

} // namespace app

extern const uint32_t g_table[3] = {10, 20, 30};

// Nothing uses these two, so the linker removes them.
volatile uint32_t g_discarded = 1;
void discardedFunction()
{
    g_discarded = 2;
}

extern "C" void Reset_Handler()
{
    for (;;) {
        app::g_motor.start();
        app::detail::g_level = static_cast<uint8_t>(g_table[app::g_motor.id % 3]);
    }
}
