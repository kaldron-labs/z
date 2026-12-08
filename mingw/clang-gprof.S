/* The MinGW gprof startup object uses GNU ld's end-of-text symbol. */
.section .text$zzzz,"xr"
.globl etext
etext:

/* Clang calls mcount. The x64 MinGW libgmon entry point is _mcount.
   Its COFF symbol table also declares _mcount_top. */
.text
.globl mcount
.globl _mcount_top
_mcount_top:
mcount:
    jmp _mcount
