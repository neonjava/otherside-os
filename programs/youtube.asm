; GMU OS browser handoff. Run YOUTUBE from the command line.
; Boots the first hard disk supplied by QEMU (BIOS drive 80h).
; The browser disk is a separate Linux installation; this program does
; not write to the current GMU OS floppy or the browser disk.

BITS 16
ORG 8000h

start:
    mov si, message
    call 0003h
    call 000Fh

    mov ax, 0003h
    int 10h
    xor ax, ax
    mov es, ax
    mov bx, 7C00h
    mov ah, 02h
    mov al, 01h
    xor ch, ch
    mov cl, 01h
    xor dh, dh
    mov dl, 80h
    int 13h
    jc failed

    cmp word [es:7DFEh], 0AA55h
    jne failed

    ; The boot sector expects BIOS state: DL holds its drive number,
    ; interrupts enabled, and execution at physical address 0000:7C00.
    cli
    xor ax, ax
    mov ds, ax
    mov ss, ax
    mov sp, 7C00h
    sti
    mov dl, 80h
    jmp 0000h:7C00h

failed:
    mov ax, 0003h
    int 10h
    mov si, error_message
    call 0003h
    call 000Fh
    ret

message db 'Starting browser system...', 0
error_message db 'Browser disk missing or not bootable.', 0
