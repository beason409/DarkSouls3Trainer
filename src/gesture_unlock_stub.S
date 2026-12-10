.intel_syntax noprefix
.text
.globl Ds3GestureBridgeStart, Ds3GestureBridgeControl, Ds3GestureBridgeEnd
.globl Ds3GestureUnlockStart

.equ control_request, 0x08
.equ control_count, 0x128
.equ control_popup_index, 0x12c
.equ control_rewards, 0x130
.equ control_outcomes, 0x340
.equ control_notice_started, 0x361
.equ control_notice_last_ms, 0x364
.equ control_notice_clock, 0x368
.equ request_popup_mode, 0x11c
.equ gesture_count, 33
.equ notice_interval_ms, 80

.macro find_event_flags
    mov rax, qword ptr [r11 + 0x70]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lunavailable
    cmp rax, qword ptr [r11 + 0x78]
    jne .Lunavailable
    cmp byte ptr [rax + 0x228], 0
    je .Lunavailable
    mov r8, qword ptr [rax + 0x218]
    test r8, r8
    jz .Lunavailable
    mov r8, qword ptr [r8]
    test r8, r8
    jz .Lunavailable
    cmp qword ptr [r8 + 0x60], 0
    je .Lunavailable
.endm

# Run the reward on the same update path that publishes native inventory
# notifications, then resume the exact original MapItemMan routine.
Ds3GestureBridgeStart:
    pushfq
    mov r10, qword ptr [rip + .Lcontrol]
    mov eax, dword ptr [r10]
    cmp eax, 1
    jne .Lresume
    cmp dword ptr [r10 + control_count], 0
    je .Lclaim
    # Keep the original MapItemMan flush first when it has ordinary rewards.
    cmp qword ptr [rcx + 0xf8], 0
    jne .Lresume
.Lclaim:
    mov edx, 2
    lock cmpxchg dword ptr [r10], edx
    jne .Lresume
    push rcx
    push rbx
    sub rsp, 0x20
    mov rbx, r10
    mov eax, dword ptr [rbx + control_count]
    test eax, eax
    jnz .Ldispatch_batch
    lea rcx, [rbx + control_request]
    call .Lexecute
    mov dword ptr [rbx + 4], eax
    cmp eax, 4
    je .Lretry_single
    mov dword ptr [rbx], 3
    jmp .Lfinish
.Lretry_single:
    mov dword ptr [rbx], 1
    jmp .Lfinish
.Ldispatch_batch:
    call .Lapply_batch
.Lfinish:
    add rsp, 0x20
    pop rbx
    pop rcx
.Lresume:
    popfq
    mov r11, rsp
    push rbp
    push rsi
    push rdi
    push r14
    push r15
    sub rsp, 0x50
    jmp qword ptr [rip + .Lcontinuation]

# Commit a single unlock and its stock notice before advancing the cursor.
.Lapply_batch:
    cmp eax, gesture_count
    ja .Lcancel_batch
    cmp dword ptr [rbx + control_popup_index], eax
    jae .Lcancel_batch
    push rsi
    push rdi
    sub rsp, 0x28
    mov rax, qword ptr [rbx + control_notice_clock]
    test rax, rax
    jz .Lbatch_failed
    call rax
    mov edi, eax
    cmp byte ptr [rbx + control_notice_started], 0
    je .Lapply_row
    # DWORD subtraction preserves elapsed time across native clock rollover.
    sub eax, dword ptr [rbx + control_notice_last_ms]
    cmp eax, notice_interval_ms
    jb .Lbatch_waiting
.Lapply_row:
    mov esi, dword ptr [rbx + control_popup_index]
    mov dword ptr [rbx + control_request + request_popup_mode], 3
    call .Lrun_reward
    test eax, eax
    jz .Lbatch_failed
    cmp eax, 4
    je .Lbatch_waiting
    mov byte ptr [rbx + rsi + control_outcomes], al
    cmp eax, 2
    je .Ladvance_batch
    mov dword ptr [rbx + 4], 1
