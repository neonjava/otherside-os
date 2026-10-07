/*
 * GMUINFO.C
 * Week 6 - Runtime System Information
 * UE25CS2304 Operating System PBL
 */

#include "gmuos.h"

static void print_number(gmu_u16 number)
{
    char text[6];
    int i = 0;
    int j;

    if (number == 0) {
        gmu_print("0");
        return;
    }

    while (number > 0) {
        text[i++] = (char)('0' + (number % 10));
        number /= 10;
    }

    for (j = 0; j < i / 2; j++) {
        char temp = text[j];
        text[j] = text[i - j - 1];
        text[i - j - 1] = temp;
    }

    text[i] = 0;
    gmu_print(text);
}

__attribute__((used, noinline))
void gmu_main(void)
{
    char time_string[16];
    char date_string[20];
    gmu_u8 api_version;

    gmu_clear();

    api_version = gmu_get_api_version();
    gmu_get_time(time_string);
    gmu_get_date(date_string);

    gmu_print("========================================");
    gmu_newline();
    gmu_print("       OTHERSIDE OS - SYSINFO");
    gmu_newline();
    gmu_print("========================================");
    gmu_newline();
    gmu_newline();

    gmu_print("Base System  : MikeOS 4.7.0");
    gmu_newline();

    gmu_print("Architecture : 16-bit x86");
    gmu_newline();

    gmu_print("Load Address : 0x8000");
    gmu_newline();

    gmu_print("API Version  : ");
    print_number(api_version);
    gmu_newline();

    gmu_print("Current Time : ");
    gmu_print(time_string);
    gmu_newline();

    gmu_print("Current Date : ");
    gmu_print(date_string);
    gmu_newline();

    gmu_newline();
    gmu_print("Kernel API services:");
    gmu_newline();

    gmu_print("Time         : 0x0054");
    gmu_newline();

    gmu_print("API Version  : 0x0057");
    gmu_newline();

    gmu_print("Date         : 0x005D");
    gmu_newline();

    gmu_newline();
    gmu_print("Press any key to return...");
    gmu_newline();

    (void)gmu_wait_key();
}

GMU_C_ENTRY(gmu_main)
