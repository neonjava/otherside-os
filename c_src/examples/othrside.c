/*
 * OTHERSIDE.C
 * Week 5 - C Application
 * UE25CS2304 Operating System PBL
 */

#include "gmuos.h"

__attribute__((used, noinline))
void gmu_main(void)
{
    gmu_clear();

    gmu_print("========================================");
    gmu_newline();
    gmu_print("            OTHERSIDE OS");
    gmu_newline();
    gmu_print("========================================");
    gmu_newline();
    gmu_newline();

    gmu_print("Week 5 - C Application");
    gmu_newline();
    gmu_print("Running C code inside GMU OS!");
    gmu_newline();
    gmu_newline();

    gmu_print("Base OS      : GMU OS / MikeOS");
    gmu_newline();
    gmu_print("Architecture : 16-bit x86");
    gmu_newline();
    gmu_print("Language     : C");
    gmu_newline();
    gmu_newline();

    gmu_print("Press any key to return...");
    gmu_newline();
    (void)gmu_wait_key();
}

GMU_C_ENTRY(gmu_main)
