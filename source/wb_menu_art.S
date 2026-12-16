/* wb_menu_art.S -- the settings screen's pictures, built into the program:
 * assets/menu/background.jpg and logo.png, and assets/gamepad's pictures (paths from the repository's top,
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
  /* the Options > Controls picture (wb_gamepad.c): DXT5, 1024 x 1024 */
  .balign 16
  .global wb_art_gp_port, wb_art_gp_port_end, wb_art_gp_game, wb_art_gp_game_end
wb_art_gp_port:
  .incbin "assets/gamepad/gamepad_layout_port.dds"
wb_art_gp_port_end:
  .balign 16
wb_art_gp_game:
  .incbin "assets/gamepad/gamepad_layout_game.dds"
wb_art_gp_game_end:
  .section .note.GNU-stack, "", %progbits
