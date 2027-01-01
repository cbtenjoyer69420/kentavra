/* Co-op actions exposed by cmd_260D10 and completed by mfd_27065C /
 * mfd_270930. The campaign's recommended roster alone misses some actions. */
#ifndef KENTAVRA_PVP_ROLES_H
#define KENTAVRA_PVP_ROLES_H
#include <limits.h>

enum { PVP_PILOT=0, PVP_ELECTRONICS, PVP_REPAIR, PVP_DEMO, PVP_FLIGHT };

static inline int pvp_role(unsigned mission, unsigned mask, unsigned id)
{
    if (id>=sizeof(mask)*CHAR_BIT || !(mask & (1u<<id))) return PVP_PILOT;
    /* Count only connected pilots below this slot. Two or more means
     * both specialist seats are already taken. */
    unsigned before=mask & ((1u<<id)-1u);
    if (before & (before-1u)) return PVP_PILOT;
    switch (mission) {
    case 5: case 32:
        return before ? PVP_REPAIR : PVP_ELECTRONICS;
    case 30:
        return before ? PVP_FLIGHT : PVP_ELECTRONICS;
    case 21: case 24: case 25:
        return before ? PVP_DEMO : PVP_ELECTRONICS;
    case 23: case 27: case 31: case 34:
        return before ? PVP_PILOT : PVP_DEMO;
    case 33:
        return before ? PVP_PILOT : PVP_ELECTRONICS;
    default:
        return PVP_PILOT;
    }
}

static inline const char *pvp_role_name(int role)
{
    switch (role) {
    case PVP_ELECTRONICS: return "Electronics";
    case PVP_REPAIR: return "Repair";
    case PVP_DEMO: return "Demolitions";
    case PVP_FLIGHT: return "Flight";
    default: return "Pilot";
    }
}

static inline const char *pvp_specialists(unsigned mission)
{
    /* Preview both seats, independent of how many pilots have joined. */
    switch (pvp_role(mission,3,1)) {
    case PVP_REPAIR: return "Electronics + Repair";
    case PVP_DEMO: return "Electronics + Demo";
    case PVP_FLIGHT: return "Electronics + Flight";
    default: {
        int role=pvp_role(mission,3,0);
        return role==PVP_PILOT ? "" : pvp_role_name(role);
    }
    }
}
#endif
