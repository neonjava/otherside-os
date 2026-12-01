; ==================================================================
; MikeOS -- The Mike Operating System kernel
; Copyright (C) 2006 - 2019 MikeOS Developers -- see doc/LICENSE.TXT
; GMU OS derivative learning edition: GM University, Davanagere, 2026
;
; COMMAND LINE INTERFACE
; ==================================================================


os_command_line:
	cmp byte [cli_oneshot], 0	; Launched from the desktop? Skip banner
	jne get_cmd

	call os_clear_screen

	mov si, version_msg
	call os_print_string
	mov si, help_text
	call os_print_string


get_cmd:				; Main processing loop
	mov di, command			; Clear single command buffer
	mov cx, 32
	rep stosb

	cmp byte [cli_oneshot], 1	; Desktop asked us to run one command
	je .oneshot_run
	cmp byte [cli_oneshot], 2	; ...and that command has finished
	je .oneshot_done

	mov si, prompt			; Main loop; prompt for input
	call os_print_string

	mov ax, input			; Get command string from user
	mov bx, 64
	call os_input_string

	call os_print_newline
	jmp .process

.oneshot_run:
	mov byte [cli_oneshot], 2
	mov byte [cli_quiet], 0
	mov si, cli_oneshot_cmd
	cmp byte [si], '!'		; '!CMD' = quiet: no echo, no key wait
	jne .oneshot_copy
	mov byte [cli_quiet], 1
	inc si
.oneshot_copy:
	mov di, input
	call os_string_copy
	cmp byte [cli_quiet], 1
	je .process
	mov si, prompt			; Echo it so it looks like it was typed
	call os_print_string
	mov si, input
	call os_print_string
	call os_print_newline
	jmp .process

.oneshot_done:
	mov byte [cli_oneshot], 0
	cmp byte [cli_quiet], 1
	je .oneshot_quiet
	call os_print_newline
	mov si, oneshot_return_msg
	call os_print_string
	call os_wait_for_key
.oneshot_quiet:
	ret				; Back to the desktop

.process:
	mov ax, input			; Remove trailing spaces
	call os_string_chomp

	mov si, input			; If just enter pressed, prompt again
	cmp byte [si], 0
	je get_cmd

	mov si, input			; Separate out the individual command
	mov al, ' '
	call os_string_tokenize

	mov word [param_list], di	; Store location of full parameters

	mov si, input			; Store copy of command for later modifications
	mov di, command
	call os_string_copy



	; First, let's check to see if it's an internal command...

	mov ax, input
	call os_string_uppercase

	mov si, input

	mov di, exit_string		; 'EXIT' entered?
	call os_string_compare
	jc near exit

	mov di, help_string		; 'HELP' entered?
	call os_string_compare
	jc near print_help

	mov di, about_string		; 'ABOUT' entered?
	call os_string_compare
	jc near print_about

	mov di, cls_string		; 'CLS' entered?
	call os_string_compare
	jc near clear_screen

	mov di, dir_string		; 'DIR' entered?
	call os_string_compare
	jc near list_directory

	mov di, ver_string		; 'VER' entered?
	call os_string_compare
	jc near print_ver

	mov di, time_string		; 'TIME' entered?
	call os_string_compare
	jc near print_time

	mov di, date_string		; 'DATE' entered?
	call os_string_compare
	jc near print_date

	mov di, cat_string		; 'CAT' entered?
	call os_string_compare
	jc near cat_file

	mov di, del_string		; 'DEL' entered?
	call os_string_compare
	jc near del_file

	mov di, copy_string		; 'COPY' entered?
	call os_string_compare
	jc near copy_file

	mov di, ren_string		; 'REN' entered?
	call os_string_compare
	jc near ren_file

	mov di, size_string		; 'SIZE' entered?
	call os_string_compare
	jc near size_file

	mov di, motd_string		; 'MOTD' entered?
	call os_string_compare
	jc near print_motd

	mov di, list_string		; 'LS' entered?
	call os_string_compare
	jc dir_list


	        mov di, faah_string             ; 'FAAH' entered?
        call os_string_compare
        jc near play_faah

        mov di, external_faah_string
        call os_string_compare
        jc near play_external_faah

        mov di, otherside_video_string
        call os_string_compare
        jc near play_otherside_video

        mov di, bootdebian_string       ; 'BOOTDEBIAN' entered?
        call os_string_compare
        jc near boot_debian

; If the user hasn't entered any of the above commands, then we
	; need to check for an executable file -- .BIN or .BAS, and the
	; user may not have provided the extension

	mov ax, command
	call os_string_uppercase
	call os_string_length


	; If the user has entered, say, MEGACOOL.BIN, we want to find that .BIN
	; bit, so we get the length of the command, go four characters back to
	; the full stop, and start searching from there

	mov si, command
	add si, ax

	sub si, 4

	mov di, bin_extension		; Is there a .BIN extension?
	call os_string_compare
	jc bin_file

	mov di, bas_extension		; Or is there a .BAS extension?
	call os_string_compare
	jc bas_file

	mov di, pcx_extension		; Or is there a .PCX extension?
	call os_string_compare
	jc total_fail

	jmp no_extension


bin_file:
	mov ax, command
	mov bx, 0
	mov cx, 32768
	call os_load_file
	jc total_fail

execute_bin:
	mov si, command
	mov di, kern_file_string
	mov cx, 6
	call os_string_strincmp
	jc no_kernel_allowed

	mov ax, 0			; Clear all registers
	mov bx, 0
	mov cx, 0
	mov dx, 0
	mov word si, [param_list]
	mov di, 0

	call 32768			; Call the external program

	jmp get_cmd			; When program has finished, start again



bas_file:
	mov ax, command
	mov bx, 0
	mov cx, 32768
	call os_load_file
	jc total_fail

	mov ax, 32768
	mov word si, [param_list]
	call os_run_basic

	jmp get_cmd



no_extension:
	mov ax, command
	call os_string_length

	mov si, command
	add si, ax

	mov byte [si], '.'
	mov byte [si+1], 'B'
	mov byte [si+2], 'I'
	mov byte [si+3], 'N'
	mov byte [si+4], 0

	mov ax, command
	mov bx, 0
	mov cx, 32768
	call os_load_file
	jc try_bas_ext

	jmp execute_bin


try_bas_ext:
	mov ax, command
	call os_string_length

	mov si, command
	add si, ax
	sub si, 4

	mov byte [si], '.'
	mov byte [si+1], 'B'
	mov byte [si+2], 'A'
	mov byte [si+3], 'S'
	mov byte [si+4], 0

	jmp bas_file



total_fail:
	mov si, invalid_msg
	call os_print_string

	jmp get_cmd


no_kernel_allowed:
	mov si, kern_warn_msg
	call os_print_string

	jmp get_cmd


; ------------------------------------------------------------------

print_about:
	mov si, about_text
	call os_print_string
	jmp get_cmd

; ------------------------------------------------------------------

print_motd:
	mov si, motd_text
	call os_print_string
	jmp get_cmd

; ------------------------------------------------------------------

print_help:
	mov si, help_text
	call os_print_string
	jmp get_cmd


; ------------------------------------------------------------------

clear_screen:
	call os_clear_screen
	jmp get_cmd


; ------------------------------------------------------------------

print_time:
	mov bx, tmp_string
	call os_get_time_string
	mov si, bx
	call os_print_string
	call os_print_newline
	jmp get_cmd


; ------------------------------------------------------------------

print_date:
	mov bx, tmp_string
	call os_get_date_string
	mov si, bx
	call os_print_string
	call os_print_newline
	jmp get_cmd


; ------------------------------------------------------------------

print_ver:
	mov si, version_msg
	call os_print_string
	jmp get_cmd


; ------------------------------------------------------------------

kern_warning:
	mov si, kern_warn_msg
	call os_print_string
	jmp get_cmd


; ------------------------------------------------------------------

list_directory:
        mov si, dir_header
        call os_print_string
        call os_print_newline
        call os_print_newline

        mov cx, 0                       ; File separator counter

        mov ax, dirlist                 ; Get list of files on disk
        call os_get_file_list

        mov si, dirlist

        cmp byte [si], 0                ; Empty directory?
        je .empty_directory

.set_column:
        call os_get_cursor_pos

        mov ax, cx
        and al, 0x03
        mov bl, 20
        mul bl

        mov dl, al
        call os_move_cursor

        mov ah, 0Eh                     ; BIOS teletype function

.next_char:
        lodsb

        cmp al, ','
        je .next_filename

        cmp al, 0
        je .done

        int 10h
        jmp .next_char

.next_filename:
        inc cx

        mov ax, cx
        and ax, 03h

        cmp ax, 0                       ; New line every 4th filename
        jne .set_column

        call os_print_newline
        jmp .set_column

.done:
        inc cx                          ; Final filename has no comma

        call os_print_newline
        call os_print_newline

        mov si, dir_separator
        call os_print_string
        call os_print_newline

        mov si, dir_count_msg
        call os_print_string

        mov ax, cx
        call os_int_to_string
        mov si, ax
        call os_print_string
        call os_print_newline

        mov si, dir_separator
        call os_print_string
        call os_print_newline

        jmp get_cmd

.empty_directory:
        mov si, dir_empty_msg
        call os_print_string
        call os_print_newline
        jmp get_cmd

; ------------------------------------------------------------------

cat_file:
	mov word si, [param_list]
	call os_string_parse
	cmp ax, 0			; Was a filename provided?
	jne .filename_provided

	mov si, nofilename_msg		; If not, show error message
	call os_print_string
	jmp get_cmd

.filename_provided:
	call os_file_exists		; Check if file exists
	jc .not_found

	mov cx, 32768			; Load file into second 32K
	call os_load_file

	mov word [file_size], bx

	cmp bx, 0			; Nothing in the file?
	je get_cmd

	mov si, 32768
	mov ah, 0Eh			; int 10h teletype function
.loop:
	lodsb				; Get byte from loaded file

	cmp al, 0Ah			; Move to start of line if we get a newline char
	jne .not_newline

	call os_get_cursor_pos
	mov dl, 0
	call os_move_cursor

.not_newline:
	int 10h				; Display it
	dec bx				; Count down file size
	cmp bx, 0			; End of file?
	jne .loop

	jmp get_cmd

.not_found:
	mov si, notfound_msg
	call os_print_string
	jmp get_cmd


; ------------------------------------------------------------------

del_file:
	mov word si, [param_list]
	call os_string_parse
	cmp ax, 0			; Was a filename provided?
	jne .filename_provided

	mov si, nofilename_msg		; If not, show error message
	call os_print_string
	jmp get_cmd

.filename_provided:
        ; Week 9 - Check protected system file
        call os_string_uppercase
        mov si, ax
        mov di, .protected_filename
        call os_string_compare
        jc .protected

	call os_remove_file
	jc .failure

	mov si, .success_msg
	call os_print_string
	mov si, ax
	call os_print_string
	call os_print_newline
	jmp get_cmd

.protected:
        mov si, .protected_msg
        call os_print_string
        call os_print_newline
        jmp get_cmd

.protected_filename:
        db 'KERNEL.BIN', 0

.protected_msg:
        db 'PROTECTED: KERNEL.BIN cannot be deleted!', 0

.failure:
	mov si, .failure_msg
	call os_print_string
	jmp get_cmd


	.success_msg	db 'Deleted file: ', 0
	.failure_msg	db 'Could not delete file - does not exist or write protected', 13, 10, 0


; ------------------------------------------------------------------

size_file:
	mov word si, [param_list]
	call os_string_parse
	cmp ax, 0			; Was a filename provided?
	jne .filename_provided

	mov si, nofilename_msg		; If not, show error message
	call os_print_string
	jmp get_cmd

.filename_provided:
	call os_get_file_size
	jc .failure

	mov si, .size_msg
	call os_print_string

	mov ax, bx
	call os_int_to_string
	mov si, ax
	call os_print_string
	call os_print_newline
	jmp get_cmd


.failure:
	mov si, notfound_msg
	call os_print_string
	jmp get_cmd


	.size_msg	db 'Size (in bytes) is: ', 0


; ------------------------------------------------------------------

copy_file:
	mov word si, [param_list]
	call os_string_parse
	mov word [.tmp], bx

	cmp bx, 0			; Were two filenames provided?
	jne .filename_provided

	mov si, nofilename_msg		; If not, show error message
	call os_print_string
	jmp get_cmd

.filename_provided:
	mov dx, ax			; Store first filename temporarily
	mov ax, bx
	call os_file_exists
	jnc .already_exists

	mov ax, dx
	mov cx, 32768
	call os_load_file
	jc .load_fail

	mov cx, bx
	mov bx, 32768
	mov word ax, [.tmp]
	call os_write_file
	jc .write_fail

	mov si, .success_msg
	call os_print_string
	jmp get_cmd

.load_fail:
	mov si, notfound_msg
	call os_print_string
	jmp get_cmd

.write_fail:
	mov si, writefail_msg
	call os_print_string
	jmp get_cmd

.already_exists:
	mov si, exists_msg
	call os_print_string
	jmp get_cmd


	.tmp		dw 0
	.success_msg	db 'File copied successfully', 13, 10, 0


; ------------------------------------------------------------------

ren_file:
	mov word si, [param_list]
	call os_string_parse

	cmp bx, 0			; Were two filenames provided?
	jne .filename_provided

	mov si, nofilename_msg		; If not, show error message
	call os_print_string
	jmp get_cmd

.filename_provided:
	mov cx, ax			; Store first filename temporarily
	mov ax, bx			; Get destination
	call os_file_exists		; Check to see if it exists
	jnc .already_exists

	mov ax, cx			; Get first filename back
	call os_rename_file
	jc .failure

	mov si, .success_msg
	call os_print_string
	jmp get_cmd

.already_exists:
	mov si, exists_msg
	call os_print_string
	jmp get_cmd

.failure:
	mov si, .failure_msg
	call os_print_string
	jmp get_cmd


	.success_msg	db 'File renamed successfully', 13, 10, 0
	.failure_msg	db 'Operation failed - file not found or invalid filename', 13, 10, 0


; =====================================================================

ParaPerEntry	equ 2			; 32 bytes/entry => 2 paragraphs

dir_list:
	push es
	pusha

	call disk_read_root_dir
	jnc .cont1
	mov si, .readfail_msg
	call os_print_string
	jmp short .done

  .cont1:
;	mov di, bx			; ES:DI points to directory buffer
	mov di, disk_buffer		; ES:DI points to directory buffer

  .outer_loop:
	mov si, .header_msg
	call os_print_string
	mov cx, 20

  .page_loop:
	mov al, [es:di+11]		; get attributes
	cmp al, 0x0f			; Win marker
	je .next_entry

	test al, 0x18			; directory or volume label => skip
	jnz .next_entry

	mov al, [es:di]			; first char of name
	cmp al, 0			; first unused, should be unused here to end
	je .done

	cmp al, 0x5e			; skip deleted
	je .next_entry

	cmp al, ' '			; skip if starts with space or control (Win UTF-8?)
	jle .next_entry

	cmp al, '~'			; skip if not normal 7-bit ASCII
	jae .next_entry

	cmp al, '.'			; skip if '.' or '..'
	je .next_entry

	call dir_entry_dump		; ES:DI points to entry
	dec cx

  .next_entry:
	mov dx, es
	add dx, ParaPerEntry
	mov es, dx

	cmp cx, 0
	jne .page_loop

  .cont2:
	mov si, .footer_msg
	call os_print_string
	call os_wait_for_key
	cmp al, 27			; was key <esc>?
	je .done
	call os_clear_screen
	jmp .outer_loop

  .done:
	call os_print_newline
	popa
	pop es
	jmp get_cmd


	.readfail_msg	db 'Unable to read disk directory', 0
	.header_msg	db '    Name         attr         created          last write      first     bytes', 13, 10, 0
	.footer_msg	db 'Press key for next page', 0


; ---------------------------------------------------------------------
; listing helper subroutines

; ------------------------------------------------------------------
; dir_entry_dump -- print out the contents of a directory entry
;   output must correspond to header (above)
; IN: ES:DI = points to directory entry
; OUT: no changes

dir_entry_dump:
	pusha

	call type_name
	call os_get_cursor_pos		; line up columns
	mov dl, 15
	call os_move_cursor

	mov bh, [es:di+11]		; display attributes
	mov ax, 0x0e2e			; '.'
	test bh, 0x80			; reserved (should not be set)
	jz .attr1
	mov al, '*'
  .attr1:
	int 10h
	mov ax, 0x0e2e
	test bh, 0x40			; internal only (should not be set)
	jz .attr2
	mov al, '*'
  .attr2:
	int 10h
	mov ax, 0x0e2e
	test bh, 0x20
	jz .attr3
	mov al, 'A'			; archive
  .attr3:
	int 10h
	mov ax, 0x0e2e
	test bh, 0x10
	jz .attr4
	mov al, 'D'			; subdirectory
  .attr4:
	int 10h
	mov ax, 0x0e2e
	test bh, 8
	jz .attr5
	mov al, 'V'			; volume ID
  .attr5:
	int 10h
	mov ax, 0x0e2e
	test bh, 4
	jz .attr6
	mov al, 'S'			; system
  .attr6:
	int 10h
	mov ax, 0x0e2e
	test bh, 2
	jz .attr7
	mov al, 'H'			; hidden
  .attr7:
	int 10h
	mov ax, 0x0e2e
	test bh, 1
	jz .attr8
	mov al, 'R'			; read only
  .attr8:
	int 10h
	call os_print_space
	call os_print_space		; at column 25?

	mov dx, [es:di+16]		; created date & time (US and 24-hr format)
	call type_date
	call os_print_space
	mov dx, [es:di+14]
	call type_time
	call os_print_space
	call os_print_space		; at column 44?

	mov dx, [es:di+24]		; last written date & time (US and 24-hr format)
	call type_date
	call os_print_space
	mov dx, [es:di+22]
	call type_time			; at column 61?

	mov ax, [es:di+26]		; starting cluster
	call os_int_to_string
	mov si, ax
	call os_string_length
	neg ax
	add ax, 7			; 2 space separation + 5 characters, max.
	mov cx, ax
	jle .cluster_left
  .loop1:
	call os_print_space
	loop .loop1
  .cluster_left:
	call os_print_string

	mov dx, [es:di+30]		; file size (bytes)
	mov ax, [es:di+28]
	push es
	push ds
	pop es				; ES = DS = program seg
	push di
	mov bx, 10
	mov di, .number
	call os_long_int_to_string
	mov si, di
	mov ax, di
	call os_string_length
	neg ax
	add ax, 10			; 2 space separation + 8 characters, max.
	mov cx, ax
	jle .size_left
  .loop2:
	call os_print_space
	loop .loop2
  .size_left:
	call os_print_string
	call os_print_newline
	pop di
	pop es				; ES = directory seg

	popa
	ret

	.number		times 13 db 0

; ---------------------------------------------------------------------
; Type directory format time and print in 24-hr format (hh:mm:ss)
; There is a normal 2 second granularity
; IN: DX = time number
type_time:
	pusha

	mov ax, dx
	shr ax, 11			; 11 (start in word)
	cmp al, 10			; always 'hh'
	jae .hh
	push ax
	mov ax, 0x0e30			; '0'
	int 10h
	pop ax
  .hh:
	call os_int_to_string
	mov si, ax
	call os_print_string
	mov ax, 0x0e3a			; ':'
	int 10h

	mov ax, dx
	shr ax, 5			; 5 bits for seconds/2
	and ax, 0x3f			; 6 bits for minutes
	cmp al, 10
	jae .mm
	push ax
	mov ax, 0x0e30
	int 10h
	pop ax
  .mm:
	call os_int_to_string
	mov si, ax
	call os_print_string
	mov ax, 0x0e3a
	int 10h

	mov ax, dx
	and ax, 0x1f			; 5 bits for seconds/2
	shl ax, 1
	cmp al, 10
	jae .ss
	push ax
	mov ax, 0x0e30
	int 10h
	pop ax
  .ss:
	call os_int_to_string
	mov si, ax
	call os_print_string

	popa
	ret

; DOS format directory entry
; IN: DX = date number
; Uses USA date output format mm/dd/yy
type_date:
	pusha
	mov ax, dx		; separate out month
	shr ax, 5
	and ax, 0x0F
	cmp al, 1
	jl .mon_00
	cmp al, 12
	jbe .month
  .mon_00:
	mov al, 0
  .month:
	cmp al,10		; always 'mm'
	jge .mm
	push ax
	mov ax, 0x0e30
	int 10h
	pop ax
  .mm:
	call os_int_to_string
	mov si, ax
	call os_print_string
	mov ax, 0x0e2f		; '/'
	int 10h

	mov ax,dx		; separate out day
	and ax,0x1F
	cmp al, 10		; always 'dd'
	jae .dd
	push ax
	mov ax, 0x0e30
	int 10h
	pop ax
  .dd:
	call os_int_to_string
	mov si, ax
	call os_print_string
	mov ax, 0x0e2f
	int 10h

	mov ax,dx		; separate out year
	shr ax,9
	and ax,0x3F
	add ax,1980
	xor dx, dx
	mov bx, 100
	div bx
	mov ax, dx
	cmp al, 10
	jae .yy
	push ax
	mov ax, 0x0e30
	int 10h
	pop ax
  .yy:
	call os_int_to_string
	mov si, ax
	call os_print_string

	popa
	ret

; type a DOS format (short, 8.3) file name
; based on ASCII-7 file string (no UTF)
; allows a few more characters then PCDOS (ignores control, space, <del> and graphics)
; IN: ES:DI points to name in directory entry
type_name:
	pusha
	mov bx, di
	mov cx, 8
	add bx, cx		; point to extension

  .name_str1:
	mov al, [es:di]
	inc di
	cmp al,' '		; must be between '!' and '~'
	je .q_extend		; <space> is an unused slot
	jle .name_end		; 0 = entry not used, control not allowed
	cmp al,'~'		; no <del>, bit 8 set on delete (should be ASCII-7)
	ja .name_end
	mov ah, 0x0e
	int 10h
	loop .name_str1

  .q_extend:
	mov al,'.'		; output only if valid extension
	cmp byte [es:bx],' '	; space => no extension
	jle .name_end
	mov ah, 0x0e
	int 10h
	mov di, bx
	mov cx,3

  .name_str2:
	mov al, [es:di]
	inc di
	cmp al,' '		; must be between '!' and '~'
	jle .name_end
	cmp al,'~'		; no <del> or above
	ja .name_end
	mov ah, 0x0e
	int 10h
	loop .name_str2

  .name_end:
	popa
	ret


; =====================================================================

exit:
	ret

	cli_oneshot		db 0	; 0 = normal, 1 = run cmd, 2 = done
	cli_quiet		db 0	; 1 = command came as '!CMD' 
	cli_oneshot_cmd		times 64 db 0
	oneshot_return_msg	db 'Press any key to return to the desktop...', 0


; =====================================================================

	input			times 64 db 0
	command			times 32 db 0

	dirlist			times 1024 db 0
	tmp_string		times 15 db 0

	file_size		dw 0
	param_list		dw 0

	bin_extension		db '.BIN', 0
	bas_extension		db '.BAS', 0
	pcx_extension		db '.PCX', 0

	prompt			db 'OTHERSIDE> ', 0

	help_text		db '=== OtherSide OS Help ===', 13, 10
				db 'DIR / LS  - List files', 13, 10
				db 'CAT       - Display a file', 13, 10
				db 'COPY      - Copy a file', 13, 10
				db 'REN       - Rename a file', 13, 10
				db 'DEL       - Delete a file', 13, 10
				db 'SIZE      - Show file size', 13, 10
				db 'CLS       - Clear screen', 13, 10
				db 'TIME      - Show time', 13, 10
				db 'DATE      - Show date', 13, 10
				db 'VER       - Show OS version', 13, 10
				db 'ABOUT     - About OtherSide OS', 13, 10
				db 'MOTD      - Message of the day', 13, 10
				db 'SNAKE     - Play Snake Game', 13, 10
				db 'BOOTDEBIAN- Boot Debian + YouTube', 13, 10
				db 'HELP      - Show this help', 13, 10
				db 'EXIT      - Exit command line', 13, 10, 0
	invalid_msg		db 'No such command or program', 13, 10, 0
	nofilename_msg		db 'No filename or not enough filenames', 13, 10, 0
	notfound_msg		db 'File not found', 13, 10, 0
	writefail_msg		db 'Could not write file. Write protected or invalid filename?', 13, 10, 0
	exists_msg		db 'Target file already exists!', 13, 10, 0
	finished_msg		db '>>> Program finished, press any key to continue...', 0

	version_msg		db 'OtherSide OS ', MIKEOS_VER, ' (MikeOS 4.7 based)', 13, 10, 0

	exit_string		db 'EXIT', 0
	help_string		db 'HELP', 0
	cls_string		db 'CLS', 0
	dir_string		db 'DIR', 0
	time_string		db 'TIME', 0
	date_string		db 'DATE', 0
	ver_string		db 'VER', 0
	cat_string		db 'CAT', 0
	del_string		db 'DEL', 0
	ren_string		db 'REN', 0
	copy_string		db 'COPY', 0
	size_string		db 'SIZE', 0
	list_string		db 'LS', 0

	kern_file_string	db 'KERNEL', 0
	kern_warn_msg		db 'Cannot execute kernel file!', 13, 10, 0


; ==================================================================


; Week 4 custom CLI command
about_string db 'ABOUT', 0
about_text db 'OtherSide OS', 13, 10
           db 'Custom Operating System PBL - Week 4', 13, 10, 0

; Custom MOTD command
motd_string db 'MOTD', 0
motd_text db 'Welcome to the Other Side.', 13, 10
          db 'Explore. Build. Break. Rebuild.', 13, 10, 0

; ------------------------------------------------------------------
; Week 7 - Directory listing enhancement

dir_header      db '=== OtherSide File System ===', 0
dir_separator   db '-----------------------------', 0
dir_count_msg   db 'Total Files: ', 0
dir_empty_msg   db 'No files found.', 0


; ================================================================
; OtherSide OS - FAAH sound command
; ================================================================

play_faah:
        ; Sweep from high pitch to low pitch
        mov ax, 500
        call os_speaker_tone
        mov ax, 1
        call os_pause

        mov ax, 700
        call os_speaker_tone
        mov ax, 1
        call os_pause

        mov ax, 1000
        call os_speaker_tone
        mov ax, 1
        call os_pause

        mov ax, 1400
        call os_speaker_tone
        mov ax, 1
        call os_pause

        mov ax, 2000
        call os_speaker_tone
        mov ax, 2
        call os_pause

        mov ax, 2800
        call os_speaker_tone
        mov ax, 2
        call os_pause

        mov ax, 3800
        call os_speaker_tone
        mov ax, 3
        call os_pause

        call os_speaker_off

        mov si, faah_msg
        call os_print_string
        call os_print_newline
        jmp get_cmd


faah_string db 'BEEP', 0
faah_msg    db 'BEEP!', 0



; ================================================================
; OtherSide OS - FAAH external audio
; FAAH.RAW = 8000 Hz, unsigned 8-bit, mono PCM
; Sound Blaster 16, DMA channel 1
; ================================================================

play_external_faah:

        mov si, external_faah_loading
        call os_print_string
        call os_print_newline

        ; Load FAAH.RAW at 2000:8000
        mov ax, external_faah_file
        mov cx, 8000h
        call os_load_file
        jc .file_error

        cmp bx, 0
        je .file_error

        mov [external_faah_size], bx

        ; --------------------------------------------------------
        ; Reset Sound Blaster DSP
        ; Base I/O = 220h
        ; --------------------------------------------------------

        mov dx, 226h
        mov al, 1
        out dx, al

        mov cx, 1000
.reset_delay:
        loop .reset_delay

        mov al, 0
        out dx, al

        ; Wait for DSP reset response 0AAh
        mov cx, 0FFFFh

.wait_reset:
        mov dx, 22Eh
        in al, dx
        test al, 80h
        jnz .read_reset

        loop .wait_reset
        jmp .sb_error

.read_reset:
        mov dx, 22Ah
        in al, dx

        cmp al, 0AAh
        jne .sb_error

        ; Enable SB speaker
        mov al, 0D1h
        call external_sb_write

        ; --------------------------------------------------------
        ; Program 8237 DMA channel 1
        ;
        ; MikeOS:
        ; segment = 2000h
        ; sample offset = 8000h
        ;
        ; physical address = 28000h
        ;
        ; DMA page    = 02h
        ; DMA address = 8000h
        ; --------------------------------------------------------

        ; Mask DMA channel 1
        mov dx, 0Ah
        mov al, 05h
        out dx, al

        ; Clear DMA flip-flop
        mov dx, 0Ch
        mov al, 0
        out dx, al

        ; Single-cycle, memory -> device, channel 1
        mov dx, 0Bh
        mov al, 49h
        out dx, al

        ; Physical page 02h
        mov dx, 83h
        mov al, 02h
        out dx, al

        ; Address = 8000h
        mov dx, 02h
        mov al, 00h
        out dx, al

        mov al, 80h
        out dx, al

        ; DMA count = sample size - 1
        mov ax, [external_faah_size]
        dec ax

        mov dx, 03h
        out dx, al

        mov al, ah
        out dx, al

        ; Unmask DMA channel 1
        mov dx, 0Ah
        mov al, 01h
        out dx, al

        ; --------------------------------------------------------
        ; Configure Sound Blaster 16
        ; --------------------------------------------------------

        ; DSP command 41h = output sample rate
        mov al, 41h
        call external_sb_write

        ; 8000 Hz = 1F40h
        mov al, 1Fh
        call external_sb_write

        mov al, 40h
        call external_sb_write

        ; 8-bit single-cycle playback
        mov al, 0C0h
        call external_sb_write

        ; Unsigned mono PCM
        mov al, 00h
        call external_sb_write

        ; Sample count = size - 1
        mov ax, [external_faah_size]
        dec ax

        push ax
        call external_sb_write
        pop ax

        mov al, ah
        call external_sb_write

        ; FAAH is ~2.32 seconds.
        ; os_pause uses CX:DX microseconds.
        ; Wait 2.5 seconds = 0026:25A0h
        mov cx, 0026h
        mov dx, 25A0h
        call os_pause

        ; Acknowledge possible 8-bit SB IRQ
        mov dx, 22Eh
        in al, dx

        ; Speaker off
        mov al, 0D3h
        call external_sb_write

        mov si, external_faah_done
        call os_print_string
        call os_print_newline

        jmp get_cmd


.file_error:
        mov si, external_faah_file_error
        call os_print_string
        call os_print_newline
        jmp get_cmd


.sb_error:
        mov si, external_faah_sb_error
        call os_print_string
        call os_print_newline
        jmp get_cmd


; ------------------------------------------------
; Send byte in AL to Sound Blaster DSP
; ------------------------------------------------

external_sb_write:

        push ax
        push dx

        mov ah, al
        mov dx, 22Ch

.wait:
        in al, dx
        test al, 80h
        jnz .wait

        mov al, ah
        out dx, al

        pop dx
        pop ax
        ret


external_faah_string     db 'FAAH', 0
external_faah_file       db 'FAAH.RAW', 0

external_faah_loading    db 'Playing FAAH...', 0
external_faah_done       db 'FAAAAH!', 0

external_faah_file_error db 'ERROR: FAAH.RAW not found', 0
external_faah_sb_error   db 'ERROR: Sound Blaster not detected', 0

external_faah_size       dw 0



; ================================================================
; OtherSide OS - VIDEO player
;
; Input:
;   V01.RAW ... V32.RAW
;   80x50
;   8-bit grayscale
;
; Display:
;   VGA Mode 13h
;   320x200
;   each source pixel expanded to 4x4 pixels
; ================================================================

play_otherside_video:

        mov word [video_frame], 1

        ; Switch to VGA 320x200 256-colour mode
        mov ax, 0013h
        int 10h

        ; Replace VGA palette with grayscale palette
        call video_set_gray_palette


.frame_loop:

        ; Generate V01.RAW ... V32.RAW
        call video_make_filename

        ; Load current frame into 8000h
        mov ax, video_filename
        mov cx, 8000h
        call os_load_file
        jc .file_error

        ; Every frame must be exactly 80 * 50 = 4000 bytes
        cmp bx, 4000
        jne .file_error

        ; Draw frame
        call video_draw_frame

        ; ~125 ms = approximately 8 FPS
        ;
        ; BIOS INT 15h AH=86h
        ; CX:DX = microseconds
        ;
        ; 125000 decimal = 0001:E848h

        mov ah, 86h
        mov cx, 0001h
        mov dx, 0E848h
        int 15h

        inc word [video_frame]

        cmp word [video_frame], 33
        jb .frame_loop


.finished:

        ; Return to 80x25 text mode
        mov ax, 0003h
        int 10h

        mov si, video_finished_msg
        call os_print_string
        call os_print_newline

        jmp get_cmd


.file_error:

        ; Always restore text mode on error
        mov ax, 0003h
        int 10h

        mov si, video_error_msg
        call os_print_string
        call os_print_newline

        jmp get_cmd



; ================================================================
; Generate filename from video_frame
;
; 1  -> V01.RAW
; 9  -> V09.RAW
; 10 -> V10.RAW
; 32 -> V32.RAW
; ================================================================

video_make_filename:

        push ax
        push bx
        push dx

        mov ax, [video_frame]

        xor dx, dx
        mov bx, 10
        div bx

        ; AX = tens
        ; DX = ones

        add al, '0'
        add dl, '0'

        mov [video_filename + 1], al
        mov [video_filename + 2], dl

        pop dx
        pop bx
        pop ax

        ret



