/* Multiplayer uses the shell's existing menu canvas, font, art and cursor.
 * The SDL thread owns the socket up to the deployment fade. */
#include "pvp_roles.h"
int pvp_auto_menu;
extern char pvp_name[PVP_NAME_BYTES]; /* main.c, per tnfree.ini profile */
enum { MP_NAME = 18, MP_PILOT = 80 };
enum { MP_SETUP = 1, MP_RULES, MP_WAIT, MP_KIT, MP_EDIT };
enum { MP_BACK = 1, MP_MIDDLE, MP_ACTION, MP_IP, MP_JOIN, MP_PREV, MP_NEXT,
       MP_SOURCE, MP_OUTFIT, MP_CUSTOM, MP_MODE = 10, MP_SIDE = 16, MP_EDIT_HEG, MP_BAN = 20, MP_HEG = 55, MP_FIELD = 60 };
static const char *const mp_modes[] = {"", "Duel", "Free-for-all", "Team deathmatch", "Co-op", "Hegemony vs Centauri"};
static const char *const mp_goal[] = {"", "First knockout wins", "First to five kills",
    "First team to ten kills", "Complete the mission together", "Faction armor    First to ten kills"};
static const char *const mp_gear[31] = {
    [2]="Smoke Grenade", [3]="Grenade Launcher", [4]="Laser", [5]="Multipulsar",
    [6]="Particle Beam", [7]="Railgun", [8]="EM Emitter", [9]="Thermal Disruptor",
    [10]="Missile Launcher", [11]="Ionic Fusion Rifle", [12]="SIR Mark IV",
    [13]="M-B Cannon", [14]="M-B Accelerator",
    [15]="Auto-Doc", [16]="Dynamo", [17]="Jump Jet Booster",
    [18]="Universal Backup", [21]="Personal Shield",
    [PVP_CAR_BIT]="DiegoCar  (F8)", [PVP_HEG_BIT]="Hegemony kits",
    [22]="Scout", [23]="Standard", [24]="Heavy",
    [25]="Hegemony Stinger", [26]="Hegemony Assault", [27]="Hegemony Juggernaut",
    [28]="Clone Warrior Mk I", [29]="Clone Warrior Mk II", [30]="Clone Warrior Mk III"
};
static struct {
    int page, mode, map, pos, terrain, outfit, join, hover, field;
    int host, port, initial, auto_host, auto_join, players, ready, explicit_setup;
    unsigned allowed, fixed, host_hog, faction_kit[2];
    char ip[16], lan[16], draft[PVP_NAME_BYTES];
    SDL_Window *editing;
    const char *notice;
    PvpRoom room;
    PvpState pilot;
} mp = {.port=37881, .mode=PVP_DUEL, .outfit=1, .initial=1, .allowed=PVP_ALL};
static struct { Rect r; int id; } mp_hits[40];
static int mp_nhits;

int pvp_options(int host, const char *ip, const char *number, const char *mode, int mission)
{
    if ((host && ip) || (!host && !ip)) return 0;
    if (number) {
        char *end;
        long value = SDL_strtol(number, &end, 10);
        if (*end || value < 1 || value > 65535) return 0;
        mp.port = (int)value;
    }
    if (ip && *ip) {
        if (!pvp_address(ip)) return 0;
        SDL_strlcpy(mp.ip, ip, sizeof mp.ip);
        mp.auto_join = 1;
    }
    if (mode) {
        if (!SDL_strcasecmp(mode,"ffa")) mp.mode = PVP_FFA;
        else if (!SDL_strcasecmp(mode,"team") || !SDL_strcasecmp(mode,"tdm")) mp.mode = PVP_TEAM;
        else if (!SDL_strcasecmp(mode,"coop")) mp.mode = PVP_COOP;
        else if (!SDL_strcasecmp(mode,"factions")) mp.mode = PVP_FACTIONS;
        else if (SDL_strcasecmp(mode,"duel")) return 0;
    }
    if (mission && !pvp_coop_valid(mission)) return 0;
    if (mission) mp.initial = mission;
    mp.explicit_setup = host || mp.auto_join || mode || mission;
    mp.auto_host = host;
    pvp_auto_menu = 1;
    return 1;
}

static int mp_position(unsigned mission)
{
    for (int i=0; i<nlist; i++)
        if (list[i].m == (int)mission && pvp_coop_valid(list[i].m)) return i;
    return -1;
}

static void mp_finish_name(int save)
{
    if (!mp.editing) return;
    SDL_StopTextInput(mp.editing);
    mp.editing=NULL;
    if (save && SDL_strcmp(mp.draft,pvp_name)) {
        SDL_strlcpy(pvp_name,mp.draft,sizeof pvp_name);
        port_save_settings();
    }
    mp.notice=NULL;
    dirty=1;
}

static void mp_page(int page)
{
    mp_finish_name(0);
    mp.page = page;
    mp.notice = NULL;
    mp.hover = mp_nhits = 0;
    dirty = 1;
}

static void mp_cancel(const char *reason)
{
    pvp_disconnect();
    mp_page(MP_SETUP);
    mp.notice = reason;
}

