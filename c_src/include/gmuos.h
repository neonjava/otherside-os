#ifndef GMUOS_H
#define GMUOS_H

typedef unsigned char  gmu_u8;
typedef unsigned short gmu_u16;
typedef unsigned int   gmu_u32;

#define GMU_OS_PRINT_STRING   0x0003u
#define GMU_OS_MOVE_CURSOR    0x0006u
#define GMU_OS_CLEAR_SCREEN   0x0009u
#define GMU_OS_PRINT_NEWLINE  0x000Fu
#define GMU_OS_WAIT_FOR_KEY   0x0012u
#define GMU_OS_CHECK_KEY      0x0015u
#define GMU_OS_SPEAKER_TONE   0x001Bu
#define GMU_OS_SPEAKER_OFF    0x001Eu
#define GMU_OS_PAUSE          0x0024u
#define GMU_OS_GET_TIME_STR   0x0054u
#define GMU_OS_GET_API_VER    0x0057u
#define GMU_OS_GET_DATE_STR   0x005Du
#define GMU_OS_SHOW_CURSOR    0x008Au
#define GMU_OS_HIDE_CURSOR    0x008Du

#define GMU_SCAN_UP     72
#define GMU_SCAN_LEFT   75
#define GMU_SCAN_RIGHT  77
#define GMU_SCAN_DOWN   80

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

/* Non-blocking key check: returns AX (AH = scan code, AL = ASCII char) or 0 if no key */
static inline gmu_u16 gmu_check_key(void)
{
    gmu_u16 key;

    __asm__ volatile (
        "movw $0x0015, %%bx\n\t"
        "callw *%%bx"
        : "=a" (key)
        :
        : "bx", "cx", "dx", "si", "di", "cc", "memory"
    );

    return key;
}

static inline void gmu_move_cursor(gmu_u8 row, gmu_u8 col)
{
    gmu_u16 dx = ((gmu_u16)row << 8) | (gmu_u16)col;

    __asm__ volatile (
        "movw %0, %%dx\n\t"
        "movw $0x0006, %%bx\n\t"
        "callw *%%bx"
        :
        : "rm" (dx)
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline void gmu_hide_cursor(void)
{
    __asm__ volatile (
        "movw $0x008d, %%bx\n\t"
        "callw *%%bx"
        :
        :
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline void gmu_show_cursor(void)
{
    __asm__ volatile (
        "movw $0x008a, %%bx\n\t"
        "callw *%%bx"
        :
        :
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline void gmu_speaker_tone(gmu_u16 freq)
{
    __asm__ volatile (
        "movw %0, %%ax\n\t"
        "movw $0x001b, %%bx\n\t"
        "callw *%%bx"
        :
        : "rm" (freq)
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline void gmu_speaker_off(void)
{
    __asm__ volatile (
        "movw $0x001e, %%bx\n\t"
        "callw *%%bx"
        :
        :
        : "ax", "bx", "cx", "dx", "si", "di", "cc", "memory"
    );
}

static inline gmu_u16 gmu_get_ticks(void)
{
    gmu_u16 ticks;

    __asm__ volatile (
        "xorw %%ax, %%ax\n\t"
        "int $0x1a\n\t"
        "movw %%dx, %0"
        : "=rm" (ticks)
        :
        : "ax", "cx", "dx", "cc", "memory"
    );

    return ticks;
}

/* Direct write of char + attribute to VGA text memory at 0xB800 */
static inline void gmu_put_cell(gmu_u8 row, gmu_u8 col, char ch, gmu_u8 attr)
{
    gmu_u16 off = ((gmu_u16)row * 80u + (gmu_u16)col) * 2u;
    gmu_u16 val = ((gmu_u16)attr << 8) | (gmu_u8)ch;

    __asm__ volatile (
        "pushw %%es\n\t"
        "movw $0xb800, %%ax\n\t"
        "movw %%ax, %%es\n\t"
        "movw %0, %%bx\n\t"
        "movw %1, %%ax\n\t"
        "movw %%ax, %%es:(%%bx)\n\t"
        "popw %%es"
        :
        : "rm" (off), "rm" (val)
        : "ax", "bx", "memory"
    );
}

static inline void gmu_put_str(gmu_u8 row, gmu_u8 col, const char *str, gmu_u8 attr)
{
    while (*str) {
        gmu_put_cell(row, col++, *str++, attr);
    }
}

/* Program entry. The kernel calls us with SS = 0 (its own stack) and
 * DS = 2000h. We switch to a private stack at 2000:FFF0 so SS = DS (pointers
 * to local variables then work), and restore the kernel's SS:ESP on return
 * so the CLI / desktop that launched us can continue safely. */
#define GMU_C_ENTRY(main_function) \
    gmu_u16 gmu_saved_ss = 1; \
    gmu_u32 gmu_saved_esp = 1; \
    __asm__ ( \
        ".section .text.start,\"ax\"\n" \
        ".globl _start\n" \
        "_start:\n" \
        "    movw %ss, gmu_saved_ss\n" \
        "    movl %esp, gmu_saved_esp\n" \
        "    cli\n" \
        "    movw %ds, %ax\n" \
        "    movw %ax, %ss\n" \
        "    movl $0x0000fff0, %esp\n" \
        "    sti\n" \
        "    calll " #main_function "\n" \
        "    cli\n" \
        "    movw gmu_saved_ss, %ss\n" \
        "    movl gmu_saved_esp, %esp\n" \
        "    sti\n" \
        "    retw\n" \
        ".text\n" \
    );

/* Read one 512-byte sector (LBA) from the disk we booted from - a floppy or
 * a USB stick - into seg:off. Kernel service 0x00D5 tells us the BIOS drive
 * and its geometry, so the same image works on both. Returns 1 on success. */
static inline int gmu_read_sector(gmu_u16 lba, gmu_u16 seg, gmu_u16 off)
{
    static gmu_u16 drive = 0xFFFF, spt = 18, heads = 2;
    gmu_u16 tries, cyl, head, sec;
    if (drive == 0xFFFF) {
        gmu_u16 a, c, d;
        __asm__ volatile ("movw $0x00D5, %%bx\n\tcallw *%%bx"
                          : "=a"(a), "=c"(c), "=d"(d) : : "bx", "si", "di", "cc", "memory");
        drive = d & 0xFF;
        if (c >= 1 && c <= 63) spt = c;
        if (a >= 1 && a <= 256) heads = a;
    }
    cyl = lba / (gmu_u16)(spt * heads);
    head = (lba / spt) % heads;
    sec = lba % spt + 1;
    for (tries = 0; tries < 4; tries++) {
        gmu_u16 ax = 0x0201;
        gmu_u16 cx = (gmu_u16)(((cyl & 0xFF) << 8) | ((cyl >> 2) & 0xC0) | sec);
        gmu_u16 dx = (gmu_u16)((head << 8) | drive);
        /* AX becomes 0 on success, FFFFh if the BIOS set carry (error) */
        __asm__ volatile ("pushw %%es\n\tpushl %%ebp\n\tmovw %[seg], %%es\n\t"
                          "stc\n\tint $0x13\n\tsbbw %%ax, %%ax\n\t"
                          "popl %%ebp\n\tpopw %%es"
                          : "+a"(ax), "+d"(dx)
                          : "b"(off), "c"(cx), [seg] "S"(seg)
                          : "memory", "cc");
        if (ax == 0) return 1;
        ax = 0;
        dx = drive;
        __asm__ volatile ("pushl %%ebp\n\tint $0x13\n\tpopl %%ebp"
                          : "+a"(ax), "+d"(dx) : : "memory", "cc");
    }
    return 0;
}

#endif