; ================================================================
; Create 256-entry grayscale VGA palette
; ================================================================

video_set_gray_palette:

        push ax
        push bx
        push cx
        push dx

        ; --------------------------------------------------------
        ; RGB332 palette
        ;
        ; Pixel byte:
        ; RRR GGG BB
        ;
        ; R = 3 bits
        ; G = 3 bits
        ; B = 2 bits
        ; --------------------------------------------------------

        mov dx, 03C8h
        xor al, al
        out dx, al

        inc dx                  ; 03C9h

        xor bx, bx
        mov cx, 256

.palette_loop:

        ; --------------------
        ; RED: bits 7..5
        ; 0..7 -> 0..63
        ; multiply by 9
        ; --------------------

        mov ax, bx
        shr ax, 5
        and al, 07h

        mov ah, al
        shl al, 3
        add al, ah

        out dx, al


        ; --------------------
        ; GREEN: bits 4..2
        ; 0..7 -> 0..63
        ; multiply by 9
        ; --------------------

        mov ax, bx
        shr ax, 2
        and al, 07h

        mov ah, al
        shl al, 3
        add al, ah

        out dx, al


        ; --------------------
        ; BLUE: bits 1..0
        ; 0..3 -> 0..63
        ; multiply by 21
        ; --------------------

        mov ax, bx
        and al, 03h

        mov ah, al

        shl al, 4              ; x16

        push bx
        mov bl, ah
        shl bl, 2              ; x4
        add al, bl
        add al, ah             ; x1
        pop bx

        out dx, al


        inc bl
        loop .palette_loop


        pop dx
        pop cx
        pop bx
        pop ax

        ret


; ================================================================
; Draw one 80x50 frame
;
; Source:
;   DS:8000h
;
; Destination:
;   VGA A000:0000
;
; Scaling:
;   80x50 -> 320x200
;   every pixel becomes a 4x4 block
; ================================================================

video_draw_frame:

        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push es

        cld

        ; VGA framebuffer
        mov ax, 0A000h
        mov es, ax

        ; Raw frame
        mov si, 8000h

        ; Start of framebuffer
        xor di, di

        ; 50 source rows
        mov bp, 50


.row_loop:

        ; Remember beginning of this source row
        mov bx, si

        ; Repeat each row four times
        mov dx, 4


.vertical_loop:

        mov si, bx

        ; 80 source pixels
        mov cx, 80


.pixel_loop:

        lodsb

        ; Put same palette index into AH and AL
        ; so STOSW writes two identical pixels

        mov ah, al

        ; Four horizontal pixels
        stosw
        stosw

        loop .pixel_loop


        dec dx
        jnz .vertical_loop


        ; Move to next 80-byte source row
        mov si, bx
        add si, 80

        dec bp
        jnz .row_loop


        pop es
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax

        ret



; ================================================================
; BOOTDEBIAN - chain-load the Debian browser disk (BIOS drive 80h)
; Reads the hard disk's boot sector to 0000:7C00 and jumps to it,
; handing the whole machine over to GRUB/Linux.
; ================================================================

boot_debian:
        mov si, bootdebian_msg
        call os_print_string

        mov byte [bootdebian_tries], 3
.read:
        xor ax, ax
        mov es, ax
        mov bx, 7C00h
        mov ax, 0201h                   ; AH=02 read, AL=1 sector
        mov cx, 0001h                   ; cylinder 0, sector 1
        xor dh, dh                      ; head 0
        mov dl, 80h                     ; first hard disk
        int 13h
        jnc .loaded
        xor ah, ah                      ; reset disk and retry
        mov dl, 80h
        int 13h
        dec byte [bootdebian_tries]
        jnz .read
        jmp .fail

.loaded:
        cmp word [es:7DFEh], 0AA55h     ; valid boot signature?
        jne .fail

        mov ax, 0003h                   ; clean text mode for GRUB
        int 10h

        ; Boot sector expects: DL = drive, CS:IP = 0000:7C00
        cli
        xor ax, ax
        mov ds, ax
        mov es, ax
        mov ss, ax
        mov sp, 7C00h
        sti
        mov dl, 80h
        jmp 0000h:7C00h

.fail:
        push cs
        pop es
        mov si, bootdebian_err
        call os_print_string
        jmp get_cmd

bootdebian_string db 'BOOTDEBIAN', 0
bootdebian_msg    db 'Booting Debian browser system...', 13, 10, 0
bootdebian_err    db 'ERROR: Debian disk missing or not bootable.', 13, 10
                  db 'Start with ./browser_vm/run.sh', 13, 10, 0
bootdebian_tries  db 0

; ================================================================
; VIDEO data
; ================================================================

otherside_video_string db 'VIDEO', 0

video_filename db 'V01.RAW', 0

video_frame dw 1

video_finished_msg db 'Video finished.', 0
video_error_msg    db 'VIDEO ERROR: frame missing or invalid.', 0