static void mp_connect(int host)
{
    if (!host && !pvp_address(mp.ip)) {
        mp.join = 1;
        mp.notice = "Enter a valid IPv4 address";
        return;
    }
    if (!pvp_open(host ? NULL : mp.ip, mp.port, SDL_GetTicks())) {
        mp.notice = "Cannot open the UDP port";
        return;
    }
    if (!pvp_set_name(pvp_name)) {
        mp_cancel("Check your pilot name.");
        return;
    }
    mp.host = host;
    SDL_zero(mp.room);
    SDL_zero(mp.pilot);
    mp.ready = mp.players = mp.field = 0;
    if (host) {
        unsigned map = mp.mode == PVP_COOP ? 0 : mp.terrain ? PVP_TERRAIN : mp.map;
        pvp_configure(mp.mode, list[mp.pos].m, mp.mode == PVP_DUEL ? 2 : PVP_MAX);
        if (mp.mode==PVP_FACTIONS) {
            if (!pvp_faction_rules(map,mp.allowed,mp.outfit,mp.host_hog,mp.faction_kit[0],mp.faction_kit[1])) {
                mp_cancel("Open Restrictions and allow a kit for each faction.");
                return;
            }
        } else pvp_rules(map, mp.allowed, mp.outfit, mp.fixed);
        if (!pvp_host_address(mp.lan)) SDL_strlcpy(mp.lan, "LAN", sizeof mp.lan);
    }
    mp_page(MP_WAIT);
    port_log("PvP: %s on UDP %d\n", host ? "Hosting" : "Joining", mp.port);
}

static void mp_open(void)
{
    if (!load_art() || !load_campaign()) return;
    if (mp.initial) {
        if (!mp.explicit_setup && mod_match.mode && mp_position(mod_match.mission)>=0) {
            mp.mode=mod_match.mode;
            mp.terrain=mod_match.map==PVP_TERRAIN;
            mp.map=mp.terrain ? 0 : (int)mod_match.map;
            mp.initial=mod_match.mission;
            mp.host_hog=mod_match.host_hog;
            mp.outfit=mod_match.outfit;
            mp.allowed=mod_match.allowed;
        }
        mp.pos = mp_position(mp.initial);
        if (mp.pos < 0) return;
        mp.initial = 0;
    }
    mp.join = mp.auto_join;
    mp_page(MP_SETUP);
    port_missions_open = 1;
    menu_gone = 0;
    if (mp.auto_host || mp.auto_join) {
        if (mp.auto_host) mp.outfit = 0;  /* Direct host uses standard equipment. */
        mp_connect(mp.auto_host);
        mp.auto_host = mp.auto_join = 0;
    }
}

/* Poll even while the players browse equipment. The host confirms every
 * player's ready loadout before sealing the roster and sending round 1. */
static void mp_update(void)
{
    if ((mp.page != MP_WAIT && mp.page != MP_KIT) || fade == F_CLOSE_OUT) return;
    PvpRoom *room = &mp.room;
    unsigned last_mask = room->mask;
    char last_names[PVP_MAX][PVP_NAME_BYTES];
    memcpy(last_names,room->names,sizeof last_names);
    unsigned last_ready=0;
    for (int i=0;i<PVP_MAX;i++) if (room->players[i].ready) last_ready|=1u<<i;
    int status = pvp_exchange(&mp.pilot,room,SDL_GetTicks());
    if (status < 0) {
        mp_cancel(status == PVP_LEFT_GAME ? "Room closed or full" : "Connection timed out");
        return;
    }
    if (!room->mask) return;
    if (mp.page == MP_WAIT) {
        if (mp_position(room->mission) < 0) {
            mp_cancel("Mission unavailable");
            return;
        }
        mp.pilot.kit = pvp_pilot_kit(room,room->me);
        mp.pilot.ready = !room->outfit;
        mp_page(MP_KIT);
        port_log("PvP: %s, map %u, mission %u, outfit %u, allowed %08x\n",
                 mp_modes[room->mode],room->map,room->mission,room->outfit,room->allowed);
    }
    int n=0, r=0;
    unsigned ready_mask=0;
    for (int i=0; i<PVP_MAX; i++) if (room->mask & (1u<<i)) {
        n++;
        r += room->players[i].ready;
        if (room->players[i].ready) ready_mask|=1u<<i;
    }
    if (last_ready!=ready_mask || last_mask!=room->mask ||
        memcmp(last_names,room->names,sizeof last_names)) dirty=1;
    mp.players = n;
    mp.ready = r;
    if (room->started) {
        if (room->round != 1 || !pvp_valid_kit(room->players[room->me].kit,pvp_pilot_allowed(room,room->me))) {
            mp_cancel("Invalid loadout");
            return;
        }
        begin_close(-1);
    } else if (mp.host && room->mode == PVP_DUEL && n == 2 && r == n)
        pvp_start(1);
}

static void mp_rect(int id, int x, int y, int w, int h)
{
    if (id && mp_nhits < (int)SDL_arraysize(mp_hits)) {
        mp_hits[mp_nhits].r = (Rect){x,y,x+w,y+h};
        mp_hits[mp_nhits++].id = id;
    }
}

static int mp_hit(int x, int y)
{
    for (int i=0; i<mp_nhits; i++) {
        Rect r = mp_hits[i].r;
        if (x>=r.x0 && y>=r.y0 && x<r.x1 && y<r.y1) return mp_hits[i].id;
    }
    return 0;
}

static void mp_cell(int id, int x, int y, int w, int h, const char *s, int active)
{
    mp_rect(id,x,y,w,h);
    box(x,y,x+w-1,y+h-1,active || id==mp.hover ? teal : OLIVE);
    ctext(&fsmall,x,x+w,y+(h-fsmall.h)/2+1,s,WHITE);
}

static void mp_footer(const char *left, const char *middle, const char *right)
{
    const char *labels[] = {left,middle,right};
    for (int i=0; i<3; i++) {
        Rect b = hits[HIT_MENU+i];
        int id = MP_BACK+i;
        if (labels[i]) mp_rect(id,b.x0,b.y0,b.x1-b.x0,b.y1-b.y0);
        fill(b.x0+1,447,b.x1-2,467,mp.hover == id ? teal : BLACK);
        if (labels[i]) ctext(&fsmall,b.x0,b.x1,452,labels[i],WHITE);
    }
}

static int mp_preview(void)
{
    if (mp.page != MP_SETUP) return -1;
    if (mp.mode == PVP_COOP) return list[mp.pos].m;
    return mp.terrain ? 200 + list[mp.pos].m : 100 + mp.map;
}

static void mp_setup_draw(void)
{
    int coop = mp.mode == PVP_COOP, factions = mp.mode == PVP_FACTIONS;
    char buf[96];
    panel(2,40,313,316);
    titlebox(16,46,300,65,"Game Mode");
    for (int i=1; i<=PVP_LAST_MODE; i++) {
        int y = 71 + (i-1)*39;
        int selected = i==mp.mode && !mp.join;
        mp_rect(MP_MODE+i,16,y,285,36);
        box(16,y,300,y+35,selected || mp.hover == MP_MODE+i ? teal : OLIVE);
        SDL_snprintf(buf,sizeof buf,"%d    %s",i,mp_modes[i]);
        text_at(&fsmall,25,y+4,buf,WHITE);
        text_at(&fsmall,49,y+20,mp_goal[i],selected ? WHITE : GREY);
    }
    if (factions && !mp.outfit) {
        mp_cell(MP_OUTFIT,16,271,83,33,"Fixed kits",0);
        mp_cell(MP_CUSTOM,103,271,94,33,"Edit Centauri",0);
        mp_cell(MP_EDIT_HEG,201,271,100,33,"Edit Hegemony",0);
    } else {
        mp_cell(MP_OUTFIT,16,271,mp.outfit ? 285 : 166,33,mp.outfit ? "Equipment    Player choice" : "Fixed kit",0);
        if (!mp.outfit) mp_cell(MP_CUSTOM,186,271,115,33,"Edit kit",0);
    }
    panel(328,40,638,316);
    titlebox(342,46,626,65,coop ? "Campaign Mission" : "Battlefield");
    box(342,83,626,233,BLACK);
    box(342,240,626,264,OLIVE);
    mp_rect(MP_PREV,342,237,142,30);
    mp_rect(MP_NEXT,484,237,143,30);
    blit(mp.hover==MP_PREV && arrow_lh.px ? &arrow_lh : &arrow_l,347,245);
    blit(mp.hover==MP_NEXT && arrow_rh.px ? &arrow_rh : &arrow_r,607,245);
    ctext(&fsmall,363,605,247,coop || mp.terrain ? list[mp.pos].name : pvp_map_name(mp.map),WHITE);
    if (coop) {
        const char *jobs=pvp_specialists(list[mp.pos].m);
        if (list[mp.pos].m==36) jobs="Dentonium module";
        SDL_snprintf(buf,sizeof buf,"Mission %d of %d    %s",mp.pos+1,nlist,jobs);
        titlebox(342,271,626,303,buf);
    } else if (factions) {
        mp_cell(MP_SOURCE,342,271,137,33,mp.terrain ? "Campaign terrain" : "Skirmish maps",0);
        mp_cell(MP_SIDE,483,271,144,33,mp.host_hog ? "Side   Hegemony" : "Side   Centauri",0);
    } else mp_cell(MP_SOURCE,342,271,285,33,mp.terrain ? "Map set    Campaign terrain" : "Map set    Skirmish",0);
    panel(2,322,638,437);
    titlebox(16,329,253,347,"Pilot name    F2");
    titlebox(262,329,626,347,"Join a LAN Game");
    SDL_snprintf(buf,sizeof buf,"%s%s",mp.editing ? mp.draft : pvp_name[0] ? pvp_name : "Auto",
                 mp.editing ? "_" : "");
    mp_cell(MP_NAME,16,355,238,30,buf,mp.editing!=NULL);
    text_at(&fsmall,270,364,"Host IPv4",WHITE);
    SDL_snprintf(buf,sizeof buf,"%s%s",mp.ip,mp.join && !mp.editing ? "_" : "");
    mp_cell(MP_IP,339,355,182,30,buf,mp.join && !mp.editing);
    mp_cell(MP_JOIN,531,355,96,30,"Join",mp.hover == MP_JOIN);
    SDL_snprintf(buf,sizeof buf,"UDP %d     %s",mp.port,
                 mp.join ? "Type the host address and press Enter" :
                 factions ? "S switches your side     Pilots alternate factions" :
                 mp.mode==PVP_DUEL ? "2 pilots     Starts when both are ready" : "2 to 16 pilots     Host starts the match");
    ctext(&fsmall,16,626,402,mp.notice ? mp.notice : mp.editing ?
          "Up to 11 letters, digits, - or _     Enter saves     Esc cancels     Del clears" : buf,WHITE);
    mp_footer("Main Menu","Restrictions","Host");
}

static void mp_ban_row(int bit, int x, int y)
{
    int on = (mp.allowed & (1u<<bit)) != 0, id = MP_BAN+bit;
    mp_rect(id,x,y,285,21);
    box(x,y,x+284,y+20,on ? OLIVE : BLACK);
    if (mp.hover == id) fill(x+1,y+1,x+284,y+20,teal);
    text_at(&fsmall,x+8,y+5,mp_gear[bit],on || mp.hover==id ? WHITE : GREY);
    text_at(&fsmall,x+208,y+5,on ? "Allowed" : "Banned",on ? WHITE : GREY);
}

static void mp_rules_draw(void)
{
    panel(2,40,313,437);
    titlebox(16,46,300,66,"Weapons");
    int team=pvp_team_mode(mp.mode);
    int space=team ? 24 : 25;
    for (int i=2; i<=14; i++) mp_ban_row(i,16,73+(i-2)*space);
    if (team) mp_ban_row(PVP_HEG_BIT,16,73+13*space);
    mp_ban_row(PVP_CAR_BIT,16,73+(13+team)*space);
    panel(328,40,638,437);
    titlebox(342,46,626,66,"Powered Battle Armor");
    for (int i=0; i<PVP_SUIT_COUNT; i++) mp_ban_row(PVP_SUIT_BIT+i,342,73+i*22);
    titlebox(342,274,626,293,"Auxiliary Systems");
    for (int i=PVP_PACK_BIT,y=298; i<PVP_SUIT_BIT; i++) if (PVP_PACKS & (1u<<i)) {
        mp_ban_row(i,342,y);
        y += 22;
    }
    ctext(&fsmall,342,626,412,mp.notice ? mp.notice : mp.mode==PVP_FACTIONS ?
          "Keep a kit for each side." : team ? "Bans cover Hegemony weapons." :
          "Click an item to allow or ban it.",WHITE);
    mp_footer("Cancel","Allow All","Apply");
}

static unsigned mp_saved;
static int mp_index(int field) { return field == 0 ? 5 : field == 5 ? 4 : field-1; }

static unsigned mp_value(int field)
{
    if (field==5 && pvp_dentonium(&mp.room,mp.room.me)) return 11;
    int index=mp_index(field);
    return index<4 ? pvp_kit_weapon(mp.pilot.kit,index) : PVP_SLOT(mp.pilot.kit,index);
}

static int mp_heg_option(void)
{
    return pvp_team_mode(mp.room.mode) && PVP_SUIT(mp.pilot.kit)>=3;
}

static int mp_jobs(void)
{
    return mp.page==MP_KIT && mp.room.mode==PVP_COOP && *pvp_specialists(mp.room.mission);
}

static int mp_editable(int field)
{
    if (!mp.room.outfit || mp.pilot.ready) return 0;
    if (field==5) return !pvp_dentonium(&mp.room,mp.room.me);
    if (field==0) return 1;
    return !(mp.pilot.kit & PVP_HEG_KIT) && mp_value(field);
}

static void mp_cycle(int field, int dir)
{
    if (!mp_editable(field)) return;
    unsigned kit=mp.pilot.kit, allowed=pvp_pilot_allowed(&mp.room,mp.room.me);
    int index=mp_index(field);
    mp.field = field;
    for (int i=1; i<=16; i++) {
        unsigned id = (PVP_SLOT(kit,index)+dir*i)&15;
        unsigned next = pvp_fix_kit((kit & ~(15u<<(4*index))) | (id<<(4*index)),allowed);
        if (next && PVP_SLOT(next,index)==id) {
            mp.pilot.kit = next;
            return;
        }
    }
}

static const char *mp_label(int field)
{
    unsigned id = mp_value(field);
    if (field == 0) return mp_gear[PVP_SUIT_BIT+id];
    if (field == 5) return id==11 ? "Dentonium Module" : mp_gear[PVP_PACK_BIT+id];
    if (mp.pilot.kit & PVP_HEG_KIT)
        return id==29 ? "Heg Grenade Launcher" : pvp_weapon_label(id,"No mount");
    if (!id) return PVP_SUIT(mp.pilot.kit)%3 ? "Paired mount" : "No mount";
    return mp_gear[id];
}

/* Read the game's equipment illustrations independently of the live
 * resource manager. A missing picture leaves the selection text intact. */
