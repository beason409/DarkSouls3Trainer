.intel_syntax noprefix
.text
.globl Ds3InventorySaleStart
.globl Ds3InventorySaleEnd

Ds3InventorySaleStart:
    push rbx
    push rsi
    push rdi
    push r12
    push r13
    push r14
    push r15
    sub rsp, 0x30
    mov rbx, rcx
    xor edi, edi
    mov r14, qword ptr [rbx + 0x20]
    lea r12, [r14 + 0x228]
    lea r13, [r14 + 0x3d0]
    lea rsi, [rbx + 0x68]

    call .Lactor_matches
    test eax, eax
    jz .Ldone
    mov eax, dword ptr [r14 + 0x74]
    test eax, eax
    js .Ldone
    movsxd rdx, dword ptr [rbx + 0x58]
    sub rdx, rax
    cmp qword ptr [rbx + 0x60], rdx
    jg .Ldone

.Lnext:
    cmp edi, dword ptr [rbx + 0x5c]
    jae .Ldone
    call .Lactor_matches
    test eax, eax
    jz .Ldone
    mov edx, dword ptr [rsi + 0x10]
    cmp edx, 0x70000
    jb .Ldone
    mov ecx, edx
    and ecx, 0xf0000000
    cmp ecx, 0x20000000
    ja .Ldone
    and edx, 0xfffffff
    call qword ptr [rbx + 0x38]
    test al, al
    jz .Ldone
    lea rcx, [rsi + 0x10]
    call qword ptr [rbx + 0x30]
    test eax, eax
    js .Ldone
    cmp eax, dword ptr [rsi + 0x14]
    jne .Ldone
    mov r15d, eax

    # The exact copy the player will retain must still occupy its verified slot.
    mov rcx, r13
    mov edx, dword ptr [rsi + 8]
    call qword ptr [rbx + 0x28]
    test rax, rax
    jz .Ldone
    mov ecx, dword ptr [rsi + 0xc]
    cmp dword ptr [rax], ecx
    jne .Ldone
    mov ecx, dword ptr [rsi + 0x10]
    cmp dword ptr [rax + 4], ecx
    jne .Ldone
    cmp dword ptr [rax + 8], 1
    jne .Ldone

    mov rcx, r13
    mov edx, dword ptr [rsi]
    cmp edx, dword ptr [rsi + 8]
    je .Ldone
    call qword ptr [rbx + 0x28]
    test rax, rax
    jz .Ldone
    mov ecx, dword ptr [rsi + 4]
    cmp ecx, dword ptr [rsi + 0xc]
    je .Ldone
    cmp dword ptr [rax], ecx
    jne .Ldone
    mov ecx, dword ptr [rsi + 0x10]
    cmp dword ptr [rax + 4], ecx
    jne .Ldone
    cmp dword ptr [rax + 8], 1
    jne .Ldone

    # The merchant checks the slot against the current equipment and discard rules.
    mov rcx, r12
    mov edx, dword ptr [rsi]
    xor r8d, r8d
    call qword ptr [rbx + 0x40]
    test eax, eax
    jne .Ldone

    mov eax, dword ptr [r14 + 0x74]
    test eax, eax
    js .Ldone
    add eax, r15d
    jo .Ldone
    cmp eax, dword ptr [rbx + 0x58]
    jg .Ldone

    # This is the quantity change and wallet update used by the normal sell menu.
    mov rcx, r12
    mov edx, dword ptr [rsi]
    mov r8d, -1
    xor r9d, r9d
    mov qword ptr [rsp + 0x20], 0
    mov qword ptr [rsp + 0x28], 1
    call qword ptr [rbx + 0x48]
    call .Lactor_matches
    test eax, eax
    jz .Ldone
    mov rcx, r13
    mov edx, dword ptr [rsi]
    call qword ptr [rbx + 0x28]
    test rax, rax
    jz .Lcredit
    mov ecx, dword ptr [rsi + 4]
    cmp dword ptr [rax], ecx
    jne .Lcredit
    cmp dword ptr [rax + 8], 0
    jne .Ldone

.Lcredit:
    mov rcx, r14
    mov edx, dword ptr [r14 + 0x74]
    add edx, r15d
    call qword ptr [rbx + 0x50]
    inc edi
    add rsi, 0x18
    jmp .Lnext

.Ldone:
    mov eax, edi
    add rsp, 0x30
    pop r15
    pop r14
    pop r13
    pop r12
    pop rdi
    pop rsi
    pop rbx
    ret

.Lactor_matches:
    mov rax, qword ptr [rbx]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lchanged
    mov rcx, qword ptr [rax + 0x80]
    cmp rcx, qword ptr [rbx + 0x18]
    jne .Lchanged
    test rcx, rcx
    jz .Lchanged
    mov rax, qword ptr [rcx + 0x1f90]
    test rax, rax
    jz .Lchanged
    mov rax, qword ptr [rax + 0x18]
    test rax, rax
    jz .Lchanged
    cmp dword ptr [rax + 0xd8], 0
    jle .Lchanged

    mov rax, qword ptr [rbx + 8]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lchanged
    cmp qword ptr [rax + 0x10], r14
    jne .Lchanged
    mov rax, qword ptr [rax + 0x58]
    test rax, rax
    jz .Lchanged
    cmp byte ptr [rax + 0x20], 1
    jne .Lchanged
    mov rax, qword ptr [rbx + 0x10]
    mov rax, qword ptr [rax]
    test rax, rax
    jz .Lchanged
    cmp byte ptr [rax + 0xb1c], 0
    jne .Lchanged
    mov eax, 1
    ret
.Lchanged:
    xor eax, eax
    ret

Ds3InventorySaleEnd:
