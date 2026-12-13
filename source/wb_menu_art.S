/* wb_menu_art.S -- the settings screen's pictures, built into the program:
 * assets/menu/background.jpg and logo.png (paths from the repository's top,
 * where the build runs). wb_menu.c decodes them (wb_image.c). MIT. */
  .section .rodata.wb_menu_art, "a"
  .balign 4
  .global wb_art_bg, wb_art_bg_end, wb_art_logo, wb_art_logo_end
wb_art_bg:
  .incbin "assets/menu/background.jpg"
wb_art_bg_end:
  .balign 4
wb_art_logo:
  .incbin "assets/menu/logo.png"
wb_art_logo_end:
  .section .note.GNU-stack, "", %progbits