.Ladvance_batch:
    mov dword ptr [rbx + control_notice_last_ms], edi
    mov byte ptr [rbx + control_notice_started], 1
    inc esi
    mov dword ptr [rbx + control_popup_index], esi
    cmp esi, dword ptr [rbx + control_count]
    jb .Lbatch_waiting
    mov dword ptr [rbx + 4], 1
    mov dword ptr [rbx], 3
    jmp .Lbatch_finish
.Lbatch_waiting:
    mov dword ptr [rbx], 1
    jmp .Lbatch_finish
.Lbatch_failed:
    mov dword ptr [rbx], 4
.Lbatch_finish:
    add rsp, 0x28
    pop rdi
    pop rsi
    ret
.Lcancel_batch:
    mov dword ptr [rbx], 4
    ret

# The two pairs of reward values are contiguous within each row and within the request.
.Lrun_reward:
    mov eax, esi
    shl eax, 4
    mov rdx, qword ptr [rbx + rax + control_rewards]
    mov qword ptr [rbx + control_request + 0x50], rdx
    mov rdx, qword ptr [rbx + rax + control_rewards + 8]
    mov qword ptr [rbx + control_request + 0x90], rdx
    lea rcx, [rbx + control_request]
    jmp .Lexecute

Ds3GestureUnlockStart:
.Lexecute:
    mov r11, rcx
    mov rax, qword ptr [r11 + 0x18]
    cmp dword ptr [rax], 0
    jne .Lunavailable
    mov rax, qword ptr [r11 + 0x00]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lunavailable
    mov r10, qword ptr [rax + 0x80]
    test r10, r10
    jz .Lunavailable
    cmp r10, qword ptr [r11 + 0x20]
    jne .Lunavailable
    mov rax, qword ptr [r10 + 0x1f90]
    test rax, rax
    jz .Lunavailable
    mov rax, qword ptr [rax + 0x18]
    test rax, rax
    jz .Lunavailable
    cmp dword ptr [rax + 0xd8], 0
    jle .Lunavailable

    mov rax, qword ptr [r11 + 0x10]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lunavailable
    cmp byte ptr [rax + 0xb1c], 0
    jne .Lunavailable
    mov rax, qword ptr [r11 + 0x08]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lunavailable
    mov r10, qword ptr [rax + 0x58]
    test r10, r10
    jz .Lunavailable
    cmp byte ptr [r10 + 0x20], 1
    jne .Lunavailable

    mov rax, qword ptr [rax + 0x10]
    test rax, rax
    jz .Lunavailable
    cmp rax, qword ptr [r11 + 0x28]
    jne .Lunavailable
    mov rcx, qword ptr [rax + 0x7b8]
    test rcx, rcx
    jz .Lunavailable
    cmp rcx, qword ptr [r11 + 0x30]
    jne .Lunavailable
    mov rax, qword ptr [rcx]
    cmp rax, qword ptr [r11 + 0x38]
    jne .Lunavailable

    mov eax, dword ptr [r11 + 0x50]
    test eax, eax
    jnz .Lvalidate_gesture
    cmp dword ptr [r11 + request_popup_mode], 0
    je .Lsync
    jmp .Lunavailable
.Lvalidate_gesture:
    lea edx, [eax - 1]
    cmp edx, gesture_count
    jae .Lunavailable
    mov r8d, dword ptr [rcx + rdx * 4 + 0x10]
    mov r9d, r8d
    shr r9d, 16
    cmp r9d, 0xffff
    je .Lunavailable
    mov r9d, r8d
    shr r9d, 1
    and r9d, 0x7fff
    cmp r9d, eax
    jne .Lunavailable
    mov r9d, dword ptr [r11 + request_popup_mode]
    test r9d, r9d
    jz .Lverify_mapping
    cmp r9d, 3
    jne .Lunavailable
