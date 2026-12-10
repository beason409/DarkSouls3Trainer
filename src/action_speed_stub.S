.intel_syntax noprefix
.text
.globl Ds3ActionSpeedStart
.globl Ds3ActionSpeedControllerStart
.globl Ds3ActionSpeedControl
.globl Ds3ActionSpeedEnd

Ds3ActionSpeedStart:
    # RBX is SprjChrBehaviorModule; the next native instructions overwrite flags.
    movss xmm0, dword ptr [rbx + 0xa58]
    mov r11, qword ptr [rip + Ds3ActionSpeedControl]
    cmp rbx, qword ptr [r11 + 0x28]
    jne .Lnative_rate
    cmp dword ptr [r11 + 0x40], 0
    je .Lnative_rate
    mov r10, qword ptr [r11 + 0x18]
    cmp dword ptr [r10], 0
    jne .Lnative_rate

    mov r10, qword ptr [r11]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lnative_rate
    mov r10, qword ptr [r10 + 0x80]
    test r10, r10
    jz .Lnative_rate
    cmp r10, qword ptr [r11 + 0x20]
    jne .Lnative_rate
    cmp r10, qword ptr [rbx + 8]
    jne .Lnative_rate
    mov r10, qword ptr [r10 + 0x1f90]
    test r10, r10
    jz .Lnative_rate
    cmp rbx, qword ptr [r10 + 0x28]
    jne .Lnative_rate
    mov r10, qword ptr [r10 + 0x68]
    test r10, r10
    jz .Lnative_rate
    cmp r10, qword ptr [r11 + 0x30]
    jne .Lnative_rate

    mov r10, qword ptr [r11 + 0x10]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lnative_rate
    cmp byte ptr [r10 + 0xb1c], 0
    jne .Lnative_rate
    mov r10, qword ptr [r11 + 8]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lnative_rate
    mov r10, qword ptr [r10 + 0x58]
    test r10, r10
    jz .Lnative_rate
    cmp byte ptr [r10 + 0x20], 1
    jne .Lnative_rate

    # Leave zero, negative, and non-finite engine rates alone.
    movd r10d, xmm0
    test r10d, r10d
    jz .Lnative_rate
    cmp r10d, 0x42c80000
    ja .Lnative_rate
    mov r10d, dword ptr [r11 + 0x40]
    cmp r10d, 0x3dcccccd
    jb .Lnative_rate
    cmp r10d, 0x41200000
    ja .Lnative_rate
    cmp byte ptr [rbx + 0xa61], 0
    jne .Lscale_without_step
    cmp byte ptr [rbx + 0xa67], 0
    je .Lscale_without_step

    # Reproduce both character deltas in the game's multiplication order.
    # The two lanes are published together so the controller can match the
    # exact delta the animation update actually wrote.
    mulss xmm0, dword ptr [rbx + 0x960]
    movaps xmm3, xmm2
    mulss xmm3, xmm0
    mulss xmm3, dword ptr [rbx + 0x938]
    movd xmm0, r10d
    mulss xmm0, dword ptr [rbx + 0x960]
    movaps xmm1, xmm2
    mulss xmm1, xmm0
    mulss xmm1, dword ptr [rbx + 0x938]
    unpcklps xmm1, xmm3
    movq qword ptr [r11 + 0x50], xmm1
    jmp qword ptr [r11 + 0x38]

.Lscale_without_step:
    mov qword ptr [r11 + 0x50], 0
    movd xmm0, r10d
.Lnative_rate:
    mulss xmm0, dword ptr [rbx + 0x960]
    jmp qword ptr [r11 + 0x38]

Ds3ActionSpeedControllerStart:
    # RCX is hkbCharacter, XMM6 is the scene delta. RAX holds the
    # controller vtable and the native call still needs RDI, R8 and R9.
    mov r11, qword ptr [rip + Ds3ActionSpeedControl]
    cmp byte ptr [rcx + 0xdc], bl
    je .Lscene_delta
    movss xmm1, dword ptr [rcx + 0xd8]
    cmp dword ptr [r11 + 0x40], 0
    je .Lcontroller_continue
    mov r10, qword ptr [r11 + 0x18]
    cmp dword ptr [r10], 0
    jne .Lcontroller_continue

    mov r10, qword ptr [r11 + 0x10]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lcontroller_continue
    cmp byte ptr [r10 + 0xb1c], 0
    jne .Lcontroller_continue
    mov r10, qword ptr [r11 + 8]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lcontroller_continue
    mov r10, qword ptr [r10 + 0x58]
    test r10, r10
    jz .Lcontroller_continue
    cmp byte ptr [r10 + 0x20], 1
    jne .Lcontroller_continue

    mov r10, qword ptr [r11]
    mov r10, qword ptr [r10]
    test r10, r10
    jz .Lcontroller_continue
    mov r10, qword ptr [r10 + 0x80]
    cmp r10, qword ptr [r11 + 0x20]
    jne .Lcontroller_continue
    mov r10, qword ptr [r10 + 0x1f90]
    test r10, r10
    jz .Lcontroller_continue
    mov r10, qword ptr [r10 + 0x68]
    cmp r10, qword ptr [r11 + 0x30]
    jne .Lcontroller_continue
    mov r10, qword ptr [r11 + 0x20]
    mov r10, qword ptr [r10 + 0x1f90]
    test r10, r10
    jz .Lcontroller_continue
    mov r10, qword ptr [r10 + 0x28]
    cmp r10, qword ptr [r11 + 0x28]
    jne .Lcontroller_continue
    mov r10, qword ptr [r10 + 0x10]
    test r10, r10
    jz .Lcontroller_continue
    cmp rcx, qword ptr [r10 + 0x28]
    jne .Lcontroller_continue

    mov r10, qword ptr [r11 + 0x50]
    cmp dword ptr [rcx + 0xd8], r10d
    jne .Lcontroller_continue
    shr r10, 32
    movd xmm1, r10d
.Lcontroller_continue:
    jmp qword ptr [r11 + 0x48]
.Lscene_delta:
    movaps xmm1, xmm6
    jmp qword ptr [r11 + 0x48]

.p2align 3
Ds3ActionSpeedControl:
    .quad 0
Ds3ActionSpeedEnd:
