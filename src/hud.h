/*
 * hud.h  -  2D text overlay (FPS, stats, toggles, help)
 */
#ifndef HUD_H
#define HUD_H

/* Draw the overlay. Call LAST in display(), before glutSwapBuffers(). It
 * saves and restores all state it touches. */
void hud_draw(void);

/* Show / hide the controls help panel */
void hud_toggle_help(void);

#endif /* HUD_H */
