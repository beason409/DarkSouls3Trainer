.intel_syntax noprefix
.text
.globl RunActionSpeedFixture, ActionSpeedFixtureContinuation
.globl RunActionSpeedControllerFixture, ActionSpeedControllerFixtureContinuation

RunActionSpeedFixture:
    push rbx
    sub rsp, 0x10
    movaps xmmword ptr [rsp], xmm2
    mov rbx, rcx
    jmp rdx

ActionSpeedFixtureContinuation:
    ucomiss xmm2, dword ptr [rsp]
    jp .Lbad_behavior_register
    jne .Lbad_behavior_register
.Lreturn_behavior:
    add rsp, 0x10
    pop rbx
    ret
.Lbad_behavior_register:
    mov eax, 0x7fc00000
    movd xmm0, eax
    jmp .Lreturn_behavior

RunActionSpeedControllerFixture:
    push rbx
    sub rsp, 0x10
    movaps xmmword ptr [rsp], xmm6
    xor ebx, ebx
    movaps xmm6, xmm2
    mov eax, 0x12345678
    mov r8d, 0x654321ab
    mov r9d, 0x2badcafe
    jmp rdx

ActionSpeedControllerFixtureContinuation:
    cmp rax, 0x12345678
    jne .Lbad_controller_register
    cmp r8, 0x654321ab
    jne .Lbad_controller_register
    cmp r9, 0x2badcafe
    jne .Lbad_controller_register
    movaps xmm0, xmm1
.Lreturn_controller:
    movaps xmm6, xmmword ptr [rsp]
    add rsp, 0x10
    pop rbx
    ret
.Lbad_controller_register:
    mov eax, 0x7fc00000
    movd xmm0, eax
    jmp .Lreturn_controller
