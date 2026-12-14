/* The About window: logo, version, authorship and licence. */
#include "ui.h"

#ifndef AMPLITUDE_VERSION       /* set by the Makefile */
#define AMPLITUDE_VERSION "dev"
#endif

#define TEXT_X    104       /* to the right of the logo */
#define LINK_X    16
#define LINK_Y    122
#define LINK_W    ((int)(sizeof ABOUT_URL - 1) * 6)

/* The text takes all of the built-in width, so a thicker frame has to go
 * around it: one piece of the skin's title bar more. */
int about_w(const Skin *skin)
{
    return skin->builtin[SKIN_GEN] ? ABOUT_W : ABOUT_W + 25;
}

/* What that leaves over on the left. */
static int spare_x(const Skin *skin)
{
    return (dialog_inner_w(skin, about_w(skin)) - ABOUT_W) / 2;
}

int about_hit(const Skin *skin, int x, int y)
{
    int element = dialog_hit(skin, about_w(skin), &x, &y, UI_ABOUT_TITLEBAR, UI_ABOUT_CLOSE);

    if (element)
        return element;
    x -= spare_x(skin);
    if (x >= LINK_X && x < LINK_X + LINK_W && y >= LINK_Y && y < LINK_Y + 11)
        return UI_ABOUT_LINK;
    return UI_NONE;
}

void about_draw(uint32_t *framebuffer, int scale, const Skin *skin, int focused, int pressed)
{
    Canvas canvas, *c = &canvas;
    int w = about_w(skin), h = ABOUT_H + dialog_extra_h(skin);

    gfx_init(c, framebuffer, w, h, scale);
    dialog_frame(c, skin, w, h, "ABOUT", focused, pressed == UI_ABOUT_CLOSE);
    c->ox += spare_x(skin);

    skin_draw_logo(c, 16, 27, 44);
    gfx_text(c, TEXT_X, 26, "AMPLITUDE PLAYER", skin->dialog.text);
    gfx_utext(c, &font_list, TEXT_X, 37, "Version " AMPLITUDE_VERSION, skin->dialog.text);
    gfx_utext(c, &font_list, TEXT_X, 53, "Inspired by the past.", skin->dialog.text);
    gfx_utext(c, &font_list, TEXT_X, 63, "Built for the future.", skin->dialog.text);

    dialog_line(c, skin, 12, 82, ABOUT_W - 24);
    gfx_utext(c, &font_list, 16, 89, "\xC2\xA9 2026 Sr\xC4\x91" "an Rudi\xC4\x87", skin->dialog.text);
    gfx_utext(c, &font_list, 16, 100, "Free software: GPL version 3 or later.", skin->dialog.text);
    gfx_utext(c, &font_list, 16, 111, "Provided as is, without warranty.", skin->dialog.text);
    /* The address is underlined, as a link: a click opens it. */
    gfx_utext(c, &font_list, LINK_X, LINK_Y, ABOUT_URL, skin->dialog.link);
    gfx_hline(c, LINK_X, LINK_Y + 10, gfx_utext_width(scale, &font_list, ABOUT_URL), skin->dialog.link);
}
