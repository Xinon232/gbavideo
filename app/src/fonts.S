/* halimj, 2026. GPL-3.0-or-later.
 * SuperFW font glyphs (GPL-3.0-or-later; UNSCII / GNU Unifont sources): the
 * whole pack (Latin, Greek, Cyrillic, Japanese, Chinese, Korean), the same file
 * as gbawiki and GBAVocab (app/vendor/superfw_font/NOTICE.txt). */
    .section .rodata.font_pack_main,"a"
    .align 2
    .global font_pack_main
font_pack_main:
    .incbin "fonts.pack"
    .section .note.GNU-stack,"",%progbits