static void mp_picture(void)
{
    static Bitmap art;
    static int shown = -1;
    static uint8_t colors[768];
    int id = mp_value(mp.field);
    int res = mp.field==0 ? 0xD8 : mp.field==5 ? 0xD5 : 0xD4;
    if (res==0xD8 && id>=3) { res=0xD6; id--; }
    if (res==0xD4) id=pvp_weapon_art(id);
    if (shown != res*16+id) {
        ResFile f={0};
        SDL_free(art.px);
        SDL_zero(art);
        shown = res*16+id;
        if (res_open(&f,"C:\\TNOVA\\DATA\\RESBASE.RES")) {
            uint32_t n=0, len=0;
            int compound;
            /* The equipment illustrations use the weapon page palette. */
            uint8_t *data=res_read(&f,0xD4,&n,&compound);
            if (data && compound) {
                Bitmap first={0};
                const uint8_t *p = item(data,n,0,&len);
                SDL_memcpy(colors,pal,sizeof colors);
                bm_decode(p,len,&first,data,n,colors);
                SDL_free(first.px);
            }
            if (res != 0xD4) {
                SDL_free(data);
                data=res_read(&f,res,&n,&compound);
            }
            if (data && compound) {
                const uint8_t *p = item(data,n,id,&len);
                bm_decode(p,len,&art,NULL,0,NULL);
            }
            SDL_free(data);
            res_close(&f);
        }
    }
    if (!art.px) return;
    int center=mp_heg_option() || mp_jobs() ? 186 : 200;
    int w=SDL_min(art.w,265), h=SDL_min(art.h,2*(center-74));
    for (int y=0; y<h; y++) for (int x=0; x<w; x++) {
        const uint8_t *c=colors+3*art.px[y*art.w+x];
        rgba[(center-h/2+y)*W+484-w/2+x]=0xff000000u | c[0]<<16 | c[1]<<8 | c[2];
    }
}

/* The roster occupies the existing equipment panel. Keep the original
 * slot numbers across disconnects and show names even in a full room. */
static int mp_roster(const PvpRoom *room,const char *summary)
{
    int columns=mp.players<=2 ? 2 : 4, width=608/columns;
    int rows=(mp.players+columns-1)/columns, cell=0;
    int y0=rows==4 ? 368 : rows==3 ? 374 : 381;
    int height=rows==4 ? 14 : rows==3 ? 15 : rows==2 ? 17 : 23;
    if (rows==4) ctext(&fsmall,16,626,354,summary,WHITE);
    else titlebox(16,355,626,y0-4,summary);
    for (int i=0;i<PVP_MAX;i++) if (room->mask&(1u<<i)) {
        char label[40];
        int x=18+(cell%columns)*width, y=y0+(cell/columns)*height;
        char tag=room->mode==PVP_FACTIONS ? (pvp_is_hog(room,i) ? 'H' : 'C') :
                 room->mode==PVP_TEAM ? (i&1 ? 'G' : 'B') : 'P';
        SDL_snprintf(label,sizeof label,"%c%d%s%s",tag,i+1,room->names[i][0] ? "  " : "",room->names[i]);
        mp_rect(MP_PILOT+i,x,y,width-3,height-1);
        box(x,y,x+width-4,y+height-2,room->players[i].ready ? teal : OLIVE);
        ctext(&fsmall,x,x+width-4,y+(height-fsmall.h)/2,label,WHITE);
        cell++;
    }
    return rows==4 ? 424 : rows==3 ? 421 : 417;
}

static void mp_kit_draw(void)
{
    char buf[96];
    PvpRoom *room=&mp.room;
    const char *labels[] = {"Armor", "Right arm 1", "Right arm 2", "Left arm 1", "Left arm 2", "Auxiliary"};
    int pos = mp_position(room->mission);
    const char *map = pos>=0 && (room->mode==PVP_COOP || room->map==PVP_TERRAIN) ?
                      list[pos].name : pvp_map_name(room->map);
    panel(2,40,313,346);
    const char *pilot=pvp_display_name(room,room->me);
    SDL_snprintf(buf,sizeof buf,"%s     %s",pilot,room->outfit ? "Equipment" : "Fixed kit");
    if (room->mode==PVP_FACTIONS)
        SDL_snprintf(buf,sizeof buf,"%s     %s",pvp_faction_name(room,room->me),
                     mp.page==MP_EDIT ? "Fixed kit" : pilot);
    else if (mp.page==MP_EDIT) SDL_strlcpy(buf,"Equipment for all pilots",sizeof buf);
    else if (room->mode==PVP_COOP) {
        int role=pvp_role(room->mission,room->mask,room->me);
        SDL_snprintf(buf,sizeof buf,"%s    %s    %s",pilot,pvp_role_name(role),
                     role ? "U    Use skill" : "Co-op");
    }
    titlebox(16,46,300,66,buf);
    for (int i=0; i<6; i++) {
        int y=73+44*i, active=mp.field==i, enabled=mp_editable(i);
        int left=MP_FIELD+i*2;
        text_at(&fsmall,18,y,labels[i],active ? WHITE : GREY);
        box(16,y+14,300,y+38,active ? teal : OLIVE);
        if (i==0 || mp_value(i))
            mp_rect(MP_FIELD+12+i,61,y+14,195,25);
        if (enabled) {
            mp_rect(left,16,y+14,45,25);
            mp_rect(left+1,256,y+14,45,25);
            blit(mp.hover==left && arrow_lh.px ? &arrow_lh : &arrow_l,21,y+19);
            blit(mp.hover==left+1 && arrow_rh.px ? &arrow_rh : &arrow_r,281,y+19);
        }
        ctext(&fsmall,35,281,y+21,mp_label(i),active || enabled || i==0 ||
              mp_value(i) ? WHITE : GREY);
    }
    panel(328,40,638,346);
    titlebox(342,46,626,66,mp_label(mp.field));
    box(342,73,626,326,BLACK);
    if (mp_heg_option()) {
        int heg=(mp.pilot.kit & PVP_HEG_KIT)!=0;
        if (!mp_editable(0))
            ctext(&fsmall,342,626,307,heg ? "Hegemony kit" : "Custom weapons",WHITE);
        else if (!pvp_heg_allowed(PVP_SUIT(mp.pilot.kit),room->allowed))
            ctext(&fsmall,342,626,307,(room->allowed & PVP_HEG_ALLOWED) ?
                  "Kit contains a banned weapon" : "Host disabled Hegemony kits",GREY);
        else mp_cell(MP_HEG,342,300,285,27,heg ? "K    Use custom weapons" : "K    Use Hegemony kit",heg);
    } else if (mp_jobs()) {
        int row=0;
        for (int i=0;i<PVP_MAX;i++) {
            int role=pvp_role(room->mission,room->mask,i);
            if (!role) continue;
            SDL_snprintf(buf,sizeof buf,"%s    %s",pvp_display_name(room,i),pvp_role_name(role));
            ctext(&fsmall,342,626,300+row*13,buf,WHITE);
            row++;
        }
    }
    panel(2,352,638,437);
    if (mp.page==MP_EDIT) {
        titlebox(16,360,626,383,"Host Equipment");
        ctext(&fsmall,16,626,398,room->mode==PVP_FACTIONS ?
              "Only pilots on this side will deploy with this kit." : "Every pilot will deploy with this loadout.",WHITE);
        mp_footer("Cancel","Reset Kit","Apply");
        return;
    }
    SDL_snprintf(buf,sizeof buf,"%s     %s     %s  UDP %d",mp_modes[room->mode],map,mp.host ? mp.lan : mp.ip,mp.port);
    int hint_y=mp_roster(room,buf);
    int missing_side=room->mode==PVP_FACTIONS && !pvp_both_sides(room->mask);
    const char *hint = !mp.pilot.ready ? "Choose equipment and press Ready" :
        missing_side ? "Waiting for the other faction" :
        mp.players < 2 ? "Waiting for another pilot" :
        mp.ready < mp.players ? "Waiting for equipment" :
        mp.host ? "All pilots ready" : "Waiting for host";
    SDL_snprintf(buf,sizeof buf,"%d of %d ready      %s%s",mp.ready,mp.players,hint,
                 room->allowed&PVP_CARS ? "      F8   DiegoCar" : "");
    unsigned slot=(unsigned)(mp.hover-MP_PILOT);
    if (slot<PVP_MAX && (room->mask&(1u<<slot))) {
        const char *team=room->mode==PVP_FACTIONS ? pvp_faction_name(room,slot) :
                         room->mode==PVP_TEAM ? (slot&1 ? "Gold" : "Blue") :
                         room->mode==PVP_COOP ? pvp_role_name(pvp_role(room->mission,room->mask,slot)) : "";
        SDL_snprintf(buf,sizeof buf,"%s%s    %s    %s",pvp_display_name(room,slot),
                     slot==room->me ? " (you)" : "",team,room->players[slot].ready ? "Ready" : "Not ready");
    }
    ctext(&fsmall,16,626,hint_y,buf,WHITE);
    const char *action = !mp.pilot.ready ? "Ready" :
        mp.host && !missing_side && room->mode!=PVP_DUEL && mp.players>=2 && mp.ready==mp.players ? "Start Match" : NULL;
    mp_footer("Leave",room->outfit ? (mp.pilot.ready ? "Change Equipment" : "Reset Kit") : NULL,action);
}

static void mp_draw(void)
{
    mp_nhits=0;
    memcpy(cv,back,sizeof cv);
    fill(0,39,W,440,BLACK);
    fill(17,6,625,33,BLACK);
    const char *title = mp.page == MP_RULES ? "Host Restrictions" :
        mp.page == MP_KIT || mp.page == MP_EDIT ? "Mission Outfitting" : "Multiplayer";
    ctext(&fbig,16,625,10,title,0);
    switch (mp.page) {
    case MP_SETUP: mp_setup_draw(); break;
    case MP_RULES: mp_rules_draw(); break;
    case MP_EDIT: case MP_KIT: mp_kit_draw(); break;
    case MP_WAIT:
        panel(112,180,528,290);
        titlebox(124,198,516,230,"Connecting");
        ctext(&fsmall,124,516,251,mp.host ? "Opening room" : mp.ip,WHITE);
        mp_footer("Cancel",NULL,NULL);
        break;
    }
}

static void mp_step(int dir)
{
    if (mp.mode==PVP_COOP || mp.terrain) {
        for (int i=0; i<nlist; i++) {
            mp.pos = (mp.pos+dir+nlist)%nlist;
            if (pvp_coop_valid(list[mp.pos].m)) break;
        }
    } else mp.map = (mp.map+dir+PVP_TERRAIN)%PVP_TERRAIN;
}

static void mp_press(int id)
{
    if (mp.editing && id!=MP_NAME) mp_finish_name(id!=MP_BACK);
    if (!id) return;
    click_sound();
    dirty=1;
    mp.notice=NULL;
    if (mp.page==MP_SETUP) {
        if (id==MP_NAME) {
            if (mp.editing) return;
            SDL_Window *window=SDL_GetKeyboardFocus();
            if (window && SDL_StartTextInput(window)) {
                mp.editing=window;
                SDL_strlcpy(mp.draft,pvp_name,sizeof mp.draft);
            } else mp.notice="Could not start text input.";
            return;
        }
        mp.join = id==MP_IP || id==MP_JOIN;
        if (id==MP_BACK) begin_close(0);
        else if (id==MP_MIDDLE) { mp_saved=mp.allowed; mp_page(MP_RULES); }
        else if (id==MP_ACTION || id==MP_JOIN) mp_connect(id==MP_ACTION);
        else if (id==MP_SOURCE) mp.terrain=!mp.terrain;
        else if (id==MP_SIDE && mp.mode==PVP_FACTIONS) mp.host_hog^=1;
        else if (id==MP_OUTFIT) mp.outfit=!mp.outfit;
        else if ((id==MP_CUSTOM || id==MP_EDIT_HEG) && !mp.outfit) {
            SDL_zero(mp.room);
            SDL_zero(mp.pilot);
            mp.room.mode=mp.mode;
            mp.room.outfit=1;
            mp.room.allowed=mp.allowed;
            mp.room.host_hog=id==MP_EDIT_HEG;
            unsigned kit=mp.mode==PVP_FACTIONS ? mp.faction_kit[mp.room.host_hog] : mp.fixed;
            mp.pilot.kit=kit ? kit : pvp_pilot_kit(&mp.room,0);
            if (!mp.pilot.kit) { mp.notice="Allow armor for this faction in Restrictions."; return; }
            mp.field=0;
            mp_page(MP_EDIT);
        }
        else if (id==MP_PREV || id==MP_NEXT) mp_step(id==MP_PREV ? -1 : 1);
        else if (id>MP_MODE && id<=MP_MODE+PVP_LAST_MODE) {
            mp.mode=id-MP_MODE;
            if (mp.mode!=PVP_TEAM) mp.fixed &= ~PVP_HEG_KIT;
        }
    } else if (mp.page==MP_RULES) {
        if (id==MP_BACK) { mp.allowed=mp_saved; mp_page(MP_SETUP); }
        else if (id==MP_ACTION) {
            if (mp.fixed) mp.fixed=pvp_fix_kit(mp.fixed,mp.allowed);
            for (int i=0;i<2;i++) if (mp.faction_kit[i])
                mp.faction_kit[i]=pvp_fix_kit(mp.faction_kit[i],pvp_side_allowed(mp.allowed,i));
            mp_page(MP_SETUP);
        }
        else if (id==MP_MIDDLE) mp.allowed=PVP_ALL | PVP_CARS;
        else if (id>=MP_BAN && id<=MP_BAN+30) {
            unsigned next=mp.allowed^(1u<<(id-MP_BAN));
            if (mp.mode==PVP_FACTIONS && (mp.allowed & ~next) &&
                (!pvp_side_default(next,0) || !pvp_side_default(next,1)))
                mp.notice="Each side needs a usable kit.";
            else if (pvp_default_kit(next)) mp.allowed=next;
            else mp.notice="That would block every kit.";
        }
    } else if (mp.page==MP_EDIT && (id==MP_BACK || id==MP_ACTION)) {
        if (id==MP_ACTION) {
            if (mp.mode==PVP_FACTIONS) mp.faction_kit[mp.room.host_hog]=mp.pilot.kit;
            else mp.fixed=mp.pilot.kit;
        }
        mp_page(MP_SETUP);
    } else if (id==MP_BACK) mp_cancel(NULL);
    else if (mp.page==MP_KIT || mp.page==MP_EDIT) {
        if (id==MP_ACTION) {
            if (!mp.pilot.ready) mp.pilot.ready=1;
            else if (mp.host && mp.ready==mp.players && mp.players>=2) pvp_start(1);
        } else if (id==MP_MIDDLE && mp.room.outfit) {
            if (mp.pilot.ready) mp.pilot.ready=0;
            else { mp.pilot.kit=pvp_pilot_kit(&mp.room,mp.room.me); mp.field=0; }
        } else if (id==MP_HEG && mp_heg_option() && mp_editable(0) &&
                   pvp_heg_allowed(PVP_SUIT(mp.pilot.kit),mp.room.allowed)) {
            mp.pilot.kit ^= PVP_HEG_KIT;
            if (!mp_value(mp.field)) mp.field=0;
        } else if (id>=MP_FIELD+12 && id<MP_FIELD+18)
            mp.field=id-MP_FIELD-12;
        else if (id>=MP_FIELD && id<MP_FIELD+12)
            mp_cycle((id-MP_FIELD)/2, (id-MP_FIELD)%2 ? 1 : -1);
    }
}

static void mp_key(int key)
{
    dirty=1;
    if (mp.editing) {
        size_t n=SDL_strlen(mp.draft);
        mp.notice=NULL;
        if (key==SDL_SCANCODE_ESCAPE) mp_finish_name(0);
        else if (key==SDL_SCANCODE_RETURN || key==SDL_SCANCODE_KP_ENTER) mp_finish_name(1);
        else if (key==SDL_SCANCODE_TAB) mp_press(MP_IP);
        else if (key==SDL_SCANCODE_BACKSPACE && n) mp.draft[n-1]=0;
        else if (key==SDL_SCANCODE_DELETE) mp.draft[0]=0;
        return;
    }
    if (key==SDL_SCANCODE_ESCAPE) mp_press(MP_BACK);
    else if (key==SDL_SCANCODE_RETURN || key==SDL_SCANCODE_KP_ENTER)
        mp_press(mp.page==MP_SETUP && mp.join ? MP_JOIN : MP_ACTION);
    else if (mp.page==MP_SETUP) {
        if (key==SDL_SCANCODE_F2 || key==SDL_SCANCODE_TAB) mp_press(MP_NAME);
        else if (key==SDL_SCANCODE_J) mp_press(MP_IP);
        else if (key==SDL_SCANCODE_H) mp.join=0;
        else if (mp.join) {
            size_t n=SDL_strlen(mp.ip);
            mp.notice=NULL;
            if (key==SDL_SCANCODE_BACKSPACE && n) mp.ip[n-1]=0;
            else if (key==SDL_SCANCODE_DELETE) mp.ip[0]=0;
            else if (n+1<sizeof mp.ip) {
                if (key>=SDL_SCANCODE_1 && key<=SDL_SCANCODE_0)
                    mp.ip[n]='0'+(key-SDL_SCANCODE_1+1)%10;
                if (key>=SDL_SCANCODE_KP_1 && key<=SDL_SCANCODE_KP_0)
                    mp.ip[n]='0'+(key-SDL_SCANCODE_KP_1+1)%10;
                if (key==SDL_SCANCODE_PERIOD || key==SDL_SCANCODE_KP_PERIOD) mp.ip[n]='.';
                mp.ip[n+1]=0;
            }
        } else if (key>=SDL_SCANCODE_1 && key<=SDL_SCANCODE_5) mp_press(MP_MODE+1+key-SDL_SCANCODE_1);
        else if (key==SDL_SCANCODE_UP || key==SDL_SCANCODE_DOWN)
            mp_press(MP_MODE+1+(mp.mode+(key==SDL_SCANCODE_UP ? PVP_LAST_MODE-2 : 0))%PVP_LAST_MODE);
        else if (key==SDL_SCANCODE_LEFT || key==SDL_SCANCODE_RIGHT) mp_step(key==SDL_SCANCODE_LEFT ? -1 : 1);
        else if (key==SDL_SCANCODE_M && mp.mode!=PVP_COOP) mp_press(MP_SOURCE);
        else if (key==SDL_SCANCODE_R) mp_press(MP_MIDDLE);
        else if (key==SDL_SCANCODE_S && mp.mode==PVP_FACTIONS) mp_press(MP_SIDE);
        else if (key==SDL_SCANCODE_G && mp.mode==PVP_FACTIONS && !mp.outfit) mp_press(MP_EDIT_HEG);
        else if (key==SDL_SCANCODE_E) mp_press(mp.outfit ? MP_OUTFIT : MP_CUSTOM);
    } else if (mp.page==MP_KIT || mp.page==MP_EDIT) {
        if (key==SDL_SCANCODE_UP || key==SDL_SCANCODE_DOWN) {
            int dir=key==SDL_SCANCODE_UP ? -1 : 1;
            do { mp.field=(mp.field+dir+6)%6; }
            while (mp.field!=0 && !mp_value(mp.field));
        } else if (key==SDL_SCANCODE_LEFT || key==SDL_SCANCODE_RIGHT)
            mp_cycle(mp.field,key==SDL_SCANCODE_LEFT ? -1 : 1);
        else if (key==SDL_SCANCODE_K) mp_press(MP_HEG);
        else if (key==SDL_SCANCODE_SPACE) mp_press(MP_MIDDLE);
    }
}

static int mp_event(const SDL_Event *e)
{
    int x,y;
    if (mp.editing && e->type==SDL_EVENT_TEXT_INPUT) {
        size_t n=SDL_strlen(mp.draft);
        mp.notice=NULL;
        for (const char *c=e->text.text; *c; ++c) {
            if (!pvp_name_char(*c)) mp.notice="Use A-Z, a-z, digits, - or _";
            else if (n+1>=sizeof mp.draft) mp.notice="Pilot names hold up to 11 characters.";
            else { mp.draft[n++]=*c; mp.draft[n]=0; }
        }
        dirty=1;
        return 1;
    }
    if (e->type==SDL_EVENT_KEY_DOWN && !e->key.repeat) mp_key(e->key.scancode);
    else if (e->type==SDL_EVENT_MOUSE_MOTION && to_px(e->motion.x,e->motion.y,&x,&y)) {
        int h=mp_hit(x,y);
        if (h!=mp.hover) { mp.hover=h; dirty=1; }
    } else if (e->type==SDL_EVENT_MOUSE_BUTTON_DOWN && to_px(e->button.x,e->button.y,&x,&y)) {
        if (e->button.button==SDL_BUTTON_LEFT) mp_press(mp_hit(x,y));
        if (e->button.button==SDL_BUTTON_RIGHT) mp_press(MP_BACK);
    }
    return e->type==SDL_EVENT_KEY_DOWN || e->type==SDL_EVENT_KEY_UP ||
           e->type==SDL_EVENT_MOUSE_MOTION || e->type==SDL_EVENT_MOUSE_BUTTON_DOWN ||
           e->type==SDL_EVENT_MOUSE_BUTTON_UP || e->type==SDL_EVENT_MOUSE_WHEEL;
}
