/* view_tables.h — the Dance View's text and layout and the EXE's UI fonts: content (the language's frontend.bdat;
 * src/extract/extract_ui.c). English only; positions are in the original's 512 x 256 screen. Zeroed until the content loads. */
#ifndef BUST_APP_VIEW_TABLES_H
#define BUST_APP_VIEW_TABLES_H

#include "../script/content.h"

#define bust_view_move_name      (bust_content_get()->ui.view_move_name)
#define bust_view_move_id        (bust_content_get()->ui.view_move_id)     /* the move id each menu entry plays (0x8009fe00) */
#define bust_view_move_beats     (bust_content_get()->ui.view_move_beats)  /* its length in beats, 0 = natural speed (0x8009fe44) */
#define bust_view_preset_base    (bust_content_get()->ui.view_preset_base) /* the preset sequences' base entries (0x8009fe88) */
#define bust_view_s_route        (bust_content_get()->ui.view_label[BUST_VIEW_S_ROUTE])
#define bust_view_s_no_fmt       (bust_content_get()->ui.view_label[BUST_VIEW_S_NO_FMT])
#define bust_view_s_speed        (bust_content_get()->ui.view_label[BUST_VIEW_S_SPEED])
#define bust_view_s_camera       (bust_content_get()->ui.view_label[BUST_VIEW_S_CAMERA])
#define bust_view_s_random       (bust_content_get()->ui.view_label[BUST_VIEW_S_RANDOM])
#define bust_view_s_camera2      (bust_content_get()->ui.view_label[BUST_VIEW_S_CAMERA2])
#define bust_view_s_move         (bust_content_get()->ui.view_label[BUST_VIEW_S_MOVE])
#define bust_view_s_display      (bust_content_get()->ui.view_label[BUST_VIEW_S_DISPLAY])
#define bust_view_s_cross_label  (bust_content_get()->ui.view_label[BUST_VIEW_S_CROSS_LABEL])
#define bust_view_s_zoom_out     (bust_content_get()->ui.view_label[BUST_VIEW_S_ZOOM_OUT])
#define bust_view_s_zoom_in      (bust_content_get()->ui.view_label[BUST_VIEW_S_ZOOM_IN])
#define bust_view_s_back         (bust_content_get()->ui.view_label[BUST_VIEW_S_BACK])
#define bust_view_x_label        (bust_content_get()->ui.view_x_label)
#define bust_view_x_display      (bust_content_get()->ui.view_x_display)
#define bust_view_x_cross        (bust_content_get()->ui.view_x_cross)
#define bust_view_x_onoff        (bust_content_get()->ui.view_x_onoff)
#define bust_view_x_onoff_free   (bust_content_get()->ui.view_x_onoff_free)
#define bust_view_cam_pos        (bust_content_get()->ui.view_cam_pos)

/* The EXE's four UI fonts (glyph tables 0x80054558 + 0x1e4 * font, faces 0x80068438 as boot fn 0x8001e860 sets them): the
 * cell height, the face {u base, v base, palette row base} and the glyphs {u, v, w} from character 0x20 (u = 0xff: none). */
#define bust_font_cell   (bust_content_get()->ui.font_cell)
#define bust_font_face   (bust_content_get()->ui.font_face)
#define bust_font_glyph  (bust_content_get()->ui.font_glyph)
#define bust_credit_glyph (bust_content_get()->ui.credit_glyph)   /* the credits' glyphs {u, v, w, h} from 0x20 (w = 0: a gap) */
#define bust_credit_emblem_off (bust_content_get()->ui.credit_emblem_off)   /* the extra codes 0xb1..0xdd: {dx, dy} */

#endif
