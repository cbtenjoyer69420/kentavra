/* Read the bounded studio profiles once, before game resources are opened. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "additions.h"
#include "pba.h"
#include "weapon_mount.h"
#include "platform.h"
#include "port.h"
#include "sharp3d.h"
#include "pvp_coop.h"
#include "pvp_kit.h"

MenuButton mod_buttons[MENU_BUTTON_COUNT] = {
    {4,454,"Freefall Options"}, {172,440,"Mission Selector"}, {324,440,"Replays"},
    {492,4,"Mods"}, {4,4,"Multiplayer"}
};
ExtraPilot extra_pilots[ADD_LIMIT];
ModRound mod_rounds[ROUND_LIMIT];
ExtraWeapon extra_weapons[ADD_LIMIT];
int extra_pilot_count, extra_weapon_count, mod_voice_bank;
ExtraPilot *chosen_pilot[4];
ExtraWeapon *chosen_weapon[4][4];

void mod_additions_reset(void)
{
    arsenal_reset();
    memset(chosen_pilot,0,sizeof chosen_pilot);
    memset(chosen_weapon,0,sizeof chosen_weapon);
}

static unsigned word(const unsigned char *p) { return p[0] | p[1] << 8; }

static int text_ok(const unsigned char *p, int n)
{
    for (int i = 0; i < n; i++) {
        if (!p[i]) return 1;
        if (p[i] < 32 || p[i] == '%') return 0;
    }
    return 0;
}

static int pilot(unsigned char *data, size_t n)
{
    if (n < 462 || memcmp(data,"KPL1",4)) return 0;
    ExtraPilot p = {0};
    memcpy(p.values,data+4,10);
    if (p.values[3] > 5 || p.values[5] > 10) return 0;
    for (int i = 0; i < 7; i++) {
        unsigned char *s = data+14+i*64;
        if (!text_ok(s,64)) return 0;
        memcpy(p.names[i],s,64);
    }
    if (!p.names[0][0] || !p.names[3][0]) return 0;
    size_t at = 462;
    for (int i = 0; i < 6; i++) {
        if (at+28 > n) return 0;
        unsigned char *f = data+at;
        unsigned w = word(f+8), h = word(f+10);
        if (f[4] != 2 || !w || !h || w > 512 || h > 512 || word(f+12) != w) return 0;
        p.frame[i] = f;
        at += 28 + w*h;
    }
    if (at > n) return 0;
    extra_pilots[extra_pilot_count++] = p;
    return 1; /* frame pointers retain the backing storage for this process */
}

static int values(const unsigned char *d, size_t n, const char *tag, unsigned *v, int count)
{
    if (n < 36 + 2u*count || memcmp(d,tag,4) || !d[4] || !text_ok(d+4,32)) return 0;
    for (int i=0; i<count; i++) v[i] = word(d+36+2*i);
    return 1;
}

static int projectile(const unsigned char *d, size_t n, int slot)
{
    unsigned v[12];
    int enhanced = n >= 84 && !memcmp(d,"KPR2",4);
    if ((!enhanced && n != 60) || !values(d,n,enhanced ? "KPR2" : "KPR1",v,12) || v[0]>3 || v[1]>2 || !v[2] || v[2]>32767 ||
        v[3]<10 || v[3]>2000 || v[4]>1000 || v[5]>250 || v[6]>30000 || !v[7] || v[7]>255 ||
        !v[8] || v[8]>8 || v[9]>1 || v[10]>2 || v[11]>100) return 0;
    ModRound r = {{0},v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],NULL};
    if (enhanced) {
        static RoundStyle styles[ROUND_LIMIT];
        RoundStyle *s = &styles[slot];
        unsigned *fields[] = {&s->radius_mm,&s->fuse,&s->turn,&s->boost,&s->trail,&s->size,
                              &s->duration,&s->interval,&s->attenuate,&s->sound,&s->flight,&s->impact};
        static const unsigned lo[] = {50,0,0,0,0,1,40,20,0,0,0,0};
        static const unsigned hi[] = {500,30000,720,2000,250,64,2000,2000,1,17,8,8};
        for (int i=0; i<12; i++) {
            unsigned value = word(d+60+2*i);
            if (value<lo[i] || value>hi[i]) return 0;
            *fields[i]=value;
        }
        if (n!=84+(s->flight+s->impact)*ROUND_PIXELS) return 0;
        memcpy(s->art,d+84,n-84);
        r.style=s;
        port_log("Projectile %02d: %u flight / %u impact frames, %u mm radius, %u ms fuse\n",
                 slot+1,s->flight,s->impact,s->radius_mm,s->fuse);
    }
    memcpy(r.name,d+4,32);
    mod_rounds[slot] = r;
    return 1;
}

