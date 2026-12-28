/* Class 5 includes both physical ammunition and non-visible ray records.
 * Class 6 supplies the ray's actual beams and particles. */
#ifndef PORT_PROJECTILES_H
#define PORT_PROJECTILES_H
enum { SHOT_LEGACY, SHOT_IN_GRID, SHOT_TRACE };
static inline int projectile_visible(unsigned flags, int is_ray)
{
    return flags == SHOT_IN_GRID || (flags == SHOT_LEGACY && !is_ray);
}

/* Ordnance IDs in RESSIM 0x39B and their names in RESGAME 0x16E. */
static inline int projectile_missile(unsigned type)
{
    return type == 10 || type == 30 || type == 32;
}

/* Keep the stock grenade. The other shells use the same 10x9 canvas,
 * hotspot and world size. Their palette indices are stable across planets.
 * Never substitute neighbouring 0x48C frames, which include scorch marks. */
static inline unsigned char *projectile_pixels(unsigned type)
{
    static unsigned char smoke[90] = {
        0,0,0,42,40,40,42,0,0,0,
        0,0,42,33,32,35,37,42,0,0,
        0,0,41,32,31,33,36,41,0,0,
        0,0,42,38,36,39,41,42,0,0,
        0,0,41,32,30,33,36,41,0,0,
        0,0,41,34,32,35,37,41,0,0,
        0,0,42,35,33,36,38,42,0,0,
        0,0,42,40,39,40,41,42,0,0,
        0,0,0,42,42,42,42,0,0,0
    };
    static unsigned char em[90] = {
        0,0,0,0,50,50,0,0,0,0,
        0,0,0,52,48,48,52,0,0,0,
        0,0,55,40,38,38,40,55,0,0,
        0,55,40,53,48,48,53,40,55,0,
        50,48,47,46,45,45,46,47,48,50,
        0,55,41,54,49,49,54,41,55,0,
        0,0,56,41,40,40,41,56,0,0,
        0,0,0,54,49,49,54,0,0,0,
        0,0,0,0,52,52,0,0,0,0
    };
    static unsigned char shell[90] = {
        0,0,0,0,43,43,0,0,0,0,
        0,0,0,42,34,39,42,0,0,0,
        0,0,42,35,32,38,40,42,0,0,
        0,0,42,78,75,79,82,42,0,0,
        0,0,42,37,34,38,40,42,0,0,
        0,0,42,39,36,39,41,42,0,0,
        0,42,41,40,38,40,41,42,42,0,
        0,42,38,128,123,124,128,40,42,0,
        0,0,0,127,125,125,127,0,0,0
    };
    static unsigned char heavy[90] = {
        0,0,0,42,42,42,42,0,0,0,
        0,0,42,38,36,37,39,42,0,0,
        0,42,38,36,35,36,38,40,42,0,
        0,42,37,36,35,36,38,39,42,0,
        0,72,69,67,65,66,68,70,72,0,
        0,42,38,37,36,37,39,41,42,0,
        0,42,40,39,38,39,40,41,42,0,
        0,0,42,41,40,40,41,42,0,0,
        0,0,0,42,42,42,42,0,0,0
    };
    switch (type) {
    case 2: return smoke;
    case 8: case 28: return em;
    case 13: case 14: return shell;
    case 31: return heavy;
    default: return 0;
    }
}
#endif
