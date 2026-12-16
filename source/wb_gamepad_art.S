/* wb_gamepad_art.S -- written by tools/make_gamepad_layout.py: the Options >
 * Controls pictures (wb_gamepad.c), zlib-compressed DXT5 DDS files, and a
 * table of them: {name, data, size, unpacked size} ..., {0}. Paths from the
 * repository's top, where the build runs. MIT. */
  .section .rodata.wb_gamepad_art, "a"
  .balign 4
  .global wb_gp_art
wb_gp_art:
  .4byte gp_n_en_port, gp_d_en_port, gp_e_en_port - gp_d_en_port, 1048704
  .4byte gp_n_en_game, gp_d_en_game, gp_e_en_game - gp_d_en_game, 1048704
  .4byte gp_n_de_port, gp_d_de_port, gp_e_de_port - gp_d_de_port, 1048704
  .4byte gp_n_de_game, gp_d_de_game, gp_e_de_game - gp_d_de_game, 1048704
  .4byte gp_n_fr_port, gp_d_fr_port, gp_e_fr_port - gp_d_fr_port, 1048704
  .4byte gp_n_fr_game, gp_d_fr_game, gp_e_fr_game - gp_d_fr_game, 1048704
  .4byte gp_n_es_port, gp_d_es_port, gp_e_es_port - gp_d_es_port, 1048704
  .4byte gp_n_es_game, gp_d_es_game, gp_e_es_game - gp_d_es_game, 1048704
  .4byte gp_n_pl_port, gp_d_pl_port, gp_e_pl_port - gp_d_pl_port, 1048704
  .4byte gp_n_pl_game, gp_d_pl_game, gp_e_pl_game - gp_d_pl_game, 1048704
  .4byte gp_n_cz_port, gp_d_cz_port, gp_e_cz_port - gp_d_cz_port, 1048704
  .4byte gp_n_cz_game, gp_d_cz_game, gp_e_cz_game - gp_d_cz_game, 1048704
  .4byte gp_n_hu_port, gp_d_hu_port, gp_e_hu_port - gp_d_hu_port, 1048704
  .4byte gp_n_hu_game, gp_d_hu_game, gp_e_hu_game - gp_d_hu_game, 1048704
  .4byte gp_n_tr_port, gp_d_tr_port, gp_e_tr_port - gp_d_tr_port, 1048704
  .4byte gp_n_tr_game, gp_d_tr_game, gp_e_tr_game - gp_d_tr_game, 1048704
  .4byte gp_n_buttons, gp_d_buttons, gp_e_buttons - gp_d_buttons, 44344
  .4byte 0, 0, 0, 0
gp_n_en_port:
  .asciz "en_port"
gp_n_en_game:
  .asciz "en_game"
gp_n_de_port:
  .asciz "de_port"
gp_n_de_game:
  .asciz "de_game"
gp_n_fr_port:
  .asciz "fr_port"
gp_n_fr_game:
  .asciz "fr_game"
gp_n_es_port:
  .asciz "es_port"
gp_n_es_game:
  .asciz "es_game"
gp_n_pl_port:
  .asciz "pl_port"
gp_n_pl_game:
  .asciz "pl_game"
gp_n_cz_port:
  .asciz "cz_port"
gp_n_cz_game:
  .asciz "cz_game"
gp_n_hu_port:
  .asciz "hu_port"
gp_n_hu_game:
  .asciz "hu_game"
gp_n_tr_port:
  .asciz "tr_port"
gp_n_tr_game:
  .asciz "tr_game"
gp_n_buttons:
  .asciz "buttons"
  .balign 4
gp_d_en_port:
  .incbin "assets/gamepad/gamepad_en_port.dds.z"
gp_e_en_port:
  .balign 4
gp_d_en_game:
  .incbin "assets/gamepad/gamepad_en_game.dds.z"
gp_e_en_game:
  .balign 4
gp_d_de_port:
  .incbin "assets/gamepad/gamepad_de_port.dds.z"
gp_e_de_port:
  .balign 4
gp_d_de_game:
  .incbin "assets/gamepad/gamepad_de_game.dds.z"
gp_e_de_game:
  .balign 4
gp_d_fr_port:
  .incbin "assets/gamepad/gamepad_fr_port.dds.z"
gp_e_fr_port:
  .balign 4
gp_d_fr_game:
  .incbin "assets/gamepad/gamepad_fr_game.dds.z"
gp_e_fr_game:
  .balign 4
gp_d_es_port:
  .incbin "assets/gamepad/gamepad_es_port.dds.z"
gp_e_es_port:
  .balign 4
gp_d_es_game:
  .incbin "assets/gamepad/gamepad_es_game.dds.z"
gp_e_es_game:
  .balign 4
gp_d_pl_port:
  .incbin "assets/gamepad/gamepad_pl_port.dds.z"
gp_e_pl_port:
  .balign 4
gp_d_pl_game:
  .incbin "assets/gamepad/gamepad_pl_game.dds.z"
gp_e_pl_game:
  .balign 4
gp_d_cz_port:
  .incbin "assets/gamepad/gamepad_cz_port.dds.z"
gp_e_cz_port:
  .balign 4
gp_d_cz_game:
  .incbin "assets/gamepad/gamepad_cz_game.dds.z"
gp_e_cz_game:
  .balign 4
gp_d_hu_port:
  .incbin "assets/gamepad/gamepad_hu_port.dds.z"
gp_e_hu_port:
  .balign 4
gp_d_hu_game:
  .incbin "assets/gamepad/gamepad_hu_game.dds.z"
gp_e_hu_game:
  .balign 4
gp_d_tr_port:
  .incbin "assets/gamepad/gamepad_tr_port.dds.z"
gp_e_tr_port:
  .balign 4
gp_d_tr_game:
  .incbin "assets/gamepad/gamepad_tr_game.dds.z"
gp_e_tr_game:
  .balign 4
gp_d_buttons:
  .incbin "assets/gamepad/gamepad_buttons.patch.z"
gp_e_buttons:
  .section .note.GNU-stack, "", %progbits
