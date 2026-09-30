/*
 * ODDEVEN.C
 * Odd or Even Program
 * GMU OS - C Application
 */

#include "gmuos.h"

__attribute__((used, noinline))
void gmu_main(void)
{
    gmu_u16 key;
    char digit;

    gmu_clear();

    gmu_print("================================");
    gmu_newline();
    gmu_print("       ODD OR EVEN CHECKER");
    gmu_newline();
    gmu_print("================================");
    gmu_newline();
    gmu_newline();

    gmu_print("Enter a digit (0-9): ");

    key = gmu_wait_key();
    digit = (char)(key & 0x00FF);

    gmu_newline();
    gmu_newline();

    if (digit < '0' || digit > '9') {
        gmu_print("Invalid input!");
        gmu_newline();
        gmu_print("Please enter a digit from 0 to 9.");
    }
    else if ((digit - '0') % 2 == 0) {
        gmu_print("The number is EVEN.");
    }
    else {
        gmu_print("The number is ODD.");
    }

    gmu_newline();
    gmu_newline();
    gmu_print("Press any key to return...");
    (void)gmu_wait_key();
}

GMU_C_ENTRY(gmu_main)
