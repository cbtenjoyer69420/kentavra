/* Swap the private network context to exercise 16 independent UDP sockets
 * in one process. No GPU, mission data, or public listener required. */
#undef NDEBUG
#include <assert.h>
#include "../port/core/pvp_net.c"
#include "pvp_maps.h"
#include "pvp_roles.h"

static PvpNetwork parked[PVP_MAX+1];
static PvpState local[PVP_MAX+1];
static PvpRoom room[PVP_MAX+1];
static int active,port,count;
static uint64_t now;

static void use(int id)
{
    if (id==active) return;
    parked[active]=net;
    net=parked[id];
    active=id;
}

static int step(int id)
{
    use(id);
    return pvp_exchange(local+id,room+id,now);
}

static void frames(int n)
{
    for (int j=0;j<n;j++) {
        SDL_Delay(1);
        now+=20;
        for (int i=0;i<count;i++) {
            use(i);
            if (net.active) assert(step(i)>=0);
        }
    }
}

static PvpShot pulse(unsigned owner)
{
    return (PvpShot){1,512*65536-1,-150*65536,-2048*65536,2048*65536,-3,
                     3,PVP_MAX,local[owner].epoch,owner};
}

static void bounds(void)
{
    assert(pvp_valid_name("") && pvp_valid_name("Ace-9_alpha"));
    assert(!pvp_valid_name(NULL) && !pvp_valid_name("123456789012"));
    assert(!pvp_valid_name("two words") && !pvp_valid_name("bad\nname") && !pvp_valid_name("%d"));
    assert(!strcmp(pvp_display_name(room,PVP_MAX-1),"P16"));
    assert(!strcmp(pvp_display_name(room,PVP_MAX),"?"));
    assert(name_words(ROOM,2)==ROSTER_WORDS && !name_words(ROOM,3));
    assert(name_words(UPDATE,BATCH)==NAME_WORDS);
    /* The last selector means campaign terrain, never a scenario index. */
    assert(SDL_arraysize(pvp_maps)==PVP_TERRAIN);
    for (int i=0;i<PVP_TERRAIN;i++) {
        int x,y;
        pvp_map_center(i,&x,&y);
        assert(x>=5 && x<507 && y>=16 && y<496);
        assert(pvp_map_name(i)[0] && pvp_map_file(i)[0]);
    }
    for (int i=1;i<=47;i++) {
        int x,y;
        if ((i>39 && i<46) || i==18 || i==28) continue;
        pvp_campaign_center(i,&x,&y);
        assert(x>=5 && x<507 && y>=16 && y<496);
        assert(x!=256 || y!=256); /* absent records fall back to the Arena */
    }
    assert(pvp_address("127.0.0.1") && !pvp_address("0.0.0.0") && !pvp_address("host"));
    assert(!pvp_open(NULL,65536,0) && !pvp_open("256.1.1.1",27888,0));
    PvpState s={123,3072*65536-1,-800*65536,-256*65536,10,256*65536,
                65535,100,0,1,3,0x64646464,PVP_MAX,1000000,0xffffffff,0};
    assert(valid_state(&s));
    for (int shift=0;shift<32;shift+=8) {
        PvpState bad=s;
        bad.armor=101u<<shift;
        assert(!valid_state(&bad));
    }
    s.killer++;
    assert(!valid_state(&s));
    s.killer=0;
    s.vx--;
    assert(!valid_state(&s));
    s.vx=0;
    s.z=INT32_MIN;
    assert(!valid_state(&s));
    PvpShot p=pulse(PVP_MAX-1);
    assert(valid_shot(&p));
    p.locked++;
    assert(!valid_shot(&p));
    p.locked=0;
    p.tx--;
    assert(!valid_shot(&p));
    p.tx=0;
    p.owner++;
    assert(!valid_shot(&p));
}

static void start_host(int capacity)
{
    use(0);
    for (port=49610;port<49710 && !pvp_open(NULL,port,now);port++) {}
    assert(port<49710);
    pvp_configure(4,35,capacity);
    count=1;
    assert(step(0)==PVP_WAITING && room[0].mask==1);
    char ip[16];
    if (pvp_host_address(ip)) assert(pvp_address(ip));
    else assert(!ip[0]);
}

static void join_named(int id,const char *name)
{
    use(id);
    assert(pvp_open("127.0.0.1",port,now));
    SDL_zero(room[id]); /* the previous room may have had the same mask */
    assert(!pvp_set_name("bad=name") && pvp_set_name(name));
    assert(!pvp_host_address((char[16]){0}));
    count=id+1;
    unsigned mask=(1u<<count)-1;
    for (int i=0;i<100 && room[id].mask!=mask;i++) frames(1);
    assert(room[id].mask==mask && room[id].me==(unsigned)id);
    assert(!strcmp(room[id].names[id],name));
    assert(!pvp_set_name("Changed"));
}

static void join(int id)
{
    join_named(id,"");
}

static void refused(int id)
{
    int old_count=count;
    count=SDL_min(count,id);
    use(id);
    assert(pvp_open("127.0.0.1",port,now));
    int status=PVP_WAITING;
    for (int i=0;i<50 && status==PVP_WAITING;i++) {
        status=step(id);
        frames(1);
    }
    assert(status==PVP_LEFT_GAME);
    use(id);
    pvp_disconnect();
    count=old_count;
}

static void close_host(void)
{
    use(0);
    pvp_disconnect();
    for (int id=1;id<count;id++) {
        use(id);
        if (!net.active) continue;
        int status=PVP_CONNECTED;
        for (int i=0;i<100 && status==PVP_CONNECTED;i++) {
            SDL_Delay(1);
            status=step(id);
        }
        assert(status==PVP_LEFT_GAME);
        pvp_disconnect();
    }
    SDL_zeroa(room);
}

static void inject(const uint32_t *w,int n)
{
    Peer *p=net.link;
    assert(sendto(net.fd,(const char *)w,n,0,(struct sockaddr *)&p->addr,sizeof p->addr)==n);
}

/* Bypass the sender's checks. A rejected guest update must not change
 * the host's last accepted equipment or ready flag. */
static void reject_kit(unsigned kit)
{
    use(0);
    PvpState saved=net.room.players[1],bad=saved;
    uint32_t w[UPDATE_WORDS]={0};
    w[ROUND]=net.room.round;
    bad.kit=kit;
    bad.ready=1;
    memcpy(w+BODY,&bad,sizeof bad);
    assert(!snapshot(net.link+1,w));
    assert(!memcmp(&net.room.players[1],&saved,sizeof saved));
}

static void equipment(void)
{
    unsigned stock=pvp_default_kit(PVP_ALL);
    unsigned allowed=PVP_ALL&~(1u<<4); /* no laser */
    unsigned host=pvp_default_kit(allowed);
    unsigned guest=pvp_default_kit((allowed&~PVP_SUITS)|(1u<<PVP_SUIT_BIT)); /* Scout */
    assert(stock && !pvp_valid_kit(stock,allowed));
    assert(host && guest && host!=guest && pvp_valid_kit(guest,allowed));
    assert(!pvp_valid_kit(guest,allowed&~(1u<<PVP_SUIT_BIT)));
    assert(!pvp_valid_kit(host,allowed&~(1u<<(PVP_PACK_BIT+PVP_ASF(host)))));
    assert(!valid_rules(PVP_DUEL,0,0,1,0) && !valid_rules(PVP_DUEL,0,PVP_ALL,2,0));
    assert(!valid_rules(PVP_DUEL,0,PVP_ALL|0x80000000u,1,0));
    assert(!valid_rules(PVP_DUEL,PVP_MAP_MAX+1,allowed,1,0));
    assert(!valid_rules(PVP_DUEL,0,allowed,1,host) && !valid_rules(PVP_DUEL,0,allowed,0,0));
    assert(!valid_rules(PVP_DUEL,0,allowed,0,stock) && valid_rules(PVP_DUEL,0,allowed,0,guest));
    start_host(2);
    pvp_configure(PVP_DUEL,1,2);
    pvp_rules(PVP_MAP_MAX,allowed,1,host);
    local[0]=(PvpState){.kit=host,.ready=1};
    assert(step(0)==PVP_WAITING);
    pvp_start(1);
    assert(!net.room.started); /* host alone */
    join(1);
    assert(room[1].map==PVP_MAP_MAX && room[1].allowed==allowed && room[1].outfit==1);
    assert(room[1].fixed==0);
    assert(room[1].players[0].kit==host && !room[1].players[1].ready);
    reject_kit(0);
    reject_kit(stock);
    reject_kit(0xffffffffu);
    pvp_rules(0,PVP_ALL,0,0);
    assert(net.room.allowed==allowed && net.room.outfit);
    pvp_start(1);
    assert(!net.room.started); /* guest still choosing */
    local[1]=(PvpState){.kit=guest,.ready=1};
    frames(4);
    use(0);
    assert(net.room.players[1].ready && net.room.players[1].kit==guest);
    pvp_start(1);
    frames(4);
    assert(room[1].round==1 && room[1].players[1].kit==guest);
    PvpShot empty=pulse(1);
    assert(!PVP_SLOT(guest,empty.slot) && !pvp_send_shot(&empty));
    PvpRoom bad=room[1];
    bad.players[0].kit=guest;
    assert(!valid_room(&bad,net.link));
    bad=room[1];
    bad.allowed=PVP_ALL;
    assert(!valid_room(&bad,net.link));
    reject_kit(host); /* valid choice, but locked after deployment */
    assert(!current(&empty));
    local[0].kit=guest;
    local[1].ready=0;
    frames(4);
    use(0);
    assert(net.room.players[0].kit==host && !net.room.players[1].ready);
    pvp_start(2);
    assert(net.room.round==1);
    local[0].kit=host;
    local[1].ready=1;
    frames(4);
    use(0);
    pvp_start(2);
    frames(4);
    assert(room[1].round==2 && room[1].players[0].kit==host && room[1].players[1].kit==guest);
    reject_kit(host);
    close_host();

    /* Fixed equipment applies to both sides, including weapons bans. */
    start_host(2);
    pvp_rules(0,allowed,0,0);
    frames(2);
    join(1);
    frames(4);
    reject_kit(guest);
    reject_kit(stock);
    pvp_start(1);
    assert(!net.room.started);
    local[1].kit=host;
    frames(4);
    use(0);
    pvp_start(1);
    frames(4);
    assert(room[1].started && room[1].fixed==host && room[1].players[1].kit==host);
    close_host();

    /* The host can lock both pilots into a custom Scout instead. */
    start_host(2);
    pvp_rules(0,allowed,0,guest);
    pvp_rules(0,allowed,0,stock); /* invalid replacement includes banned laser */
    assert(net.room.fixed==guest);
    local[0].kit=guest;
    frames(2);
    join(1);
    frames(4);
    assert(room[1].fixed==guest && !room[1].outfit && !room[1].players[1].ready);
    bad=room[1];
    bad.fixed=bad.players[0].kit=host;
    assert(!valid_room(&bad,net.link)); /* internally valid but changed mid-lobby */
    reject_kit(host);
    local[1].kit=guest;
    frames(4);
    use(0);
    pvp_start(1);
    frames(4);
    assert(room[1].started && room[1].fixed==guest);
    assert(room[1].players[0].kit==guest && room[1].players[1].kit==guest);
    close_host();
}

