; SHCL passes (destination, source limb, factor, carry) in R4 to R7.
; Store the low word of source * factor + *destination + carry; return the high word.
    .export _ce_tls_mla
    .section .text, code, align=4

_ce_tls_mla: .entry
    .prolog
    dmulu.l R5,R6
    sts     MACH,R3
    sts     MACL,R2
    mov.l   @R4,R1
    mov     #0,R0
    clrt
    addc    R7,R2
    addc    R0,R3
    clrt
    addc    R1,R2
    addc    R0,R3
    mov.l   R2,@R4
    rts
    mov     R3,R0
    .endf

    .end
