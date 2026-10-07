#include "gmuos.h"

static char files[1024];

static gmu_u16 count_files(char *list)
{
    gmu_u16 i = 0;
    gmu_u16 count = 0;

    if (list[0] == 0)
        return 0;

    count = 1;

    while (list[i] != 0) {
        if (list[i] == ',')
            count++;
        i++;
    }

    return count;
}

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
        text[i++] = '0' + (number % 10);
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
    char time[16];
    char date[20];
    gmu_u16 file_count;

    gmu_clear();

    gmu_get_time(time);
    gmu_get_date(date);
    gmu_get_file_list(files);

    file_count = count_files(files);

    gmu_print("========================================");
    gmu_newline();
    gmu_print("       OTHERSIDE OS DASHBOARD");
    gmu_newline();
    gmu_print("========================================");
    gmu_newline();
    gmu_newline();

    gmu_print("System       : OtherSide OS");
    gmu_newline();

    gmu_print("Architecture : 16-bit x86");
    gmu_newline();

    gmu_print("Status       : ONLINE");
    gmu_newline();
    gmu_newline();

    gmu_print("Current Time : ");
    gmu_print(time);
    gmu_newline();

    gmu_print("Current Date : ");
    gmu_print(date);
    gmu_newline();
    gmu_newline();

    gmu_print("Files on Disk: ");
    print_number(file_count);
    gmu_newline();

    gmu_print("Kernel Guard : ENABLED");
    gmu_newline();
    gmu_newline();

    gmu_print("Features:");
    gmu_newline();

    gmu_print("[OK] Custom CLI");
    gmu_newline();

    gmu_print("[OK] C Application Layer");
    gmu_newline();

    gmu_print("[OK] Kernel File API");
    gmu_newline();

    gmu_print("[OK] KERNEL.BIN Protection");
    gmu_newline();
    gmu_newline();

    gmu_print("       OTHER SIDE // BUILD 0.1");
    gmu_newline();
    gmu_newline();

    gmu_print("Press any key to return...");
    gmu_newline();

    (void)gmu_wait_key();
}

GMU_C_ENTRY(gmu_main)
