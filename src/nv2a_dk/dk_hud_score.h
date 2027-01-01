/* The combo, its total and Jet Technique's score as the HUD draws them, from
 * what the port reads (port/recomp_manual.c). Apart from the overlay, so
 * that tests/combo_slide can follow a trick from the game's call to the
 * number on the screen. Needs HkState and the readers declared first. */
#ifndef DK_HUD_SCORE_H
#define DK_HUD_SCORE_H

static inline void hud_score_state(HkState *s, int style)
{
    if (xbox_hud_read_score) {
        int fin;
        xbox_hud_read_score(&s->show_score, &s->score, &s->show_combo,
                            &s->combo_base, &s->combo_mult, &s->combo_accum,
                            &s->combo_total, &s->combo_fade, &fin,
                            &s->show_tricks, &s->tricks);
        s->combo_finished = fin;
        if (xbox_hud_combo_hold) s->combo_hold = xbox_hud_combo_hold();
    }
    if (style == 3 && xbox_hud_read_jet) {
        /* Jet Technique's score stays where a combo's total would go, and the
         * combo under it. Anywhere else the combo's total is left alone: this
         * read used to go straight into it, a 0 over every total (Jan 1, 2027). */
        unsigned jet = 0;
        if (xbox_hud_read_jet(&jet)) {
            s->score = jet;
            s->show_score = 1;
            if (s->combo_finished) s->show_combo = s->combo_finished = 0;
        }
    }
}

#endif
