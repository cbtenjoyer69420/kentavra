#ifndef KENTAVRA_PVP_MAPS_H
#define KENTAVRA_PVP_MAPS_H

/* Zero-based scenario builder order from RESCUSTM.RES, resource 0x974.
 * Keep the original Arena start. The other centers leave room for the
 * mirrored spawn lanes, up to five squares east/west and sixteen north/south. */
static const struct {
    const char *file, *name;
    unsigned short x, y;
} pvp_maps[] = {
    {"missaren.res", "Arena",        256, 256},
    {"misscoas.res", "Coastline",    405, 230},
    {"missgrid.res", "Grid",         111, 306},
    {"missfarm.res", "Farms",        271, 158},
    {"misslake.res", "Lake",         183, 304},
    {"missflat.res", "Flatland",     256, 256},
    {"missvale.res", "Valley",       307, 246},
    {"misssand.res", "SandDunes",    217, 238},
    {"misssmug.res", "MountainBase", 276, 216},
    {"missimbr.res", "Lunar",        225, 331},
    {"misswild.res", "Wilderness",   102, 369},
    {"missice.res",  "IcyPonds",     387, 208},
    {"missdval.res", "DeathValley",  323, 333},
    {"misspenn.res", "Peninsula",    159,  57},
    {"misskeep.res", "Keep",         311, 138}
};

static inline const char *pvp_map_file(unsigned map)
{
    if (map >= sizeof pvp_maps / sizeof *pvp_maps) map = 0;
    return pvp_maps[map].file;
}

static inline const char *pvp_map_name(unsigned map)
{
    if (map >= sizeof pvp_maps / sizeof *pvp_maps) map = 0;
    return pvp_maps[map].name;
}

static inline void pvp_map_center(unsigned map, int *x, int *y)
{
    if (map >= sizeof pvp_maps / sizeof *pvp_maps) map = 0;
    *x = pvp_maps[map].x;
    *y = pvp_maps[map].y;
}

/* Terrain-only matches. Indexed by mission resource ID, independent of
 * campaign order. Starts favor passable ground near the 0xB0 drop point.
 * Missions 32 and 33 share MAP32.RES. */
static inline void pvp_campaign_center(unsigned mission, int *x, int *y)
{
    static const unsigned short centers[][2] = {
        [ 1] = {269,173}, [ 2] = {400,295}, [ 3] = {318,214}, [ 4] = {300,108},
        [ 5] = {273,319}, [ 6] = {261,167}, [ 7] = {113,207}, [ 8] = {153,430},
        [ 9] = {149,363}, [10] = {331,317}, [11] = {403,242}, [12] = {261,236},
        [13] = {299,240}, [14] = {312,132}, [15] = {248,240}, [16] = {369,398},
        [17] = {281,319},                  [19] = {234,280}, [20] = {268,322},
        [21] = {361,369}, [22] = {301,195}, [23] = {188,382}, [24] = {332,313},
        [25] = {307,270}, [26] = {328,260}, [27] = {140,251},
        [29] = {196,309}, [30] = { 99,398}, [31] = {217,244}, [32] = {331,222},
        [33] = {331,222}, [34] = {239,252}, [35] = {306,227}, [36] = {257,360},
        [37] = {263,223}, [38] = {283,335}, [39] = {137,306},
        [46] = {287,227}, [47] = {287,219}
    };
    if (mission >= sizeof centers / sizeof *centers || !centers[mission][0]) {
        pvp_map_center(0, x, y);
        return;
    }
    *x = centers[mission][0];
    *y = centers[mission][1];
}

#endif
