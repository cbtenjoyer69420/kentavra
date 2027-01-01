/* Shared stock outfitting rules for the lobby, host and clients.
 * Kit nibbles 0..3 are the two mounts on each arm, 4 the ASF, 5 the suit.
 * The allowed mask uses separate bits for each selectable item. */
#ifndef KENTAVRA_PVP_KIT_H
#define KENTAVRA_PVP_KIT_H
#include "pvp_weapon_art.h"

#define PVP_TERRAIN 15  /* terrain only, indexed by room.mission */
#define PVP_MAP_MAX PVP_TERRAIN
#define PVP_WEAPONS 0x00007ffcu  /* RESMISS 0x6B4, IDs 2..14 */
/* Self-contained ASF equipment: Auto-Doc, Dynamo, Jump Jet Booster,
 * Universal Backup and Personal Shield. Deployables need world events. */
#define PVP_PACK_BIT 13
#define PVP_PACKS (0x13cu << PVP_PACK_BIT) /* ASF IDs 2,3,4,5,8 */
#define PVP_SUIT_BIT 22
#define PVP_SUIT_COUNT 9
#define PVP_CENTAURI_SUITS (7u << PVP_SUIT_BIT)
#define PVP_HEG_SUITS (63u << (PVP_SUIT_BIT+3))
#define PVP_SUITS (PVP_CENTAURI_SUITS | PVP_HEG_SUITS)
#define PVP_CAR_BIT 0
#define PVP_CARS (1u << PVP_CAR_BIT) /* optional match rule, off by default */
#define PVP_HEG_BIT 1
#define PVP_HEG_ALLOWED (1u << PVP_HEG_BIT)
#define PVP_ALL (PVP_WEAPONS | PVP_PACKS | PVP_SUITS | PVP_HEG_ALLOWED)

#define PVP_SLOT(kit,i) (((unsigned)(kit) >> (4u * (i))) & 15u)
#define PVP_ASF(kit) PVP_SLOT(kit,4)
#define PVP_SUIT(kit) PVP_SLOT(kit,5)
#define PVP_DOUBLE(id) ((id) == 10u || ((id) >= 12u && (id) <= 14u))

/* Kit bit 24 selects a whole Hegemony loadout. Keep the four custom
 * mounts underneath so switching back restores the pilot's selections.
 * The original Hegemony IDs exceed a nibble and never come from the wire. */
#define PVP_HEG_KIT (1u << 24)
static inline unsigned pvp_kit_weapon(unsigned kit, unsigned slot)
{
    /* Common campaign loadouts from MISS*.RES 0xAD. Scout controls use
     * mounts 1 and 3, so the Stinger carries one weapon on each arm. */
    static const unsigned char weapons[][4] = {
        {25, 0,22, 0}, /* Stinger */
        {25,29,22, 0}, /* Assault */
        {27,29,22, 0}, /* Juggernaut */
        {26,29,27,24}, /* Clone Warrior Mk I */
        {30,23,24, 0}, /* Mk II */
        {31,26,30,23}  /* Mk III */
    };
    if (slot >= 4) return 0;
    if (!(kit & PVP_HEG_KIT)) return PVP_SLOT(kit,slot);
    unsigned suit = PVP_SUIT(kit);
    return suit >= 3 && suit < PVP_SUIT_COUNT ? weapons[suit-3][slot] : 0;
}

static inline int pvp_heg_allowed(unsigned suit, unsigned allowed)
{
    if (suit < 3 || suit >= PVP_SUIT_COUNT) return 0;
    unsigned need = PVP_HEG_ALLOWED | (1u << (PVP_SUIT_BIT+suit));
    unsigned kit = (suit<<20) | PVP_HEG_KIT;
    /* Each Hegemony weapon shares its Centauri equivalent's ban and icon. */
    for (unsigned i=0; i<4; i++) {
        unsigned weapon = pvp_kit_weapon(kit,i);
        if (weapon) need |= 1u << pvp_weapon_art(weapon);
    }
    return (allowed & need) == need;
}

/* Like termscr.c's squad equipment screen, a Scout has only two single
 * mounts. The M-B Cannon and Accelerator require Heavy armor. */
static inline unsigned pvp_suit_weapons(unsigned suit, unsigned allowed)
{
    if (suit >= PVP_SUIT_COUNT || !(allowed & (1u << (PVP_SUIT_BIT + suit)))) return 0;
    suit %= 3;
    unsigned mask = allowed & PVP_WEAPONS;
    if (suit != 2) mask &= ~((1u << 13) | (1u << 14));
    if (!suit) mask &= ~((1u << 10) | (1u << 12));
    return mask;
}

/* For a nonempty, 16-bit selection mask. */
static inline unsigned pvp_pick_item(unsigned mask, unsigned current, unsigned fallback)
{
    if (mask & (1u << current)) return current;
    if (mask & (1u << fallback)) return fallback;
    for (unsigned i = 0; i < 16; i++)
        if (mask & (1u << i)) return i;
    return 0;
}

static inline unsigned pvp_fix_kit(unsigned kit, unsigned allowed)
{
    unsigned packs = (allowed & PVP_PACKS) >> PVP_PACK_BIT;
    unsigned suit = PVP_SUIT(kit);
    unsigned weapons = pvp_suit_weapons(suit, allowed);
    if (!packs) return 0;
    if (!weapons) {
        /* Prefer Standard when the selected suit has become unavailable. */
        for (unsigned i = 0; i < PVP_SUIT_COUNT; i++) {
            suit = (i + 1) % PVP_SUIT_COUNT;
            weapons = pvp_suit_weapons(suit, allowed);
            if (weapons) break;
        }
        if (!weapons) return 0;
    }
    unsigned asf = pvp_pick_item(packs, PVP_ASF(kit), 3);
    unsigned fixed = (suit << 20) | (asf << 16);
    if ((kit & PVP_HEG_KIT) && suit == PVP_SUIT(kit) && pvp_heg_allowed(suit,allowed))
        fixed |= PVP_HEG_KIT;
    unsigned singles = weapons & ~((1u << 10) | (7u << 12));
    for (unsigned i = 0; i < 4; i += 2) {
        unsigned first = PVP_SLOT(kit, i), second = PVP_SLOT(kit, i + 1);
        /* Keep a usable secondary if a ban removed the primary. */
        if (!(weapons & (1u << first)) && (singles & (1u << second)))
            first = pvp_pick_item(singles, 4, second);
        else
            first = pvp_pick_item(weapons, first, 4);
        fixed |= first << (4 * i);
        if (suit % 3 && !PVP_DOUBLE(first))
            fixed |= pvp_pick_item(singles, second, first) << (4 * (i + 1));
    }
    return fixed;
}

static inline int pvp_valid_kit(unsigned kit, unsigned allowed)
{
    return kit != 0 && pvp_fix_kit(kit, allowed) == kit;
}

static inline unsigned pvp_default_kit(unsigned allowed)
{
    /* Standard, Dynamo, Laser + Railgun and Particle Beam + Grenade Launcher. */
    return pvp_fix_kit(0x133674u, allowed);
}

static inline unsigned pvp_side_allowed(unsigned allowed, int hog)
{
    return allowed & ~(hog ? PVP_CENTAURI_SUITS : PVP_HEG_SUITS | PVP_HEG_ALLOWED);
}

static inline unsigned pvp_side_default(unsigned allowed, int hog)
{
    allowed = pvp_side_allowed(allowed,hog);
    if (!hog) return pvp_default_kit(allowed);
    /* Prefer Assault, with a native kit when its weapons are allowed. */
    unsigned kit = pvp_fix_kit(0x433674u,allowed);
    if (kit && pvp_heg_allowed(PVP_SUIT(kit),allowed)) kit |= PVP_HEG_KIT;
    return kit;
}

#endif
