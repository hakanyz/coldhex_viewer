/*
 * Source of sample_text.elf: characters and texts, and byte arrays that are
 * not text. See sample.c for how the fixtures are used and rebuilt.
 */
#include <stdint.h>

typedef char Name[8];

typedef struct {
    Name name;
    uint32_t id;
} Device;

volatile char g_letter = 'A';
volatile char g_text[16] = "ready";
volatile char g_long[300] = "long";
volatile char g_names[2][8] = {"one", "two"};
volatile Device g_device = {"probe", 7};
const char g_version[] = "v1.0";
volatile uint8_t g_bytes[4] = {65, 66, 67, 0};
volatile int8_t g_signed[4] = {1, 2, 3, 4};

void Reset_Handler(void)
{
    for (;;) {
        g_letter = g_version[0];
        g_text[0] = g_long[0] = g_names[0][0] = g_device.name[0] = g_letter;
        g_bytes[0]++;
        g_signed[0]++;
    }
}
