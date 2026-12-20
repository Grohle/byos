/* usbpop.inc.c - USB storage: the card is lent to the computer (HiBy's USB page, the gadget's LUN
 * holds /dev/mmcblk0 and the card is not mounted here).
 *
 * Leaving that page makes the player give the LUN up and mount the card here. When the computer
 * still has the card mounted, Windows (and macOS) lock the medium: the LUN cannot be released
 * (EBUSY), the player ignores that and mounts the card anyway, so two file systems write the same
 * card at once. Measured on the owner's R3 II (20-12): the copy on the PC breaks, the exFAT is left
 * dirty ("Volume was not properly unmounted"), and the player can hang and restart. ByOS's home
 * gesture, Control Centre and app opening all reach HiBy's home by tapping its back arrow
 * (back_to_home), so one swipe in the middle of a copy did exactly that.
 *
 * While the card is lent ByOS steps aside like it does for a HiBy dialog: no gestures, no home
 * bar, every touch goes to the player, and no automated back tap. HiBy's own back arrow goes
 * through only once the computer has let the card go (ejected there, or the LUN can be released);
 * otherwise this card explains to eject it on the computer first or to unplug the cable (the
 * player handles an unplug by itself, as in stock). syspop.inc.c presents it (sp_kind 5). */
#define USB_LUN "/sys/kernel/config/usb_gadget/android0/functions/mass_storage.0/lun.0/file"
static int usb_lent_on, usb_pop_req;
static double usb_pop_t;

/* the card is on the computer: the LUN has a backing file and the card is not mounted here */
static int usb_lent(void)
{
    static double next; static int last;
    double t = now_ms(); if (t < next) return last;
    next = t + 300;
    char b[64]; int f = open(USB_LUN, O_RDONLY | O_CLOEXEC);
    int n = f >= 0 ? (int)read(f, b, sizeof b - 1) : -1;
    if (f >= 0) close(f);
    last = n > 0 && b[0] == '/' && !sd_mounted();
    return last;
}
/* give the card back: release the LUN. 0 when the computer still holds it (EBUSY) */
static int usb_release(void)
{
    int f = open(USB_LUN, O_WRONLY | O_CLOEXEC); if (f < 0) return 1;
    int ok = write(f, "\n", 1) == 1; int e = errno;
    close(f);
    lg("usb: %s", ok ? "card released by the computer; back to the player" : e == EBUSY ? "the computer still holds the card: not left" : "could not release the card");
    return ok || e != EBUSY;
}
/* HiBy's back arrow on its USB page */
static int usb_back_hit(int x, int y) { return x < SK_BACK_X + 40 && y > SK_BACK_Y - 36 && y < SK_BACK_Y + 36; }

/* the main loop: 1 while the card is lent (ByOS steps aside) */
static int usb_lent_tick(void)
{
    int on = usb_lent();
    if (on && !usb_lent_on) {
        usb_lent_on = 1;
        hud_active = 0; hud_cap = 0;
        if (launcher_on) launcher_leave();
        else if (st->capture && !sp_on) { cmd('R'); double t = now_ms(); while (st->capture && now_ms() - t < 200) msleep(2); }
        st->home_sub_on = 0;
        if (st->ov_on) { st->ov_on = 0; ov_cur = 0; cmd('O'); }
        lg("usb: card lent to the computer: the screen and touches are the player's");
    } else if (!on && usb_lent_on) {
        usb_lent_on = 0; usb_pop_req = 0;
        st->home_sub_on = 1;
        lg("usb: card back from the computer");
        update_overlay();
    }
    return usb_lent_on;
}

static int usb_popup_needed(void) { return usb_pop_req; }
static void usb_popup_ack(void) { usb_pop_req = 0; usb_pop_t = now_ms(); }
static int usb_popup_expired(void) { return now_ms() - usb_pop_t > 9000 || !usb_lent(); }

#define UP_W 260
#define UP_H 188
static void usb_popup_draw(uint16_t *d, float progress)
{
    float p = progress < 0 ? 0 : progress > 1 ? 1 : progress;
    dim_buf(d, d, W * H, 32 - (int)(12 * p));
    int x = (W - UP_W) / 2, y = (H - UP_H) / 2 + (int)((1 - p) * 18);
    fill_rrect(d, x, y, UP_W, UP_H, 16, rgb(38, 38, 40), (int)(235 * p));
    if (p < 0.35f) return;
    uint16_t fg = blend565(rgb(38, 38, 40), 0xFFFF, (int)(32 * p));
    uint16_t sub = blend565(rgb(38, 38, 40), rgb(190, 190, 196), (int)(32 * p));
    uint16_t blue = blend565(rgb(38, 38, 40), rgb(10, 132, 255), (int)(32 * p));
    const char *t = tr("La SD está conectada al ordenador");
    int ty = y + 20, tw = tw_n(t, 16, -1);
    if (tw <= UP_W - 28) draw_text(d, (W - tw) / 2, ty + 16, t, 16, fg, UP_W - 28, 0, H);
    else ty += draw_wrapped(d, x + 14, ty, UP_W - 28, t, 16, fg, 20, 1) - 20;
    draw_wrapped(d, x + 16, ty + 30, UP_W - 32, tr("USB_EJECT_FIRST"), 13, sub, 18, 1);
    fill_rrect(d, x, y + UP_H - 44, UP_W, 1, 0, blend565(rgb(38, 38, 40), rgb(84, 84, 88), (int)(32 * p)), 255);
    const char *ok = tr("Aceptar");
    int ow = tw_n(ok, 16, -1); draw_text(d, (W - ow) / 2, y + UP_H - 16, ok, 16, blue, UP_W, 0, H);
}
/* modal while it is up: any touch closes it */
static int usb_popup_hit(int x, int y, float progress) { (void)x; (void)y; (void)progress; return 1; }