.Lverify_mapping:
    shl eax, 4
    mov r10, qword ptr [r11 + 0x48]
    mov edx, dword ptr [r10 + rax + 8]
    cmp edx, dword ptr [r11 + 0x54]
    jne .Lunavailable

    test r8b, 1
    jnz .Lalready_unlocked
    mov rax, qword ptr [r11 + 0x58]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lunavailable
    cmp rax, qword ptr [r11 + 0x60]
    jne .Lunavailable
    cmp qword ptr [rax + 0x10], 0
    jne .Lvalidate_unlock
    cmp r9d, 3
    jne .Lpopup_wait
    # The stock publisher recycles the oldest pending node when no free node exists.
    cmp qword ptr [rax + 0x08], 0
    je .Lpopup_wait

.Lvalidate_unlock:
    find_event_flags

    push rbx
    sub rsp, 0x20
    mov rbx, r11
    call qword ptr [rbx + 0x40]
    test al, al
    je .Lunlock_failed

    call .Lshow_popup
    mov edx, dword ptr [rbx + 0x94]
    call .Lensure_flag
    test al, al
    mov eax, 1
    jne .Lunlock_finish
    mov eax, 5
    jmp .Lunlock_finish
.Lunlock_failed:
    xor eax, eax
.Lunlock_finish:
    add rsp, 0x20
    pop rbx
    ret

.Lshow_popup:
    sub rsp, 0x28
    mov rcx, qword ptr [rbx + 0x60]
    mov edx, 0x40000000
    mov r8d, dword ptr [rbx + 0x90]
    mov r9d, 1
    mov byte ptr [rsp + 0x20], 0
    call qword ptr [rbx + 0x68]
    add rsp, 0x28
    ret

.Lsync:
    # Check all 33 learned records before changing any of their event flags.
    xor edx, edx
.Lverify_record:
    mov r8d, dword ptr [rcx + rdx * 4 + 0x10]
    mov r9d, r8d
    shr r9d, 16
    cmp r9d, 0xffff
    je .Lunavailable
    and r8d, 0xffff
    lea eax, [rdx + rdx + 3]
    cmp r8d, eax
    jne .Lunavailable
    inc edx
    cmp edx, 33
    jb .Lverify_record
    find_event_flags

    push rbx
    push rsi
    sub rsp, 0x28
    mov rbx, r11
    mov rcx, rax
    mov edx, 6099
    xor r8d, r8d
    call qword ptr [rbx + 0x80]
    test al, al
    jne .Lsync_already
    xor esi, esi
.Lsync_flag:
    mov edx, dword ptr [rbx + rsi * 4 + 0x98]
    call .Lensure_flag
    test al, al
    je .Lsync_failed
    inc esi
    cmp esi, 33
    jb .Lsync_flag
    mov eax, 1
    jmp .Lsync_finish
.Lsync_already:
    mov eax, 2
    jmp .Lsync_finish
.Lsync_failed:
    xor eax, eax
.Lsync_finish:
    add rsp, 0x28
    pop rsi
    pop rbx
    ret

# RBX points to the request. A zero flag denotes an action already in
# the game's starting set. Confirm the event bit after setting it.
.Lensure_flag:
    test edx, edx
    jz .Lno_flag
    push rsi
    sub rsp, 0x20
    mov esi, edx
    mov rcx, qword ptr [rbx + 0x78]
    xor r8d, r8d
    call qword ptr [rbx + 0x80]
    test al, al
    jne .Lflag_done
    mov rcx, qword ptr [rbx + 0x78]
    mov edx, esi
    mov r8d, 1
    xor r9d, r9d
    call qword ptr [rbx + 0x88]
    mov rcx, qword ptr [rbx + 0x78]
    mov edx, esi
    xor r8d, r8d
    call qword ptr [rbx + 0x80]
.Lflag_done:
    add rsp, 0x20
    pop rsi
    ret
.Lno_flag:
    mov al, 1
    ret

.Lpopup_wait:
    mov eax, 4
    ret
.Lalready_unlocked:
    mov eax, 2
    ret
.Lunavailable:
    xor eax, eax
    ret

.p2align 3
Ds3GestureBridgeControl:
.Lcontrol:
    .quad 0
.Lcontinuation:
    .quad 0
Ds3GestureBridgeEnd:
