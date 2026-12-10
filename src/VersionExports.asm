; Preserve the x64 Windows argument registers, resolve the real system library,
; then tail-call its matching export. No game or Windows API is reimplemented.
option casemap:none
EXTERN InitializeVersionProxy:PROC
EXTERN g_versionExports:QWORD
.code
FORWARD_EXPORT MACRO name:req, slot:req
PUBLIC name
name PROC FRAME
    sub rsp, 0A8h
    .allocstack 0A8h
    .endprolog
    mov [rsp+20h], rcx
    mov [rsp+28h], rdx
    mov [rsp+30h], r8
    mov [rsp+38h], r9
    movdqu [rsp+40h], xmm0
    movdqu [rsp+50h], xmm1
    movdqu [rsp+60h], xmm2
    movdqu [rsp+70h], xmm3
    call InitializeVersionProxy
    mov rcx, [rsp+20h]
    mov rdx, [rsp+28h]
    mov r8, [rsp+30h]
    mov r9, [rsp+38h]
    movdqu xmm0, [rsp+40h]
    movdqu xmm1, [rsp+50h]
    movdqu xmm2, [rsp+60h]
    movdqu xmm3, [rsp+70h]
    add rsp, 0A8h
    jmp QWORD PTR [g_versionExports + slot * 8]
name ENDP
ENDM
FORWARD_EXPORT Proxy_GetFileVersionInfoA, 0
FORWARD_EXPORT Proxy_GetFileVersionInfoByHandle, 1
FORWARD_EXPORT Proxy_GetFileVersionInfoExA, 2
FORWARD_EXPORT Proxy_GetFileVersionInfoExW, 3
FORWARD_EXPORT Proxy_GetFileVersionInfoSizeA, 4
FORWARD_EXPORT Proxy_GetFileVersionInfoSizeExA, 5
FORWARD_EXPORT Proxy_GetFileVersionInfoSizeExW, 6
FORWARD_EXPORT Proxy_GetFileVersionInfoSizeW, 7
FORWARD_EXPORT Proxy_GetFileVersionInfoW, 8
FORWARD_EXPORT Proxy_VerFindFileA, 9
FORWARD_EXPORT Proxy_VerFindFileW, 10
FORWARD_EXPORT Proxy_VerInstallFileA, 11
FORWARD_EXPORT Proxy_VerInstallFileW, 12
FORWARD_EXPORT Proxy_VerLanguageNameA, 13
FORWARD_EXPORT Proxy_VerLanguageNameW, 14
FORWARD_EXPORT Proxy_VerQueryValueA, 15
FORWARD_EXPORT Proxy_VerQueryValueW, 16
END