static int launcher(const unsigned char *d, size_t n)
{
    unsigned v[14];
    if (!values(d,n,"KWP2",v,14) || !v[0] || v[0]>ROUND_LIMIT || !mod_rounds[v[0]-1].name[0] ||
        !v[1] || v[1]>32 || v[2]>900 || !v[3] || v[3]>3000 || v[4]<20 || v[4]>60000 ||
        v[5]>1000 || v[6]>100 || v[7]>17 || v[8]>1 || v[9]>99 || v[10]>99 ||
        v[11]<5 || v[11]>100 || v[12]>100 || v[13]>100 || n < 64 + v[8]*ART_W*ART_H) return 0;
    ExtraWeapon *w = &extra_weapons[extra_weapon_count];
    w->pose=w->mount=NULL;
    size_t end=64+v[8]*ART_W*ART_H;
    if (n>end) {
        const unsigned char *m=d+end;
        if (n<end+16 || memcmp(m,"KWA1",4)) return 0;
        w->pull=word(m+4); w->lift=word(m+6); w->attack=word(m+8);
        w->recovery=word(m+10); w->bob=word(m+12); w->cycle=word(m+14);
        if (w->pull>100 || w->lift>100 || !w->attack || w->attack>2000 ||
            !w->recovery || w->recovery>5000 || w->bob>50 || w->cycle<100 || w->cycle>10000) return 0;
        end+=16;
        if (n-end>=4 && !memcmp(d+end,"KWM1",4)) {
            static WeaponMount mounts[ADD_LIMIT];
            WeaponMount *mount=&mounts[extra_weapon_count];
            int used=weapon_mount_read(mount,d+end,n-end);
            if (!used) return 0;
            end+=used;
            w->mount=mount;
        }
        if (n>end) {
            static PbaRig poses[ADD_LIMIT];
            PbaRig *r=&poses[extra_weapon_count];
            if (n-end>30000 || !port_pba_decode(r,d+end,n-end)) return 0;
            w->pose=r;
        }
    }
    if (w->mount) {
        WeaponMount *mount=w->mount;
        PbaRig *rig=w->pose;
        if (mount->joint>=16 && (!rig || mount->joint>16+rig->nodes)) return 0;
        if (mount->parent>=16 && (!rig || mount->parent>16+rig->nodes)) return 0;
    }
    extra_weapon_count++;
    memcpy(w->name,d+4,32);
    w->type = 4; /* one-slot DOS equipment token only */
    w->round=mod_rounds+v[0]-1;
    w->count=v[1]; w->spread=v[2]; w->meters=v[3]; w->delay=v[4];
    w->cost=v[5]; w->recoil=v[6]; w->sound=v[7]; w->held=v[8];
    w->left=v[9]; w->top=v[10]; w->width=v[11]; w->mx=v[12]; w->my=v[13];
    if (w->held) memcpy(w->art,d+64,sizeof w->art);
    return 1;
}

static int weapon(const unsigned char *d, size_t n)
{
    if (n >= 64) return launcher(d,n);
    if (n != 45 || memcmp(d,"KWP1",4) || !d[4] || !text_ok(d+4,32)) return 0;
    ExtraWeapon w = {0};
    memcpy(w.name,d+4,32);
    w.type = d[36];
    w.damage = word(d+37);
    w.range = word(d+39);
    w.delay = word(d+41);
    w.recoil = d[43];
    w.impact = d[44];
    if (!w.type || w.type > 17 || !w.range || w.range > 32767 || !w.delay) return 0;
    extra_weapons[extra_weapon_count++] = w;
    return 1;
}

static int menu(const unsigned char *d, size_t n)
{
    int count = n==112 && !memcmp(d,"KMN1",4) ? 3 :
                n==148 && !memcmp(d,"KMN2",4) ? 4 :
                n==184 && !memcmp(d,"KMN3",4) ? 5 : 0;
    if (!count) return 0;
    MenuButton b[MENU_BUTTON_COUNT];
    for (int i = 0; i < count; i++) {
        const unsigned char *p = d+4+36*i;
        b[i].x = word(p);
        b[i].y = word(p+2);
        if (b[i].x > 496 || b[i].y > 456 || !p[4] || !text_ok(p+4,32)) return 0;
        if (b[i].x+144 > 492 && b[i].y+24 > 454) return 0;
        if (b[i].y < 438 && b[i].y+24 > 358 &&
            ((b[i].x < 292 && b[i].x+144 > 80) || (b[i].x < 560 && b[i].x+144 > 348))) return 0;
        for (int j = 0; j < i; j++)
            if (abs(b[i].x-b[j].x)<144 && abs(b[i].y-b[j].y)<24) return 0;
        memcpy(b[i].label,p+4,32);
    }
    /* KMN1 and KMN2 store three and four entries respectively. Fit each
     * extra button below any custom buttons occupying its corner. */
    if (count == 3) b[3] = (MenuButton){492,4,"Mods"};
    if (count < 5) b[4] = (MenuButton){4,4,"Multiplayer"};
    for (int i = count; i < MENU_BUTTON_COUNT; i++) {
        for (int j = 0; j < i; j++) {
            if (abs(b[i].x-b[j].x) < 144 && abs(b[i].y-b[j].y) < 24) {
                b[i].y += 24;
                j = -1;
            }
        }
    }
    memcpy(mod_buttons,b,sizeof b);
    return 1;
}

/* KWD1 binds each socket of the resource mod's own suit to a numbered
 * launcher. Resolve file numbers before any missing slots get compacted. */
static ExtraWeapon *defaults[4];

ExtraWeapon *mod_suit_weapon(const char *name, int slot, int type)
{
    if ((unsigned)slot >= 4 || !defaults[slot] || defaults[slot]->type != type || !name[0]) return NULL;
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/%s/Resources", port_mods_dir, name);
    return SDL_strcasecmp(dir, port_resource_dir) ? NULL : defaults[slot];
}

static int load_defaults(const unsigned char *data, size_t size, ExtraWeapon **files)
{
    if (!data || size != 16 || memcmp(data, "KWD1", 4)) return 0;
    for (int i = 0; i < 4; i++) {
        unsigned id = data[4+i], delay = word(data+8+2*i);
        if (id > ADD_LIMIT || (!id && delay)) return 0;
        if (!id) continue;
        ExtraWeapon *w = files[id];
        if (!w || !w->round || (delay && (delay < 20 || delay > w->delay))) return 0;
        for (int j = 0; j < i; j++)
            if (data[4+j] == id && word(data+8+2*j) != delay) return 0;
    }
    for (int i = 0; i < 4; i++) {
        defaults[i] = files[data[4+i]];
        if (defaults[i]) defaults[i]->min_delay = word(data+8+2*i);
    }
    return 1;
}

/* KMP1 holds host menu defaults only. All peer-visible choices still
 * travel through the normal room validation and kit restrictions. */
ModMatch mod_match;
static int match_defaults(const unsigned char *data, size_t size)
{
    if (!data || size!=12 || memcmp(data,"KMP1",4)) return 0;
    unsigned mode=data[4], allowed=word(data+8) | (word(data+10)<<16);
    if (mode<PVP_DUEL || mode>PVP_LAST_MODE || data[5]>PVP_MAP_MAX ||
        !pvp_coop_valid(data[6]) || data[7]>3 ||
        (allowed&~(PVP_ALL|PVP_CARS)) || !pvp_default_kit(allowed)) return 0;
    if (mode==PVP_FACTIONS && (!pvp_side_default(allowed,0) || !pvp_side_default(allowed,1))) return 0;
    mod_match=(ModMatch){mode,data[5],data[6],data[7]&1u,data[7]>>1,allowed};
    return 1;
}

int mod_additions_load(void)
{
    ExtraWeapon *files[ADD_LIMIT+1] = {0};
    if (!port_resource_dir[0]) return 1;
    char path[1400];
    int errors = 0, custom_menu = 0;
    snprintf(path,sizeof path,"%s/Multiplayer.kmp",port_resource_dir);
    if (port_mod_type(path)==1) {
        size_t size=0;
        unsigned char *data=port_mod_load(path,&size);
        if (!match_defaults(data,size)) {
            port_log("Invalid multiplayer defaults: %s\n",path);
            errors++;
        }
        SDL_free(data);
    }
    int rounds = 0;
    for (int i=0; i<ROUND_LIMIT; i++) {
        snprintf(path,sizeof path,"%s/Projectiles/%02d.kpr",port_resource_dir,i+1);
        if (port_mod_type(path) != 1) continue;
        size_t size=0;
        unsigned char *data = port_mod_load(path,&size);
        if (!data || !projectile(data,size,i)) {
            port_log("Invalid projectile: %s\n",path);
            errors++;
        } else rounds++;
        SDL_free(data);
    }
    port_log("Mod projectiles: %d\n",rounds);
    for (int i = 0; i <= 2*ADD_LIMIT; i++) {
        size_t size = 0;
        if (!i) snprintf(path,sizeof path,"%s/Menu.kmn",port_resource_dir);
        else snprintf(path,sizeof path,"%s/%s/%02d.%s",port_resource_dir,
            i <= ADD_LIMIT ? "Pilots" : "Weapons",1+(i-1)%ADD_LIMIT,i <= ADD_LIMIT ? "kpl" : "kwp");
        if (port_mod_type(path) != 1) continue;
        unsigned char *data = port_mod_load(path,&size);
        int valid = data && (!i ? menu(data,size) : i <= ADD_LIMIT ? pilot(data,size) : weapon(data,size));
        if (!valid) {
            port_log("Invalid mod profile: %s\n",path);
            errors++;
        }
        if (!i) custom_menu = valid;
        else if (valid && i <= ADD_LIMIT) extra_pilots[extra_pilot_count-1].number = i;
        else if (valid) files[i-ADD_LIMIT] = &extra_weapons[extra_weapon_count-1];
        if (!valid || !i || i > ADD_LIMIT) SDL_free(data);
    }
    snprintf(path, sizeof path, "%s/Weapons/defaults.kwd", port_resource_dir);
    if (port_mod_type(path) == 1) {
        size_t size;
        unsigned char *bytes = port_mod_load(path, &size);
        if (!load_defaults(bytes, size, files)) {
            port_log("Invalid suit weapon defaults: %s\n", path);
            errors++;
        }
        SDL_free(bytes);
    }
    port_log("Mod profiles: %d pilots, %d weapons, %d menu layouts\n",extra_pilot_count,extra_weapon_count,custom_menu);
    return !errors;
}

void *mod_reference(unsigned ref, void *original)
{
    static const int offsets[7] = {98,33,131,0,65,165,198};
    int id = ref >> 16, idx = ref & 65535;
    if (!extra_pilot_count || (id != 364 && id != 211 && id != 215 && id != 538 &&
        (id < 541 || id > 571))) return original;
    for (int i = 1; i < 4; i++) {
        ExtraPilot *p = chosen_pilot[i];
        if (!p || !p->voice) continue;
        if (id == 364) {
            for (int j = 0; j < 7; j++)
                if (idx == offsets[j]+p->voice && p->names[j][0]) return p->names[j];
        } else if ((id < 540 && idx == p->voice) || (id == 540+p->voice && !idx)) {
            unsigned char *f = original;
            for (int j = 0; j < 6; j++) {
                int key = j == 0 ? 211 : j == 5 ? 215 : j <= 2 ? 540+p->voice : 538;
                if (id == key && !memcmp(f+8,p->frame[j]+8,4)) return p->frame[j];
            }
        }
    }
    return original;
}