static void hegemony(void)
{
    /* Stinger: two single mounts. Assault: a double and two singles.
     * Juggernaut: both heavy-only double weapons. None of these custom
     * selections use the weapons whose bans disable the campaign kits. */
    const unsigned custom[]={0x330704,0x43470a,0x530e0d};
    const unsigned weapons[][4]={{4,0,7,0},{10,0,7,4},{13,0,14,0}};
    const unsigned campaign[][4]={{25,0,22,0},{25,29,22,0},{27,29,22,0}};
    const unsigned native[]={custom[0]|PVP_HEG_KIT,custom[1]|PVP_HEG_KIT,custom[2]|PVP_HEG_KIT};
    const unsigned no_grenades=PVP_ALL&~(1u<<3);
    const unsigned forged=pvp_default_kit(PVP_ALL)|PVP_HEG_KIT;
    assert(!mode_kit(PVP_TEAM,forged,PVP_ALL)); /* Centauri armor */
    assert(!pvp_valid_kit(custom[0]|(4u<<4),PVP_ALL)); /* Stinger secondary */
    assert(!pvp_valid_kit(0x430e0d,PVP_ALL)); /* Assault with heavy guns */
    for (unsigned i=0;i<3;i++) {
        unsigned suit=i+3,kit=native[i];
        assert(PVP_SUIT(kit)==suit && PVP_SUIT(custom[i])==suit);
        assert(!pvp_valid_kit(kit,PVP_ALL&~(1u<<(PVP_SUIT_BIT+suit))));
        assert(!pvp_valid_kit(kit,PVP_ALL&~PVP_HEG_ALLOWED));
        assert(!pvp_valid_kit(kit,PVP_ALL&~(1u<<5)));
        assert(!pvp_valid_kit(kit,PVP_ALL&~(1u<<6)));
        assert(pvp_valid_kit(kit,no_grenades)==(i==0));
        assert(pvp_fix_kit(kit,PVP_ALL&~PVP_HEG_ALLOWED)==(kit&~PVP_HEG_KIT));
        assert(!pvp_valid_kit(kit|0x80000000u,PVP_ALL));
        for (unsigned slot=0;slot<4;slot++) {
            assert(pvp_kit_weapon(custom[i],slot)==weapons[i][slot]);
            assert(pvp_kit_weapon(kit,slot)==campaign[i][slot]);
        }
        assert(!pvp_kit_weapon(kit,4));
        for (unsigned mode=PVP_DUEL;mode<=PVP_COOP;mode++) {
            assert(valid_rules(mode,0,PVP_ALL,0,custom[i]));
            assert(valid_rules(mode,0,PVP_ALL,0,kit)==(mode==PVP_TEAM));
            PvpRoom r={.mode=mode,.allowed=PVP_ALL,.outfit=1};
            PvpState pilot={.kit=custom[i],.ready=1};
            assert(valid_equipment(&r,1,&pilot));
            pilot.kit=kit;
            assert(valid_equipment(&r,1,&pilot)==(mode==PVP_TEAM));
        }
    }

    /* The Juggernaut can fire slot 1 despite its saved double mount.
     * The Assault cannot fire slot 3 despite its saved single mount. */
    start_host(2);
    pvp_configure(PVP_TEAM,1,2);
    pvp_rules(0,PVP_ALL,1,0);
    local[0]=(PvpState){.kit=native[1],.ready=1};
    local[1]=(PvpState){.kit=native[2],.ready=1};
    frames(2);
    join(1);
    frames(4);
    reject_kit(forged);
    reject_kit(native[1]|0x80000000u);
    pvp_start(1);
    frames(4);
    for (int i=0;i<2;i++) {
        assert(room[i].started && room[i].mode==PVP_TEAM && room[i].outfit);
        assert(room[i].players[0].kit==native[1] && room[i].players[1].kit==native[2]);
        use(i);
        PvpShot shot=pulse(i);
        shot.slot=3;
        assert(!pvp_send_shot(&shot));
        shot.slot=i ? 1 : 2;
        assert(pvp_send_shot(&shot));
    }
    frames(4);
    for (int i=0;i<2;i++) {
        PvpShot shot;
        use(i);
        assert(pvp_take_shot(&shot) && shot.owner==1u-i && shot.slot==1u+i);
        assert(!pvp_take_shot(&shot));
    }
    close_host();

    start_host(2);
    pvp_configure(PVP_TEAM,1,2);
    pvp_rules(0,no_grenades,1,0);
    local[0].kit=native[0];
    local[1].kit=custom[1];
    frames(2);
    join(1);
    frames(4);
    reject_kit(native[1]);
    reject_kit(native[2]);
    assert(net.room.players[1].kit==custom[1]);
    close_host();

    start_host(2);
    pvp_configure(PVP_TEAM,1,2);
    pvp_rules(0,PVP_ALL,0,native[1]);
    local[0].kit=local[1].kit=native[1];
    frames(2);
    join(1);
    frames(4);
    reject_kit(native[1]&~PVP_HEG_KIT);
    pvp_start(1);
    frames(4);
    for (int i=0;i<2;i++) {
        assert(room[i].started && !room[i].outfit && room[i].fixed==native[1]);
        for (int j=0;j<2;j++) assert(room[i].players[j].kit==native[1]);
    }
    close_host();
}

static void specialists(void)
{
    static const int roles[48][2]={
        [5]={PVP_ELECTRONICS,PVP_REPAIR}, [32]={PVP_ELECTRONICS,PVP_REPAIR},
        [21]={PVP_ELECTRONICS,PVP_DEMO}, [24]={PVP_ELECTRONICS,PVP_DEMO},
        [25]={PVP_ELECTRONICS,PVP_DEMO}, [30]={PVP_ELECTRONICS,PVP_FLIGHT},
        [23]={PVP_DEMO}, [27]={PVP_DEMO}, [31]={PVP_DEMO}, [34]={PVP_DEMO},
        [33]={PVP_ELECTRONICS}
    };
    for (unsigned m=0;m<SDL_arraysize(roles);m++) {
        assert(pvp_role(m,0,0)==PVP_PILOT);
        assert(pvp_role(m,1,0)==roles[m][0]);
        assert(pvp_role(m,1,1)==PVP_PILOT);
        assert(pvp_role(m,0x8420,5)==roles[m][0]);
        assert(pvp_role(m,0x8420,10)==roles[m][1]);
        assert(pvp_role(m,0x8420,15)==PVP_PILOT);
        /* The first pilot left. The two survivors take the open seats. */
        assert(pvp_role(m,0x8400,5)==PVP_PILOT);
        assert(pvp_role(m,0x8400,10)==roles[m][0]);
        assert(pvp_role(m,0x8400,15)==roles[m][1]);
        assert(!!*pvp_specialists(m)==!!roles[m][0]);
    }
    assert(pvp_role(5,~0u,~0u)==PVP_PILOT);
    assert(!strcmp(pvp_role_name(PVP_PILOT),"Pilot"));
    assert(!strcmp(pvp_specialists(5),"Electronics + Repair"));
    assert(!strcmp(pvp_specialists(30),"Electronics + Flight"));
    assert(!strcmp(pvp_specialists(31),pvp_role_name(PVP_DEMO)));
    assert(!strcmp(pvp_specialists(33),pvp_role_name(PVP_ELECTRONICS)));
}

static void factions(void)
{
    const unsigned centauri=0x030704; /* Scout */
    const unsigned hog=0x530e0d|PVP_HEG_KIT; /* Juggernaut */
    const unsigned c_mask=pvp_side_allowed(PVP_ALL,0),h_mask=pvp_side_allowed(PVP_ALL,1);
    const unsigned c_default=pvp_side_default(PVP_ALL,0),h_default=pvp_side_default(PVP_ALL,1);
    unsigned custom=pvp_side_default(PVP_ALL&~PVP_HEG_ALLOWED,1);
    assert(!(PVP_PACKS&(PVP_WEAPONS|PVP_HEG_ALLOWED|PVP_SUITS)));
    assert(pvp_team_mode(PVP_TEAM) && pvp_team_mode(PVP_FACTIONS));
    assert(!pvp_team_mode(PVP_DUEL) && !pvp_team_mode(PVP_FFA) && !pvp_team_mode(PVP_COOP));
    assert(pvp_both_sides(0x8001u) && !pvp_both_sides(0x5555u) && !pvp_both_sides(0xaaaau));
    assert((c_mask&PVP_SUITS)==(7u<<PVP_SUIT_BIT));
    assert((h_mask&PVP_SUITS)==(63u<<(PVP_SUIT_BIT+3)));
    assert(pvp_valid_kit(c_default,c_mask) && !(c_default&PVP_HEG_KIT));
    assert(pvp_valid_kit(h_default,h_mask) && (h_default&PVP_HEG_KIT));
    assert(pvp_valid_kit(custom,h_mask) && !(custom&PVP_HEG_KIT));
    assert(!pvp_side_default(c_mask,1) && !pvp_side_default(h_mask,0));
    assert(!pvp_valid_kit(hog,c_mask) && !pvp_valid_kit(centauri,h_mask));
    PvpRoom r={.mode=PVP_TEAM,.outfit=1,.allowed=PVP_ALL};
    PvpState native={.kit=hog,.ready=1},scout={.kit=centauri,.ready=1};
    for (int i=0;i<2;i++) {
        assert(!pvp_is_hog(&r,i));
        assert(valid_equipment(&r,i,&native) && valid_equipment(&r,i,&scout));
    }
    r.mode=PVP_FACTIONS;
    /* Removing all regular HOG armor still permits Clone Warriors.
     * Isolate each model and check the lobby's recommended kit as well
     * as a custom loadout in both even and odd player slots. */
    const unsigned clones=PVP_ALL&~(7u<<(PVP_SUIT_BIT+3));
    const unsigned no_hog=clones&~(7u<<(PVP_SUIT_BIT+6));
    const unsigned campaign[][4]={{26,29,27,24},{30,23,24,0},{31,26,30,23}};
    assert(!pvp_side_default(no_hog,1));
    for (unsigned suit=6;suit<=8;suit++) {
        unsigned only=no_hog|(1u<<(PVP_SUIT_BIT+suit));
        unsigned kit=pvp_fix_kit((suit<<20)|0x34774u,only);
        assert(kit && !(kit&PVP_HEG_KIT) && PVP_SUIT(kit)==suit);
        assert(pvp_side_default(only,1)&PVP_HEG_KIT);
        assert(PVP_SUIT(pvp_side_default(only,1))==suit);
        assert(pvp_valid_kit(kit,clones) && !pvp_valid_kit(kit,no_hog));
        assert(pvp_kit_weapon(kit,0)==4 && pvp_kit_weapon(kit,2)==7);
        PvpState clone={.kit=kit,.ready=1};
        r.allowed=only;
        assert(!valid_equipment(&r,0,&clone) && valid_equipment(&r,1,&clone));
        clone.kit|=PVP_HEG_KIT;
        assert(!valid_equipment(&r,0,&clone) && valid_equipment(&r,1,&clone));
        for (unsigned slot=0;slot<4;slot++) {
            unsigned weapon=campaign[suit-6][slot];
            assert(pvp_kit_weapon(clone.kit,slot)==weapon);
            if (weapon) assert(!pvp_heg_allowed(suit,only&~(1u<<pvp_weapon_art(weapon))));
        }
    }
    r.allowed=PVP_ALL;
    for (unsigned side=0;side<=1;side++) {
        r.host_hog=side;
        for (unsigned i=0;i<PVP_MAX;i++) {
            int is_hog=(i&1)^side;
            assert(pvp_is_hog(&r,i)==is_hog);
            assert(!strcmp(pvp_faction_name(&r,i),is_hog ? "Hegemony" : "Centauri"));
            assert(valid_equipment(&r,i,&native)==is_hog);
            assert(valid_equipment(&r,i,&scout)==!is_hog);
        }
        start_host(3);
        pvp_configure(PVP_FACTIONS,1,3);
        assert(!pvp_faction_rules(0,c_mask,1,side,0,0));
        assert(!pvp_faction_rules(0,h_mask,1,side,0,0));
        assert(!pvp_faction_rules(0,PVP_ALL,1,2,0,0));
        assert(!pvp_faction_rules(0,PVP_ALL,0,side,hog,centauri));
        assert(!pvp_faction_rules(0,PVP_ALL&~PVP_HEG_ALLOWED,0,side,centauri,hog));
        assert(pvp_faction_rules(0,clones,0,side,0,0));
        assert(PVP_SUIT(net.room.fixed_hog)>=6 && PVP_SUIT(net.room.fixed_hog)<=8);
        assert(pvp_faction_rules(0,PVP_ALL,0,side,0,0));
        assert(net.room.fixed==c_default && net.room.fixed_hog==h_default);

        /* First play as Centauri with individual equipment, then host
         * as HOG and require a different shared loadout on each side. */
        int choose=!side;
        assert(pvp_faction_rules(1,PVP_ALL,choose,side,choose?0:centauri,choose?0:hog));
        local[0]=side ? native : scout;
        local[1]=side ? scout : native;
        frames(2);
        join(1);
        frames(4);
        assert(!pvp_faction_rules(1,PVP_ALL,choose,side,0,0)); /* guest */
        PvpRoom bad=room[1];
        assert(valid_room(&bad,net.link));
        bad.players[1].kit=bad.players[0].kit;
        assert(!valid_room(&bad,net.link));
        bad=room[1];
        bad.host_hog=2;
        assert(!valid_room(&bad,net.link));
        bad=room[1];
        bad.fixed_hog=centauri;
        assert(!valid_room(&bad,net.link));
        bad=room[1];
        bad.host_hog^=1;
        bad.players[0]=local[1];
        bad.players[1]=local[0];
        assert(!valid_room(&bad,net.link)); /* new sides after joining */
        reject_kit(local[0].kit);
        if (!choose) reject_kit(0x133674); /* valid Centauri, wrong fixed kit */
        for (unsigned round=1;round<=2;round++) {
            use(0);
            pvp_start(round);
            frames(4);
            for (int i=0;i<2;i++) {
                assert(room[i].mode==PVP_FACTIONS && room[i].round==round && room[i].started);
                assert(room[i].host_hog==side && room[i].outfit==(unsigned)choose);
                assert(room[i].fixed==(choose?0:centauri) && room[i].fixed_hog==(choose?0:hog));
                for (int j=0;j<2;j++) assert(room[i].players[j].kit==local[j].kit);
            }
        }
        close_host();
    }

    /* Slots 0 and 2 are both Centauri. A disconnect can leave enough
     * ready players by count and still leave one faction empty. */
    start_host(3);
    pvp_configure(PVP_FACTIONS,1,3);
    assert(pvp_faction_rules(0,PVP_ALL,1,0,0,0));
    local[0]=local[2]=scout;
    local[1]=native;
    frames(2);
    join(1);
    join(2);
    frames(4);
    use(1);
    pvp_disconnect();
    frames(4);
    use(0);
    assert(net.room.mask==5 && net.room.players[0].ready && net.room.players[2].ready);
    pvp_start(1);
    assert(!net.room.started);
    close_host();
}

static void pilot_names(void)
{
    for (int i=0;i<3;i++) {
        assert(!strcmp(pvp_display_name(room+i,0),"Host9"));
        assert(!strcmp(pvp_display_name(room+i,1),"Ace-9_alpha"));
        assert(!strcmp(pvp_display_name(room+i,2),"Bravo"));
    }
}

static void name_packets(void)
{
    use(0);
    assert(!pvp_set_name("Impostor"));
    uint32_t update[UPDATE_WORDS]={0};
    update[ROUND]=net.room.round;
    memcpy(update+BODY,net.room.players+1,sizeof(PvpState));
    char *name=(char *)(update+UPDATE_WORDS-NAME_WORDS);
    memset(name,'a',PVP_NAME_BYTES); /* no terminator */
    assert(!snapshot(net.link+1,update));
    SDL_strlcpy(name,"Impostor",PVP_NAME_BYTES);
    assert(!snapshot(net.link+1,update));
    assert(!strcmp(net.room.names[1],"Ace-9_alpha"));

    use(1);
    PvpRoom bad=net.room;
    memset(bad.names[0],'z',PVP_NAME_BYTES);
    assert(!valid_room(&bad,net.link));
    SDL_strlcpy(bad.names[0],"Other",PVP_NAME_BYTES);
    assert(!valid_room(&bad,net.link)); /* locked after deployment */
    bad=net.room;
    bad.names[4][0]='A';
    assert(!valid_room(&bad,net.link)); /* no player in this slot */

    /* A full shot batch has no roster. Leave the entire names region
     * non-text and verify it is never treated as pilot data. */
    uint32_t burst[WORDS]={0};
    burst[ROUND]=net.room.round;
    burst[COUNT]=BATCH;
    memcpy(burst+BODY,&net.room,ROOM_WORDS*4);
    memset(burst+WORDS-ROSTER_WORDS,0xff,ROSTER_WORDS*4);
    PvpNetwork saved=net;
    assert(snapshot(net.link,burst));
    assert(!memcmp(net.room.names,saved.room.names,sizeof net.room.names));
    net=saved;
}

/* Drop a guest's first pulse and inject corrupt copies from the correct
 * endpoint. None may commit an event or advance the session serial. */
static void retry(void)
{
    PvpShot s=pulse(1),got;
    use(1);
    assert(pvp_send_shot(&s));
    send_state(net.link,local+1);
    uint32_t serial=net.link[0].sent;
    use(0);
    uint32_t w[WORDS+1]={0};
    int n=-1;
    for (int i=0;i<100;i++) {
        n=recvfrom(net.fd,(char *)w,sizeof w,0,NULL,NULL);
        if (n==UPDATE_WORDS*4 && ntohl(w[SLOT])==1 && ntohl(w[SERIAL])==serial) break;
        if (n<0) SDL_Delay(1);
    }
    assert(n==UPDATE_WORDS*4 && ntohl(w[COUNT])==1);
    uint32_t stale=net.link[1].received;
    use(1);
    w[BODY+STATE_WORDS]=htonl(123);
    w[SERIAL]=htonl(stale);
    inject(w,n);
    w[SERIAL]=htonl(serial+100);
    w[HOST_ID]^=htonl(2);
    inject(w,n);
    w[HOST_ID]^=htonl(2);
    w[CLIENT_ID]^=htonl(2);
    inject(w,n);
    w[CLIENT_ID]^=htonl(2);
    inject(w,n-1);
    inject(w,n+1);
    w[BODY+STATE_WORDS+9]=htonl(2); /* cannot fire as another pilot */
    inject(w,n);
    w[BODY+STATE_WORDS+9]=htonl(1);
    w[COUNT]=htonl(BATCH+1);
    inject(w,n);
    w[COUNT]=htonl(1);
    w[ACK]=htonl(300);
    inject(w,n);
    send_state(net.link,local+1);
    send_state(net.link,local+1);
    frames(8);
    for (int i=0;i<count;i++) {
        use(i);
        if (i!=1) assert(pvp_take_shot(&got) && !memcmp(&got,&s,sizeof s));
        assert(!pvp_take_shot(&got));
    }
    use(1);
    assert(net.link[0].tx.head==1);
}

static void backpressure(void)
{
    use(0);
    PvpShot s=pulse(0),got;
    for (int i=0;i<CAPACITY;i++) {
        s.tx=i;
        assert(pvp_send_shot(&s));
    }
    assert(!pvp_send_shot(&s));
    frames(45);
    use(0);
    s.tx=CAPACITY;
    assert(pvp_send_shot(&s));
    frames(5);
    for (int i=1;i<count;i++) {
        use(i);
        for (int j=0;j<CAPACITY;j++) assert(pvp_take_shot(&got) && got.tx==j);
        assert(!pvp_take_shot(&got));
    }
    frames(5);
    for (int i=1;i<count;i++) {
        use(i);
        assert(pvp_take_shot(&got) && got.tx==CAPACITY && !pvp_take_shot(&got));
    }
}

static void world_and_lives(void)
{
    unsigned char data[1100]={1,0,127,255},out[1100];
    use(0);
    pvp_send_world(data,19);
    data[1099]=55;
    pvp_send_world(data,1100);
    pvp_send_world(data,1101);
    frames(4);
    for (int i=1;i<count;i++) {
        use(i);
        assert(!pvp_take_world(out,1099));
        assert(pvp_take_world(out,sizeof out)==1100 && !memcmp(out,data,1100));
        assert(!pvp_take_world(out,sizeof out));
    }
    use(1);
    PvpShot old=pulse(1),got;
    assert(pvp_send_shot(&old));
    frames(4);
    local[1].epoch++;
    frames(4);
    for (int i=0;i<count;i++) {
        use(i);
        assert(!pvp_take_shot(&got));
    }
    use(1);
    assert(!pvp_send_shot(&old));
    PvpShot current=pulse(1);
    assert(pvp_send_shot(&current));
    use(0);
    pvp_start(2);
    for (int i=0;i<50 && room[1].round!=2;i++) frames(1);
    /* This guest resets its life counter when a new round begins. */
    local[1].epoch=1;
    current=pulse(1);
    frames(6);
    for (int i=0;i<count;i++) {
        use(i);
        assert(room[i].round==2 && room[i].players[1].epoch==1 && !pvp_take_shot(&got));
    }
    use(1);
    assert(pvp_send_shot(&current));
    frames(4);
    use(2);
    assert(pvp_take_shot(&got) && got.epoch==current.epoch);
}

static void disconnects(void)
{
    use(2);
    pvp_disconnect();
    frames(4);
    assert(room[0].mask==3 && room[1].mask==3);
    assert(!room[0].names[2][0] && !room[1].names[2][0]);
    refused(2); /* no replacing pilots after start */
    use(1);
    net.link[0].host_id=0; /* simulate silent loss */
    pvp_disconnect();
    frames(4);
    now+=5001;
    assert(step(0)==PVP_WAITING && room[0].mask==1 && room[0].started);
    pvp_disconnect();
    assert(pvp_open("127.0.0.1",port,now));
    now+=12001;
    assert(step(0)==PVP_LOST);
    pvp_disconnect();
}

static MatchCar test_car(int pilot)
{
    return (MatchCar){.epoch=local[pilot].epoch,.x=(100+pilot)*256,.y=500*256,.z=-20*256,
        .axes={127,0,0,0,127,0,0,0,127},.flags=CAR_PRESENT|CAR_SEATED|CAR_BOOSTING,
        .phase=3,.travel={-20,22,17,11},.steer={2,-2},.spin={255,7,105,38}};
}

static MatchMotion test_motion(void)
{
    return (MatchMotion){.stamp=(uint32_t)now,.generation=27,.velocity={1142,-200,-41},.grounded=1};
}

static void position_pilots(int n)
{
    for (int i=0;i<n;i++) {
        local[i].x=(100+i)*65536;
        local[i].y=500*65536;
        local[i].z=-20*65536;
    }
}

/* Send with pilot 1's actual socket and session credentials, bypassing
 * the local filter. Neither a forged slot nor an old life may move a car. */
static void inject_car(const CarPacket *packet,unsigned slot,unsigned round,unsigned serial,int delta)
{
    use(1);
    uint32_t w[WORDS]={0};
    /* The injected datagram has its own serial. Keep the live sender's
     * sequence intact, especially when replaying a previous round. */
    uint32_t sent=net.car_sent;
    header(net.link,w,CARS);
    net.car_sent=sent;
    w[SLOT]=slot;
    w[ROUND]=round;
    w[SERIAL]=serial;
    memcpy(w+HEADER,packet,sizeof *packet);
    transmit(net.link,w,HEADER,HEADER*4+(int)sizeof *packet+delta);
}

static void car_packet(const MatchCar *car,unsigned slot,unsigned round,unsigned serial,int delta)
{
    CarPacket packet={.car=*car,.motion=test_motion()};
    inject_car(&packet,slot,round,serial,delta);
}

static void vehicles_disabled(void)
{
    MatchCar car=test_car(1),out[MATCH_CARS],empty[MATCH_CARS]={0};
    car.flags=CAR_PRESENT; /* parked, so only the room rule blocks this packet */
    MatchMotion drive=test_motion(),motion[MATCH_CARS],still[MATCH_CARS]={0};
    use(1);
    assert(!(net.room.allowed&PVP_CARS));
    memset(out,0xff,sizeof out);
    memset(motion,0xff,sizeof motion);
    pvp_cars(&car,&drive,out,motion,now);
    assert(!memcmp(out,empty,sizeof out) && !net.car_sent);
    assert(!memcmp(motion,still,sizeof motion) && !pvp_car_eligible());
    car_packet(&car,1,net.room.round,1,0);
    frames(4);
    use(0);
    assert(!net.car_received[1] && !net.cars[1].flags);
}

static void vehicles(void)
{
    position_pilots(3);
    MatchCar host=test_car(0),guest=test_car(1),out[MATCH_CARS],empty[MATCH_CARS]={0};
    MatchMotion drive=test_motion(),motion[MATCH_CARS],still[MATCH_CARS]={0};
    assert(HEADER*4+sizeof(CarPacket)*MATCH_CARS<1400);
    assert(match_car_valid(&host) && match_car_valid(&guest));
    MatchCar bad=guest;
    bad.axes[0]=0;
    assert(!match_car_valid(&bad));
    bad=guest;
    bad.phase=4;
    assert(!match_car_valid(&bad));
    bad=guest;
    bad.flags=CAR_SEATED;
    assert(!match_car_valid(&bad));
    bad=guest;
    bad.x=-1;
    assert(!match_car_valid(&bad));
    assert(!valid_rules(PVP_COOP,0,PVP_CARS,1,0));
    start_host(3);
    pvp_rules(0,PVP_ALL|PVP_CARS,0,0);
    join(1);
    join(2);
    frames(4);
    use(0);
    pvp_cars(&host,&drive,out,motion,now); /* the lobby cannot spawn cars */
    assert(!memcmp(out,empty,sizeof out) && !memcmp(motion,still,sizeof motion));
    pvp_start(1);
    frames(4);
    use(1);
    assert(net.room.started && (net.room.allowed&PVP_CARS));
    unsigned sent=net.link[0].sent;
    drive=test_motion();
    pvp_cars(&guest,&drive,out,motion,now);
    assert(!memcmp(out+1,&guest,sizeof guest));
    assert(!memcmp(motion+1,&drive,sizeof drive));
    assert(net.link[0].sent==sent && net.car_sent && !net.world_seq);
    unsigned serial=net.car_sent;
    pvp_cars(&guest,&drive,out,motion,now+1);
    assert(net.car_sent==serial); /* throttle only the car stream */
    frames(4);
    use(0);
    assert(net.car_received[1]==serial && !memcmp(net.cars+1,&guest,sizeof guest));
    assert(!memcmp(net.motion+1,&drive,sizeof drive));
    MatchMotion host_drive=test_motion();
    host_drive.generation++;
    host_drive.grounded=0;
    pvp_cars(&host,&host_drive,out,motion,now);
    assert(!memcmp(out,&host,sizeof host) && !memcmp(out+1,&guest,sizeof guest));
    assert(!memcmp(motion,&host_drive,sizeof host_drive) && !memcmp(motion+1,&drive,sizeof drive));
    frames(4);
    use(2);
    assert(!memcmp(net.cars,&host,sizeof host) && !memcmp(net.cars+1,&guest,sizeof guest));
    assert(!memcmp(net.motion,&host_drive,sizeof host_drive) && !memcmp(net.motion+1,&drive,sizeof drive));
    assert(!net.cars[2].flags);

    MatchCar moved=guest;
    moved.x++;
    car_packet(&moved,1,1,serial,0);       /* replay of an accepted serial */
    car_packet(&moved,2,1,serial+1,0);     /* another driver's slot */
    car_packet(&moved,1,2,serial+2,0);     /* future round */
    car_packet(&moved,1,1,serial+3,-1);
    car_packet(&moved,1,1,serial+4,1);
    frames(4);
    use(0);
    assert(net.car_received[1]==serial && !net.car_received[2]);
    assert(!memcmp(net.cars+1,&guest,sizeof guest) && !net.cars[2].flags);
    bad=moved;
    bad.epoch--;
    car_packet(&bad,1,1,serial+5,0);
    bad=moved;
    bad.seat=match_seat(0,1);
    car_packet(&bad,1,1,serial+6,0);
    bad.flags=CAR_PRESENT; /* valid parked-car record, but guests cannot grant themselves seats */
    assert(match_car_valid(&bad));
    car_packet(&bad,1,1,serial+7,0);
    bad=moved;
    bad.x+=13*256; /* active driver too far from their own car */
    car_packet(&bad,1,1,serial+8,0);
    CarPacket wrong={.car=moved,.motion=test_motion()};
    wrong.motion.reserved=1;
    inject_car(&wrong,1,1,serial+9,0);
    wrong.motion.reserved=0;
    wrong.motion.generation=0;
    inject_car(&wrong,1,1,serial+10,0);
    wrong.motion=test_motion();
    wrong.motion.grounded=UINT8_MAX;
    inject_car(&wrong,1,1,serial+11,0);
    bad=moved;
    bad.axes[8]=-127; /* a reflected frame cannot supply passenger positions */
    car_packet(&bad,1,1,serial+12,0);
    frames(4);
    use(0);
    assert(!memcmp(net.cars+1,&guest,sizeof guest));
    assert(!memcmp(net.motion+1,&drive,sizeof drive));
    assert(net.car_received[1]==serial);
    car_packet(&moved,1,1,serial+1,0);
    frames(4);
    use(0);
    assert(!memcmp(net.cars+1,&moved,sizeof moved));
    local[1].dead=1;
    frames(4);
    use(0);
    pvp_cars(&host,&host_drive,out,motion,now);
    assert(!out[1].flags);
    local[1].dead=0;
    frames(4);
    use(0);
    pvp_start(2);
    frames(4);
    car_packet(&moved,1,1,serial+8,0); /* delayed previous-round packet */
    frames(4);
    for (int i=0;i<count;i++) {
        use(i);
        assert(net.room.round==2 && !net.car_next && !net.car_sent && !net.car_received[1]);
        assert(!memcmp(net.cars,empty,sizeof empty) && !memcmp(net.motion,still,sizeof still));
    }
    close_host();
}

