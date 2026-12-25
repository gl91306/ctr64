/* The template of a game's HOME Menu title (forwarder/build.py), built into the program */
    .section .rodata.home_icon_template, "a"
    .balign 16
    .global home_icon_template
home_icon_template:
    .incbin "forwarder.bin"
