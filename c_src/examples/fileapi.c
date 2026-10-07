/*
 * FILEAPI.C
 * Week 8 - C API Wrapper Demonstration
 * UE25CS2304 Operating System PBL
 */

#include "gmuos.h"

static char file_list[1024];

__attribute__((used, noinline))
void gmu_main(void)
{
    gmu_clear();

    gmu_print("========================================");
    gmu_newline();
    gmu_print("       OTHERSIDE OS - FILE API");
    gmu_newline();
    gmu_print("========================================");
    gmu_newline();
    gmu_newline();

    gmu_print("Requesting files from OS kernel...");
    gmu_newline();
    gmu_newline();

    gmu_get_file_list(file_list);

    gmu_print("Files returned by kernel:");
    gmu_newline();
    gmu_newline();

    gmu_print(file_list);

    gmu_newline();
    gmu_newline();
    gmu_print("C API Wrapper : gmu_get_file_list()");
    gmu_newline();
    gmu_print("Kernel Service: os_get_file_list");
    gmu_newline();

    gmu_newline();
    gmu_print("Press any key to return...");
    gmu_newline();

    (void)gmu_wait_key();
}

GMU_C_ENTRY(gmu_main)
