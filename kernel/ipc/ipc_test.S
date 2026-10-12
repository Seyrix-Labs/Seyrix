.section .rodata
.global ipc_test_boot_receive,ipc_test_receive,ipc_test_receive_end
.global ipc_test_boot_send,ipc_test_send,ipc_test_send_end
.global ipc_test_peer_send,ipc_test_peer_receive,ipc_test_peer_end
/* Isolated regression images, loaded into independent user address spaces.
 * Fixed ABI immediates are checked against the C contract by ipc_test.c. */
.macro pair
    mov $23,%eax
    xor %edi,%edi
    mov $0x600000,%edx
    syscall
.endm
.macro ipc op
    mov $23,%eax
    mov $\op,%edi
    mov 0x600000,%rsi
    mov $0x600040,%edx
    xor %r10d,%r10d
    syscall
.endm
ipc_test_boot_receive:
    pair
ipc_test_receive:
    ipc 4
1:  pause
    jmp 1b
ipc_test_receive_end:
ipc_test_boot_send:
    pair
    mov $8,%r12d
2:  ipc 3
    dec %r12d
    jnz 2b
ipc_test_send:
    ipc 3
3:  pause
    jmp 3b
ipc_test_send_end:
ipc_test_peer_send:
    mov 0x600200,%r12
4:  ipc 3
    dec %r12d
    jnz 4b
    jmp 6f
ipc_test_peer_receive:
    mov 0x600200,%r12
5:  ipc 4
    dec %r12d
    jnz 5b
6:  mov %rax,0x600210
    movq $1,0x600218
7:  pause
    jmp 7b
ipc_test_peer_end:
.section .note.GNU-stack,"",@progbits
