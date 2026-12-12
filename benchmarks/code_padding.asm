; This file puts ALIA_BENCHMARK_CODE_PADDING bytes before all of the code in
; the executable that it's linked into, which moves every function by that
; much. Builds with different amounts of padding run the same code at
; different places, which shows how much of a difference between two builds
; comes from where their hot code happens to land (e.g., relative to the
; CPU's fetch blocks and its cache of decoded instructions) rather than from
; the code itself.
;
; The MSVC linker sorts the parts of a section by the text after the `$` in
; their names, and the compiler puts code in `.text$mn`, so `.text$a` comes
; before all of it. It's assembly because the padding has to be marked as
; code, or the linker puts it in a section of its own. The linker keeps it
; without a reference, since it's in an object file rather than a library.

IFNDEF ALIA_BENCHMARK_CODE_PADDING
.ERR <ALIA_BENCHMARK_CODE_PADDING must be defined.>
ENDIF

PADDING SEGMENT ALIGN(16) READ EXECUTE 'CODE' ALIAS(".text$a")
    BYTE ALIA_BENCHMARK_CODE_PADDING DUP (0CCh)
PADDING ENDS

END
