/* Both HUD picture tables cover only the 18 original pilot weapon IDs.
 * Keep the actual ordnance ID for firing, ammunition and condition. */
#ifndef KENTAVRA_PVP_WEAPON_ART_H
#define KENTAVRA_PVP_WEAPON_ART_H

static inline unsigned pvp_weapon_art(unsigned id)
{
    /* Hegemony weapons in RESGAME 0x16E order. The equipment screen
     * and both cockpit pictures use the corresponding Centauri shape. */
    static const unsigned char art[] = { 6, 7, 9, 5, 6, 5, 8, 3, 10, 3, 10 };
    if (id >= 22 && id <= 32)
        return art[id - 22];
    return id < 18 ? id : 0;
}

/* The narrowest native panel leaves 73 pixels for the name in font 0x1F7.
 * Its drawing functions take writable strings. */
static inline char *pvp_weapon_label(unsigned id, char *stock)
{
    static char names[][20] = {
        "Heg Particle Beam", "Heg Railgun", "Heg Thermal Disr.",
        "Heg Pulsar", "Heg Heavy P. Beam", "Heg Tripulsar",
        "Heg EM Emitter", "Heg Grenade", "Heg Missile",
        "Heg Heavy Grenade", "Heg Heavy Missile"
    };
    return id >= 22 && id <= 32 ? names[id - 22] : stock;
}

#endif
