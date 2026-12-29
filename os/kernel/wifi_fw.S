// The Wi-Fi chip's program, from tools-src/wififw.py. Not in git: it is the maker's.
    .section .rodata
    .globl wifi_fw
    .p2align 4
wifi_fw:
#ifdef VIRT
    .fill 65141, 1, 0x5a
#elif defined(PUBLIC)
    .fill 65141, 1, 0
#else
    .incbin "build/wifi_fw.bin"
#endif
