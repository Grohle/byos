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
 * player handles an unplug by itself, as in stock). syspop.inc.c presents it (sp_kind 5).
 * Ejected on the computer: ByOS leaves the page itself (usb_gone_tick). */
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

/* The computer ejected the card: the LUN is empty and the card is not mounted here, but HiBy's page would stay up until
 * somebody taps its back arrow. ByOS taps it: the player goes back to where it was and mounts the card, and what was
 * copied is there (a new ByOS in ByOS/payload installs itself: sd_return_tick). Not at once: when it is the player that
 * gave the LUN up (cable out, the arrow tapped) it mounts the card by itself a moment later. With the panel off the
 * player ignores touches: the power key first. */
static double usb_gone_t; static int usb_gone_n;
static void usb_power_key(void)
{
    char p[32]; pwr_poll(); if (pwr_fd < 0) return;
    snprintf(p, sizeof p, "/proc/self/fd/%d", pwr_fd);
    int f = open(p, O_WRONLY | O_CLOEXEC); if (f < 0) return;
    for (int down = 1; down >= 0; down--) {
        struct input_event e[2]; mkev(e, EV_KEY, KEY_POWER, down); mkev(e + 1, EV_SYN, SYN_REPORT, 0);
        if (write(f, e, sizeof e) < 0) lg("usb: power key: %s", strerror(errno));
        if (down) msleep(80);
    }
    close(f);
}
/* the main loop, with the card not lent. The card and the connection are looked at all along, not only at the end: when ADB
 * joins the USB gadget (hibymod_adb.sh, some seconds after the start) the player sees the cable go and come back, mounts the
 * card and lends it again a second later. That was taken for an eject: this tapped the player out of its page and the
 * computer lost the card at every start with the cable in (the owner's R3 II, 26-12). */
static void usb_gone_tick(void)
{
    static double next;
    double t = now_ms(); if (!usb_gone_t || t < next) return;
    next = t + 150;
    if (sd_mounted()) { usb_gone_t = 0; return; }                                               /* the player has it back */
    if (!da_host_state()) { usb_gone_t = 0; lg("usb: the connection went away, the computer did not eject the card"); return; }
    if (t < usb_gone_t) return;
    if (launcher_on || is_home(visible())) { usb_gone_t = 0; return; }                          /* its page is gone */
    if (cur_down || hiby_modal) { usb_gone_t = t + 500; return; }
    if (sysfs_get(BL_PATH, 1) <= 0) {                     /* the key once; then whenever it is lit */
        if (!usb_gone_n) { usb_gone_n = 1; lg("usb: the computer ejected the card: panel on"); usb_power_key(); }
        usb_gone_t = now_ms() + 1000; return;
    }
    if (usb_gone_n++ >= 4) { usb_gone_t = 0; lg("usb: HiBy's page for the computer does not close"); return; }
    lg("usb: the computer ejected the card: back from HiBy's page");
    inj_tap(SK_BACK_X, SK_BACK_Y);
    usb_gone_t = now_ms() + 3000;
}

/* the main loop: 1 while the card is lent (ByOS steps aside) */
static int usb_lent_tick(void)
{
    int on = usb_lent();
    if (on && !usb_lent_on) {
        usb_lent_on = 1; usb_gone_t = 0;
        hud_active = 0; hud_cap = 0;
        if (launcher_on) launcher_leave();
        else if (st->capture && !sp_on) { cmd('R'); double t = now_ms(); while (st->capture && now_ms() - t < 200) msleep(2); }
        st->home_sub_on = 0;
        if (st->ov_on) { st->ov_on = 0; ov_cur = 0; cmd('O'); }
        lg("usb: card lent to the computer: the screen and touches are the player's");
    } else if (!on && usb_lent_on) {
        usb_lent_on = 0; usb_pop_req = 0;
        st->home_sub_on = 1;
        usb_gone_t = sd_mounted() ? 0 : now_ms() + 2500; usb_gone_n = 0;
        lg("usb: card back from the computer%s", usb_gone_t ? ", not mounted yet" : "");
        update_overlay();
    }
    return usb_lent_on;
}

static int usb_popup_needed(void) { return usb_pop_req; }
static void usb_popup_ack(void) { usb_pop_req = 0; usb_pop_t = now_ms(); }
static int usb_over(void) { return now_ms() - usb_pop_t > 9000 || !usb_lent() ? -1 : 0; }
static struct al *usb_alert(void)
{
    static struct al a; a = (struct al){ .title = tr("La SD está conectada al ordenador"), .msg = tr("USB_EJECT_FIRST"), .b = { tr("Aceptar") }, .nb = 1 };
    return &a;
}
static int usb_tap(int b, int y) { (void)b; (void)y; return 1; }
