/*
 * Source of sample.elf, the firmware image used by the ELF/DWARF tests.
 *
 * It never runs on a target. It only provides one variable of every kind the
 * parser has to understand. sample.elf is committed, so building the project
 * does not need an ARM compiler. After a change here, rebuild it in this folder:
 *
 *   arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 \
 *     -mfloat-abi=hard -std=c11 -Og -g -gdwarf-5 -ffreestanding -nostdlib \
 *     -fno-common "-ffile-prefix-map=$PWD=." -Wl,--build-id=none \
 *     -Wl,-Ttext=0x08000000 -Wl,-Tdata=0x20000000 -Wl,-e,Reset_Handler \
 *     sample.c -o sample.elf
 *
 * The prefix map keeps local paths out of the file.
 */
#include <stdint.h>

typedef enum {
    MODE_IDLE,
    MODE_RUN,
    MODE_FAULT = 10
} Mode;

typedef struct {
    float x;
    float y;
} Point;

typedef union {
    uint32_t raw;
    uint8_t bytes[4];
} Word;

typedef struct {
    uint8_t id;
    /* Three padding bytes: the offset of `position` must come from DWARF. */
    Point position;
    int16_t samples[4];
    Word status;
    Mode mode;
    uint32_t ready : 1;
    uint32_t channel : 5;
} Sensor;

volatile uint8_t g_u8 = 0x12;
volatile int32_t g_i32 = -5;
volatile float g_float = 1.5f;
volatile double g_double = 2.25;
volatile uint32_t g_zero;
volatile uint16_t g_matrix[2][3] = {{1, 2, 3}, {4, 5, 6}};
volatile Sensor g_sensor = {.id = 7, .position = {1.0f, 2.0f}, .mode = MODE_RUN};
volatile Sensor *g_sensor_ptr = &g_sensor;

static volatile uint32_t s_file_counter = 100;

static uint32_t update(uint32_t step)
{
    static volatile uint32_t s_local_counter = 200;

    s_local_counter += step;
    s_file_counter += step;
    return s_local_counter;
}

void Reset_Handler(void)
{
    for (;;) {
        g_zero = update(1);
        g_u8++;
        g_i32--;
        g_float += 0.5f;
        g_sensor_ptr->samples[0]++;
    }
}
