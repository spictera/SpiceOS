.section .rodata.browser_default_font,"a",@progbits
.balign 16
.globl BrowserDefaultFontData
.type BrowserDefaultFontData,@object
BrowserDefaultFontData:
.incbin "assets/fonts/DejaVuSans.ttf"
.Lfont_end:
.size BrowserDefaultFontData,.Lfont_end-BrowserDefaultFontData
.balign 8
.globl BrowserDefaultFontSize
.type BrowserDefaultFontSize,@object
.size BrowserDefaultFontSize,8
BrowserDefaultFontSize:
.quad .Lfont_end-BrowserDefaultFontData
