#ifndef GMUOS_H
#define GMUOS_H

typedef unsigned char  gmu_u8;
typedef unsigned short gmu_u16;
typedef unsigned int   gmu_u32;

#define GMU_OS_PRINT_STRING   0x0003u
#define GMU_OS_CLEAR_SCREEN   0x0009u
#define GMU_OS_PRINT_NEWLINE  0x000Fu
#define GMU_OS_WAIT_FOR_KEY   0x0012u
#define GMU_OS_GET_TIME_STR   0x0054u
#define GMU_OS_GET_API_VER    0x0057u
#define GMU_OS_GET_DATE_STR   0x005Du

static inline gmu_u16 gmu_offset(const void *p)
{
    return (gmu_u16)((gmu_u32)p & 0xFFFFu);
}

static inline void gmu_print(const char *text)
{
    gmu_u16 off = gmu_offset(text);

    __asm__ volatile (
        "movw %0, %%si\n\t"
        "movw $0x0003, %%bx\n\t"
        "callw *%%bx"
        :
        : "rm" (off)
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline void gmu_newline(void)
{
    __asm__ volatile (
        "movw $0x000f, %%bx\n\t"
        "callw *%%bx"
        :
        :
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline void gmu_clear(void)
{
    __asm__ volatile (
        "movw $0x0009, %%bx\n\t"
        "callw *%%bx"
        :
        :
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline gmu_u16 gmu_wait_key(void)
{
    gmu_u16 key;

    __asm__ volatile (
        "movw $0x0012, %%bx\n\t"
        "callw *%%bx"
        : "=a" (key)
        :
        : "bx", "cx", "dx", "si", "di", "cc", "memory"
    );

    return key;
}

/* Week 6: Return MikeOS API version from AL. */
static inline gmu_u8 gmu_get_api_version(void)
{
    gmu_u16 result;

    __asm__ volatile (
        "movw $0x0057, %%bx\n\t"
        "callw *%%bx"
        : "=a" (result)
        :
        : "bx", "cx", "dx", "si", "di", "cc", "memory"
    );

    return (gmu_u8)(result & 0x00FF);
}

/* Week 6: BX points to destination buffer. */
static inline void gmu_get_time(char *buffer)
{
    gmu_u16 off = gmu_offset(buffer);

    __asm__ volatile (
        "movw %0, %%bx\n\t"
        "movw $0x0054, %%ax\n\t"
        "callw *%%ax"
        :
        : "rm" (off)
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

/* Week 6: BX points to destination buffer. */
static inline void gmu_get_date(char *buffer)
{
    gmu_u16 off = gmu_offset(buffer);

    __asm__ volatile (
        "movw %0, %%bx\n\t"
        "movw $0x005d, %%ax\n\t"
        "callw *%%ax"
        :
        : "rm" (off)
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

#define GMU_C_ENTRY(main_function) \
    __attribute__((naked, section(".text.start"), used)) \
    void _start(void) { \
        __asm__ volatile ( \
            "popw %ax\n\t" \
            "movl $0x0000fff0, %esp\n\t" \
            "pushw %ax\n\t" \
            "calll " #main_function "\n\t" \
            "retw\n\t" \
        ); \
    }

/* Week 8 - C filesystem API wrapper
 *
 * MikeOS service 0x0042 = os_get_file_list
 * AX = destination buffer
 * BX = maximum buffer size
 */
static inline void gmu_get_file_list(char *buffer)
{
    gmu_u16 off = gmu_offset(buffer);

    __asm__ volatile (
        "movw %0, %%ax\n\t"
        "movw $1024, %%bx\n\t"
        "movw $0x0042, %%dx\n\t"
        "callw *%%dx"
        :
        : "rm" (off)
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

#endif