static void seat_codes(void)
{
    MatchCar cars[MATCH_CARS]={0};
    assert(!match_seat(MATCH_CARS,1) && !match_seat(0,0) && !match_seat(0,4));
    for (unsigned driver=0;driver<MATCH_CARS;driver++) {
        for (unsigned seat=1;seat<=3;seat++) {
            unsigned code=match_seat(driver,seat);
            assert(code && match_driver(code)==driver && match_place(code)==seat);
        }
    }
    cars[0]=test_car(0);
    cars[1].seat=match_seat(0,1); /* a passenger can have no vehicle */
    cars[2]=test_car(2);
    cars[2].flags=CAR_PRESENT;     /* or leave their own car parked */
    cars[2].seat=match_seat(0,2);
    cars[3].seat=match_seat(0,3);
    assert(match_seats_valid(cars));
    cars[4].seat=cars[1].seat;
    assert(!match_seats_valid(cars)); /* double booking */
    cars[4].seat=match_seat(4,1);
    assert(!match_seats_valid(cars)); /* self */
    cars[4].seat=match_seat(2,1);
    assert(!match_seats_valid(cars)); /* parked */
    cars[4].seat=4;
    assert(!match_car_valid(cars+4)); /* seat zero */
    cars[4].seat=UINT8_MAX;
    assert(!match_car_valid(cars+4) && !match_seats_valid(cars));
    cars[0].seat=match_seat(1,1);
    assert(!match_car_valid(cars)); /* driver cannot also be riding */
}

/* Keep calling the public API on every peer, including pilots on foot.
 * No passenger input includes a seat number. Only the host supplies it. */
static MatchCar observed[MATCH_CARS][MATCH_CARS];
static unsigned ride_generation;
static void ride_frames(int driver,int driving)
{
    for (int tick=0;tick<10;tick++) {
        frames(1);
        for (int i=0;i<count;i++) {
            use(i);
            MatchCar car={.epoch=local[i].epoch};
            MatchMotion drive={0},motion[MATCH_CARS];
            if (i==driver) {
                car=test_car(i);
                if (!driving) car.flags=CAR_PRESENT;
                drive=test_motion();
                drive.generation=ride_generation;
            }
            pvp_cars(&car,&drive,observed[i],motion,now);
        }
    }
    for (int i=0;i<count;i++) {
        assert(match_seats_valid(observed[i]));
        for (int j=0;j<count;j++) assert(observed[i][j].seat==observed[0][j].seat);
    }
}

static void ride_room(unsigned mode,int pilots,int driver)
{
    ride_generation=27;
    position_pilots(pilots);
    start_host(pilots);
    pvp_configure(mode,1,pilots);
    pvp_rules(0,PVP_ALL|PVP_CARS,0,0);
    for (int i=0;i<pilots;i++) local[i].kit=pvp_pilot_kit(&net.room,i);
    for (int i=1;i<pilots;i++) join(i);
    frames(4);
    use(0);
    pvp_start(1);
    assert(net.room.started);
    ride_frames(driver,1);
    use(driver);
    assert(!(pvp_car_eligible()&(1u<<driver)) && !pvp_car_pending());
    assert(!pvp_car_request(driver) && !pvp_car_request(MATCH_CARS));
}

static void passengers(void)
{
    /* A guest drives. The host and two guests compete for three seats. */
    ride_room(PVP_COOP,5,1);
    for (int i=0;i<4;i++) if (i!=1) {
        use(i);
        assert((pvp_car_eligible()&2u) && pvp_car_request(1));
        assert(pvp_car_pending() && !pvp_car_request(1));
    }
    ride_frames(1,1);
    unsigned seats=0;
    for (int i=0;i<4;i++) if (i!=1) {
        use(i);
        assert(!pvp_car_pending());
        unsigned code=observed[0][i].seat;
        assert(code && match_driver(code)==1);
        seats|=1u<<match_place(code);
    }
    assert(seats==14 && !observed[0][4].seat);
    use(4);
    assert(!(pvp_car_eligible()&2u) && !pvp_car_request(1));
    use(2);
    assert(pvp_car_request(-1));
    ride_frames(1,1);
    assert(!observed[0][2].seat);
    use(4);
    assert((pvp_car_eligible()&2u) && pvp_car_request(1));
    ride_frames(1,1);
    assert(observed[0][4].seat && match_driver(observed[0][4].seat)==1);
    ride_frames(1,0); /* driver steps out */
    for (int i=0;i<count;i++) {
        use(i);
        assert(!observed[0][i].seat && !pvp_car_eligible());
    }
    close_host();

    /* The host drives. A teammate on slot 2 can board, slot 1 cannot. */
    const int modes[]={PVP_TEAM,PVP_FACTIONS};
    for (unsigned i=0;i<SDL_arraysize(modes);i++) {
        ride_room(modes[i],3,0);
        use(1);
        assert(!(pvp_car_eligible()&1u) && !pvp_car_request(0));
        use(2);
        assert((pvp_car_eligible()&1u) && pvp_car_request(0));
        ride_frames(0,1);
        assert(observed[0][2].seat && match_driver(observed[0][2].seat)==0);
        assert(!observed[0][1].seat);
        ride_generation++;
        ride_frames(0,1); /* same pilot, replacement car, old request still being sent */
        assert(!observed[0][2].seat);
        close_host();
    }

    /* Outside team modes, opponents can share a car but must be near
     * the driver when the host handles the request. */
    ride_room(PVP_FFA,2,0);
    local[1].x=107*65536;
    ride_frames(0,1);
    use(1);
    assert(pvp_car_request(0) && pvp_car_pending());
    ride_frames(0,1);
    use(1);
    assert(!pvp_car_pending() && !observed[0][1].seat);
    local[1].x=106*65536;
    ride_frames(0,1);
    use(1);
    assert((pvp_car_eligible()&1u) && pvp_car_request(0));
    ride_frames(0,1);
    assert(observed[0][1].seat);
    use(0);
    pvp_start(2);
    frames(4);
    for (int i=0;i<count;i++) {
        use(i);
        assert(net.room.round==2 && !net.cars[1].seat && !pvp_car_pending());
    }
    close_host();

    ride_room(PVP_DUEL,2,0);
    use(1);
    assert(pvp_car_request(0) && pvp_car_request(-1)); /* cancel before transmission */
    ride_frames(0,1);
    assert(!observed[0][1].seat);
    use(1);
    assert(pvp_car_request(0));
    ride_frames(0,1);
    assert(observed[0][1].seat);
    local[1].dead=1;
    ride_frames(0,1);
    assert(!observed[0][1].seat);
    local[1].dead=0;
    ++local[1].epoch;
    ride_frames(0,1);
    use(1);
    assert(!observed[0][1].seat && pvp_car_request(0));
    ride_frames(0,1);
    assert(observed[0][1].seat);
    /* Room traffic continues, but the driver stops publishing cars. */
    frames(40);
    use(1);
    MatchCar rider={.epoch=local[1].epoch},cars[MATCH_CARS];
    MatchMotion idle={0},motion[MATCH_CARS];
    pvp_cars(&rider,&idle,cars,motion,now);
    assert(!cars[0].flags && !cars[1].seat && !motion[0].generation);
    close_host();
}

static void ram_feedback(void)
{
    /* A guest hits another guest. Repeated snapshots carry the last
     * loss but only the driver should see it, and only once. */
    ride_room(PVP_FFA,3,1);
    use(2);
    pvp_car_report(1,37);
    ride_frames(1,1);
    use(0);
    assert(!pvp_car_feedback());
    use(1);
    assert(pvp_car_feedback()==37 && !pvp_car_feedback());
    ride_frames(1,1);
    use(1);
    assert(!pvp_car_feedback());
    use(0);
    pvp_car_report(1,12);
    ride_frames(1,1);
    use(1);
    assert(pvp_car_feedback()==12);
    use(2);
    pvp_car_report(1,50);
    ++ride_generation; /* no credit display on a replacement car */
    ride_frames(1,1);
    use(1);
    assert(!pvp_car_feedback());
    close_host();

    ride_room(PVP_COOP,2,0);
    use(1);
    pvp_car_report(0,65);
    assert(!net.ram[1].serial);
    close_host();
}

int main(void)
{
    bounds();
    equipment();
    hegemony();
    specialists();
    factions();
    for (int i=0;i<PVP_MAX;i++)
        local[i]=(PvpState){.x=100+i,.y=500,.z=-800*65536,.heading=65535,.health=100,
                            .ready=1,.epoch=i+1,.armor=0x64000102,.aux=5000+i,.score=999,
                            .kit=pvp_default_kit(PVP_ALL)};
    start_host(3);
    assert(pvp_set_name("Host9"));
    join_named(1,"Ace-9_alpha");
    join_named(2,"Bravo");
    refused(3);
    frames(4);
    pilot_names();
    use(0);
    pvp_start(1);
    frames(5);
    pilot_names();
    name_packets();
    vehicles_disabled();
    retry();
    backpressure();
    world_and_lives();
    pilot_names();
    disconnects();

    start_host(PVP_MAX);
    for (int i=1;i<PVP_MAX;i++) {
        char name[PVP_NAME_BYTES];
        SDL_snprintf(name,sizeof name,"Pilot-%d",i+1);
        join_named(i,name);
    }
    refused(PVP_MAX);
    frames(4);
    use(0);
    pvp_start(1);
    pvp_score(15,42);
    frames(6);
    for (int i=0;i<count;i++) {
        use(i);
        assert(room[i].mask==65535 && room[i].mode==4 && room[i].mission==35);
        assert(!strcmp(pvp_display_name(room+i,0),"P1"));
        assert(!strcmp(pvp_display_name(room+i,15),"Pilot-16"));
        for (int j=0;j<count;j++) {
            PvpState expected=local[j];
            expected.score=j==15 ? 42 : 0;
            assert(!memcmp(&room[i].players[j],&expected,sizeof expected));
        }
        PvpShot s=pulse(i);
        assert(pvp_send_shot(&s));
    }
    frames(12);
    for (int i=0;i<count;i++) {
        use(i);
        unsigned seen=1u<<i;
        PvpShot got;
        while (pvp_take_shot(&got)) {
            assert(!(seen&(1u<<got.owner)));
            seen|=1u<<got.owner;
        }
        assert(seen==65535);
    }
    close_host();
    vehicles();
    seat_codes();
    passengers();
    ram_feedback();
    return 0;
}
