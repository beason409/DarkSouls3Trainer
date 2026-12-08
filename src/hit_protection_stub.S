.intel_syntax noprefix
.text
.globl Ds3HitProtectionStart
.globl Ds3HitProtectionControl
.globl Ds3HitProtectionEnd

Ds3HitProtectionStart:
    # EAX is the source type, RSI the source, and RBX the game hit record.
    mov r11, qword ptr [rip + Ds3HitProtectionControl]
    lea r10d, [rax - 1]
    cmp r10d, 2
    ja .Lstock

    mov r10, qword ptr [r11]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lstock
    mov r10, qword ptr [r10 + 0x80]
    test r10, r10
    jz .Lstock
    cmp r10, qword ptr [r11 + 0x18]
    jne .Lstock
    cmp r10, qword ptr [rbx + 0x188]
    jne .Lstock
    cmp rsi, r10
    je .Lstock

    cmp eax, 3
    jne .Lsession
    mov r10d, dword ptr [r10 + 8]
    cmp r10d, -1
    je .Lsession
    cmp r10d, dword ptr [rsi + 0x4ec]
    je .Lstock

.Lsession:
    mov r10, qword ptr [r11 + 0x10]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lstock
    cmp byte ptr [r10 + 0xb1c], 0
    jne .Lstock
    mov r10, qword ptr [r11 + 8]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lstock
    mov r10, qword ptr [r10 + 0x58]
    test r10, r10
    jz .Lstock
    cmp byte ptr [r10 + 0x20], 1
    jne .Lstock
    jmp qword ptr [r11 + 0x38]

.Lstock:
    mov edx, eax
    test eax, eax
    jz .Lunknown
    dec edx
    jz .Lcharacter
    jmp qword ptr [r11 + 0x20]
.Lunknown:
    jmp qword ptr [r11 + 0x28]
.Lcharacter:
    jmp qword ptr [r11 + 0x30]

.p2align 3
Ds3HitProtectionControl:
    .quad 0
Ds3HitProtectionEnd:
