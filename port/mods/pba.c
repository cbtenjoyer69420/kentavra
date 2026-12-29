/* Mission Outfitting reads a kit for each suit slot. A recording stores
 * the resolved profiles so it can play even after a mod changes. */
#include <SDL3/SDL.h>
#include <string.h>
#include <stdio.h>
#include "port.h"
#include "sharp3d.h"
#include "pba.h"

PbaLoadout port_pba_next, port_pba_active;
int port_pba_entity[PBA_MEMBERS];

static char *trim(char *p)
{
    p += strspn(p, " \t\r");
    size_t n = strlen(p);
    while (n && strchr(" \t\r", p[n-1])) p[--n] = 0;
    return p;
}

static int numbers(char *s, uint8_t *dst, int count)
{
    for (int i = 0; i < count; i++) {
        unsigned n = 0;
        if (*s < '0' || *s > '9') return 0;
        do {
            n = n * 10 + (*s++ - '0');
            if (n > 255) return 0;
        } while (*s >= '0' && *s <= '9');
        dst[i] = (uint8_t)n;
        s += strspn(s, " \t");
        if (i + 1 < count) {
            if (*s != ',') return 0;
            s++;
            s += strspn(s, " \t");
        }
    }
    return *s == 0;
}

/* Parse fixed-point ratings without depending on the system locale. */
static int rating(const char *s, int tenths, uint16_t *out)
{
    unsigned n=0;
    if (*s<'0' || *s>'9') return 0;
    while (*s>='0' && *s<='9') {
        n=10*n+(*s++-'0');
        if (n>65535) return 0;
    }
    if (tenths) {
        n*=10;
        if (*s=='.' && s[1]>='0' && s[1]<='9') {
            n+=s[1]-'0';
            s+=2;
        }
    }
    if (*s || !n || n>65535) return 0;
    *out=(uint16_t)n;
    return 1;
}

int port_pba_read(const char *name, PbaSpec *out)
{
    static const char *const keys[] = {"base","weapons","equipment","model","speed","armor","energy","arms","legs",
                                       "speed_kph","armor_points","energy_units","loadout"};
    static const char *const bases[] = {"scout","standard","heavy","pirate"};
    static const uint8_t models[] = {0,1,2,9};
    PbaSpec p = {.speed=100, .armor=100, .energy=100};
    uint8_t model = 0, arms = 2, legs = 2;
    uint8_t *values[] = {&p.base, p.weapon, &p.equipment, &model, &p.speed, &p.armor, &p.energy, &arms, &legs};
    uint16_t *ratings[] = {&p.kph10,&p.armor_points,&p.energy10};
    const int key_count = SDL_arraysize(keys);
    char dir[1200], path[1240];
    size_t len;
    int seen = 0, ok = 0;
    if (!port_mods_dir[0] || !pba_name_valid(name)) return 0;
    SDL_strlcpy(p.name,name,sizeof p.name);
    port_pack_dir("PBA",name,dir,sizeof dir);
    SDL_snprintf(path,sizeof path,"%s/suit.txt",dir);
    char *data = port_mod_load(path,&len);
    if (!data) return 0;
    if (!len || len > 8192 || memchr(data,0,len)) goto done;
    for (char *line = data, *next; line < data + len; line = next) {
        char *end = memchr(line,'\n',(size_t)(data + len - line));
        next = end ? end + 1 : data + len;
        if (end) *end = 0;
        line[strcspn(line,"#")] = 0;
        line = trim(line);
        if (!*line) continue;
        char *v = strchr(line,'=');
        if (!v) goto done;
        *v++ = 0;
        line = trim(line);
        v = trim(v);
        int k = 0;
        while (k < key_count && SDL_strcasecmp(line,keys[k])) k++;
        if (k >= key_count || (seen & (1 << k))) goto done;
        seen |= 1 << k;
        if (!k) {
            while (p.base < 4 && SDL_strcasecmp(v,bases[p.base])) p.base++;
            if (p.base == 4) goto done;
        } else if (k==12) {
            if (SDL_strcasecmp(v,"pilot")) goto done;
        } else if (k>=9) {
            if (!rating(v,k!=10,ratings[k-9])) goto done;
        } else if (!numbers(v,values[k],k == 1 ? 4 : 1)) goto done;
    }
    if (seen & (1 << 12)) {
        if ((seen & 7) != 1) goto done;
        p.equipment = PBA_PILOT_LOADOUT;
    } else if ((seen & 7) != 7 || p.equipment == PBA_PILOT_LOADOUT) goto done;
    if ((seen >> 9) & (seen >> 4) & 7) goto done; /* conflicting units */
    if (!(seen & 8)) model = models[p.base];
    if (model > 10 || (arms != 2 && arms != 4) || (legs != 2 && legs != 4)) goto done;
    p.rig = model | (arms == 4 ? PBA_LOWER_ARMS : 0) | (legs == 4 ? PBA_REAR_LEGS : 0);
    if (pba_valid(&p)) {
        *out = p;
        ok = 1;
    }
done:
    SDL_free(data);
    if (!ok) port_log("PBA: invalid profile %s, skipped\n",path);
    return ok;
}
