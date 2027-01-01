/* One host relays each pilot's native state and reliable fire events.
 * Position and world snapshots are latest-only. All traffic is IPv4 UDP. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET PvpSocket;
typedef int AddrLen;
#define BAD_SOCKET INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <unistd.h>
typedef int PvpSocket;
typedef socklen_t AddrLen;
#define BAD_SOCKET (-1)
#define closesocket close
#endif
#include <stddef.h>
#include <SDL3/SDL.h>
#include "pvp_net.h"
#include "pvp_kit.h"

enum { HELLO=1, ACCEPT, UPDATE, ROOM, LEAVE, WORLD, CARS, MAGIC=0x4b50560a };
enum { TAG, TYPE, CLIENT_ID, HOST_ID, SLOT, SERIAL, ROUND, HEADER };
enum { ACK=HEADER, FIRST, COUNT, LIVE, BODY,
       STATE_WORDS=16, ROOM_WORDS=12+PVP_MAX*STATE_WORDS, SHOT_WORDS=10,
       BATCH=7, CAPACITY=128, WORLD_BYTES=1100,
       NAME_WORDS=PVP_NAME_BYTES/4, ROSTER_WORDS=PVP_MAX*NAME_WORDS,
       UPDATE_WORDS=BODY+STATE_WORDS+BATCH*SHOT_WORDS+NAME_WORDS,
       WORDS=BODY+ROOM_WORDS+BATCH*SHOT_WORDS };
_Static_assert(sizeof(PvpState)==STATE_WORDS*4, "state layout");
_Static_assert(offsetof(PvpRoom,names)==ROOM_WORDS*4, "room layout");
_Static_assert(sizeof(PvpRoom)==(ROOM_WORDS+ROSTER_WORDS)*4, "name layout");
_Static_assert(ROSTER_WORDS<=BATCH*SHOT_WORDS && UPDATE_WORDS<=WORDS, "name capacity");
_Static_assert(sizeof(PvpShot)==SHOT_WORDS*4, "shot layout");
_Static_assert(WORDS*4<1400 && HEADER*4+WORLD_BYTES<=WORDS*4, "UDP size");

/* head and tail are absolute sequence numbers, including across wrap.
 * ACK is the first shot not yet held by the receiver. */
typedef struct {
    PvpShot shot[CAPACITY];
    uint32_t head,tail;
} ShotQueue;

typedef struct {
    struct sockaddr_in addr;
    uint32_t client_id,host_id,slot,sent,received,offered,ack,round;
    uint64_t last,next;
    ShotQueue tx;
} Peer;

typedef struct {
    uint32_t serial, target, epoch, generation; /* driver+1, zero for exit */
} RideRequest;
typedef struct {
    uint32_t epoch, generation;
    uint16_t loss;
    uint8_t driver, serial;
} RamReceipt;
typedef struct {
    MatchCar car;
    MatchMotion motion;
    RideRequest ride;
    RamReceipt ram;
} CarPacket;

typedef struct {
    PvpSocket fd;
    int active,host,capacity,roster_locked;
    char name[PVP_NAME_BYTES];
    PvpRoom room;
    Peer link[PVP_MAX]; /* guests use link 0; host uses links 1..15 */
    ShotQueue rx;
    uint32_t car_sent,car_received[PVP_MAX];
    uint64_t car_next,car_seen[PVP_MAX];
    MatchCar cars[MATCH_CARS];
    MatchMotion motion[MATCH_CARS];
    RideRequest want,answer[PVP_MAX];
    RamReceipt ram[PVP_MAX];
    uint8_t shown[PVP_MAX];
    uint32_t world_seq;
    int world_size;
    uint8_t world[WORLD_BYTES];
} PvpNetwork;
static PvpNetwork net;

int pvp_valid_name(const char *name)
{
    if (!name) return 0;
    for (int i=0;i<PVP_NAME_BYTES;i++) {
        if (!name[i]) return 1;
        if (!pvp_name_char(name[i])) return 0;
    }
    return 0;
}

const char *pvp_display_name(const PvpRoom *room,unsigned id)
{
    static const char *const slots[PVP_MAX]={"P1","P2","P3","P4","P5","P6","P7","P8",
                                            "P9","P10","P11","P12","P13","P14","P15","P16"};
    if (!room || id>=PVP_MAX) return "?";
    return room->names[id][0] ? room->names[id] : slots[id];
}

int pvp_address(const char *ip)
{
    struct in_addr addr;
    return ip && inet_pton(AF_INET,ip,&addr)==1 && ntohl(addr.s_addr)>0 &&
           ntohl(addr.s_addr)<0xe0000000u;
}

/* Display hint only. Keep the listener bound to all interfaces and
 * show just a private IPv4 address of the local machine, if available. */
int pvp_host_address(char ip[16])
{
    char name[256]={0};
    struct addrinfo hints={0},*list;
    if (!ip) return 0;
    ip[0]=0;
    if (!net.active || !net.host || gethostname(name,sizeof name-1)) return 0;
    hints.ai_family=AF_INET;
    hints.ai_socktype=SOCK_DGRAM;
    if (getaddrinfo(name,NULL,&hints,&list)) return 0;
    for (struct addrinfo *entry=list;entry;entry=entry->ai_next) {
        const struct sockaddr_in *addr=(const struct sockaddr_in *)entry->ai_addr;
        uint32_t v=ntohl(addr->sin_addr.s_addr);
        if ((v>>24)==10 || (v>>20)==0xac1 || (v>>16)==0xc0a8) {
            if (inet_ntop(AF_INET,&addr->sin_addr,ip,16)) break;
        }
    }
    freeaddrinfo(list);
    return ip[0]!=0;
}

static int in_range(int32_t value,int limit)
{
    return value>=-limit*65536 && value<=limit*65536;
}

static int valid_state(const PvpState *s)
{
    for (int shift=0;shift<32;shift+=8)
        if (((s->armor>>shift)&255)>100) return 0;
    return (uint32_t)s->x<3072u*65536 && (uint32_t)s->y<3072u*65536 &&
           in_range(s->z,800) && in_range(s->vx,256) && in_range(s->vy,256) &&
           in_range(s->vz,256) && s->heading<=65535 && s->health<=100 &&
           s->dead<=1 && s->ready<=1 && s->epoch<=1000000 &&
           s->killer<=PVP_MAX && s->score<=1000000;
}

static int mode_kit(unsigned mode,unsigned kit,unsigned allowed)
{
    return (!(kit & PVP_HEG_KIT) || pvp_team_mode(mode)) && pvp_valid_kit(kit,allowed);
}

static int valid_rules(unsigned mode,unsigned map,unsigned allowed,unsigned outfit,unsigned fixed)
{
    if (map>PVP_MAP_MAX || outfit>1 || !allowed || (allowed&~(PVP_ALL | PVP_CARS))) return 0;
    if (outfit && fixed) return 0;
    return mode_kit(mode,outfit ? pvp_default_kit(allowed) : fixed,allowed);
}

unsigned pvp_pilot_allowed(const PvpRoom *room,unsigned id)
{
    return room->mode==PVP_FACTIONS ?
        pvp_side_allowed(room->allowed,pvp_is_hog(room,id)) : room->allowed;
}

unsigned pvp_pilot_kit(const PvpRoom *room,unsigned id)
{
    int hog=pvp_is_hog(room,id);
    if (!room->outfit) return hog ? room->fixed_hog : room->fixed;
    return room->mode==PVP_FACTIONS ? pvp_side_default(room->allowed,hog) :
                                      pvp_default_kit(room->allowed);
}

static int room_rules(const PvpRoom *room)
{
    if (!valid_rules(room->mode,room->map,room->allowed,room->outfit,room->fixed)) return 0;
    if (room->mode!=PVP_FACTIONS) return !room->host_hog && !room->fixed_hog;
    if (room->host_hog>1 || (room->outfit && room->fixed_hog)) return 0;
    for (unsigned i=0;i<2;i++)
        if (!pvp_valid_kit(pvp_pilot_kit(room,i),pvp_pilot_allowed(room,i))) return 0;
    return 1;
}

/* A newly admitted guest learns the rules in its first ROOM. Until
 * deployment it may clear its selection by withdrawing readiness. */
static int valid_equipment(const PvpRoom *room,unsigned id,const PvpState *s)
{
    if (!s->kit) return !room->started && !s->ready;
    if (net.room.started && s->kit!=net.room.players[id].kit) return 0;
    if (!room->outfit && s->kit!=pvp_pilot_kit(room,id)) return 0;
    return mode_kit(room->mode,s->kit,pvp_pilot_allowed(room,id));
}

static int valid_shot(const PvpShot *s)
{
    return (uint32_t)s->x<512u*65536 && (uint32_t)s->y<512u*65536 &&
           in_range(s->z,150) && in_range(s->tx,2048) && in_range(s->ty,2048) &&
           in_range(s->tz,2048) && s->slot<4 && s->locked<=PVP_MAX &&
           s->epoch<=1000000 && s->owner<PVP_MAX;
}

static int connected(unsigned id)
{
    return id!=net.room.me && (net.room.mask&(1u<<id)) && net.link[id].client_id;
}

static int current(const PvpShot *s)
{
    const PvpState *pilot=net.room.players+s->owner;
    return (net.room.mask&(1u<<s->owner)) && s->epoch==pilot->epoch &&
           pvp_kit_weapon(pilot->kit,s->slot);
}

/* Reserve every destination before acknowledging. If one is full the
 * sender will retry and none of the others can see a duplicate. */
static int enqueue(const PvpShot *s,int local)
{
    if (!local && net.rx.tail-net.rx.head==CAPACITY) return 0;
    if (net.host || local) {
        for (unsigned i=0;i<PVP_MAX;i++) {
            if (!connected(i) || i==s->owner) continue;
            ShotQueue *q=&net.link[i].tx;
            if (q->tail-q->head==CAPACITY) return 0;
        }
        for (unsigned i=0;i<PVP_MAX;i++) {
            if (!connected(i) || i==s->owner) continue;
            Peer *p=net.link+i;
            p->tx.shot[p->tx.tail++%CAPACITY]=*s;
            p->next=0;
        }
    }
    if (!local) net.rx.shot[net.rx.tail++%CAPACITY]=*s;
    return 1;
}

int pvp_send_shot(const PvpShot *shot)
{
    if (!net.room.started || !shot || !valid_shot(shot) ||
        shot->owner!=net.room.me || !current(shot)) return 0;
    return enqueue(shot,1);
}

int pvp_take_shot(PvpShot *shot)
{
    if (!shot) return 0;
    while (net.rx.head!=net.rx.tail) {
        PvpShot *s=&net.rx.shot[net.rx.head++%CAPACITY];
        if (current(s)) { *shot=*s; return 1; }
    }
    return 0;
}

static void header(Peer *p,uint32_t *w,int type)
{
    w[TAG]=MAGIC;
    w[TYPE]=type;
    w[CLIENT_ID]=p->client_id;
    w[HOST_ID]=p->host_id;
    w[SLOT]=p->slot;
    w[SERIAL]=type==WORLD ? ++net.world_seq : type==CARS ? ++net.car_sent : ++p->sent;
    w[ROUND]=net.room.round;
}

static void transmit(Peer *p,uint32_t *w,int words,int bytes)
{
    for (int i=0;i<words;i++) w[i]=htonl(w[i]);
    sendto(net.fd,(const char *)w,bytes,0,(struct sockaddr *)&p->addr,sizeof p->addr);
}

static void control(Peer *p,int type)
{
    uint32_t w[HEADER];
    header(p,w,type);
    transmit(p,w,HEADER,HEADER*4);
}

/* Names are raw bytes at the end of a packet. A guest always sends its
 * own. Lobby/round-start packets and quiet game frames have room for the
 * full roster after the shots. Bursts keep all seven reliable shot slots. */
static int name_words(int type,unsigned count)
{
    if (type==UPDATE) return NAME_WORDS;
    return count<=(BATCH*SHOT_WORDS-ROSTER_WORDS)/SHOT_WORDS ? ROSTER_WORDS : 0;
}

static void send_state(Peer *p,const PvpState *local)
{
    uint32_t w[WORDS]={0};
    header(p,w,net.host ? ROOM : UPDATE);
    int base=net.host ? BODY+ROOM_WORDS : BODY+STATE_WORDS;
    if (net.host) {
        memcpy(w+BODY,&net.room,ROOM_WORDS*4);
        w[BODY]=p->slot; /* each guest sees its assigned ID */
    } else memcpy(w+BODY,local,sizeof *local);
    w[ACK]=p->ack;
    w[FIRST]=p->tx.head;
    w[COUNT]=SDL_min(p->tx.tail-p->tx.head,BATCH);
    for (uint32_t i=0;i<w[COUNT];i++) {
        const PvpShot *s=&p->tx.shot[(p->tx.head+i)%CAPACITY];
        /* Retain sequence positions for expired lives but suppress their
         * payloads, so later events keep their original sequence numbers. */
        if (!current(s)) continue;
        w[LIVE]|=1u<<i;
        memcpy(w+base+i*SHOT_WORDS,s,sizeof *s);
    }
    p->offered=p->tx.head+w[COUNT];
    int words=net.host ? WORDS : UPDATE_WORDS;
    int tail=name_words(w[TYPE],w[COUNT]);
    if (net.host && tail) memcpy(w+words-tail,net.room.names,sizeof net.room.names);
    if (!net.host) memcpy(w+words-tail,net.name,sizeof net.name);
    transmit(p,w,words-tail,words*4);
}

/* The driver sends motion and repeats its latest door request. The host
 * acknowledges that serial and publishes the complete seat assignment.
 * A repeated packet can neither take a second seat nor re-board a rider
 * ejected by the driver leaving. Car packets have their own sequence. */
_Static_assert(MATCH_CARS==PVP_MAX && sizeof(MatchCar)==40 && sizeof(MatchMotion)==16 &&
               HEADER*4+PVP_MAX*sizeof(CarPacket)<=WORDS*4,"car datagram");

static int car_current(int i,const MatchCar *c)
{
    return (net.room.mask&(1u<<i)) && !net.room.players[i].dead &&
           c->epoch==net.room.players[i].epoch && match_car_valid(c);
}

/* Player coordinates are 16.16 metres, car coordinates are 24.8 metres. */
static int car_near(unsigned id,const MatchCar *c,int radius256)
{
    const PvpState *s=net.room.players+id;
    int64_t x=s->x/256-c->x, y=s->y/256-c->y, z=s->z/256-c->z;
    return x*x+y*y+z*z<=(int64_t)radius256*radius256;
}

static int can_share(unsigned rider,unsigned driver)
{
    return driver<PVP_MAX && driver!=rider &&
           (!pvp_team_mode(net.room.mode) || !((rider^driver)&1)) &&
           car_current(driver,net.cars+driver) && (net.cars[driver].flags&CAR_SEATED);
}

static unsigned free_seat(unsigned driver)
{
    unsigned used=0;
    for (int i=0;i<PVP_MAX;i++) {
        unsigned code=net.cars[i].seat;
        if (code && match_driver(code)==driver) used|=1u<<match_place(code);
    }
    for (int j=1;j<=3;j++) if (!(used&(1u<<j))) return match_seat(driver,j);
    return 0;
}

static int cars_active(void)
{
    return net.active && net.room.started && (net.room.allowed&PVP_CARS);
}

/* A receipt drives only the driver's HUD. The receiver never applies
 * damage, speed changes or scoring from another machine's hit report. */
void pvp_car_report(unsigned driver,int loss)
{
    unsigned i=net.room.me;
    if (!cars_active() || driver>=PVP_MAX || driver==i || loss<=0 || loss>900 ||
        net.room.mode==PVP_COOP || (pvp_team_mode(net.room.mode) && !((i^driver)&1)) ||
        !(net.cars[driver].flags&CAR_SEATED)) return;
    unsigned serial=net.ram[i].serial%255+1;
    net.ram[i]=(RamReceipt){net.room.players[i].epoch,net.motion[driver].generation,
                            loss,driver+1,serial};
    net.car_next=0;
}

static void accept_receipt(unsigned victim,RamReceipt r)
{
    unsigned d=r.driver-1;
    if (!r.serial || !r.loss || r.loss>900 || d>=PVP_MAX || d==victim ||
        !(net.room.mask&(1u<<victim)) || r.epoch!=net.room.players[victim].epoch ||
        net.room.mode==PVP_COOP || (pvp_team_mode(net.room.mode) && !((victim^d)&1)) ||
        r.generation!=net.motion[d].generation || !(net.cars[d].flags&CAR_SEATED)) return;
    if (net.host && !car_near(victim,net.cars+d,24*256)) return;
    net.ram[victim]=r;
}

int pvp_car_feedback(void)
{
    if (!cars_active()) return 0;
    unsigned me=net.room.me;
    int loss=0;
    for (unsigned i=0;i<PVP_MAX;i++) {
        RamReceipt r=net.ram[i];
        if (r.serial==net.shown[i]) continue;
        net.shown[i]=r.serial;
        if (r.driver==me+1 && r.generation==net.motion[me].generation &&
            (net.cars[me].flags&CAR_SEATED)) loss+=r.loss;
    }
    return loss;
}

unsigned pvp_car_eligible(void)
{
    unsigned me=net.room.me,mask=0;
    if (!cars_active() || net.room.players[me].dead || net.cars[me].seat ||
        (net.cars[me].flags&CAR_SEATED)) return 0;
    for (unsigned i=0;i<PVP_MAX;i++)
        if (can_share(me,i) && free_seat(i)) mask|=1u<<i;
    return mask;
}

int pvp_car_pending(void)
{
    return cars_active() && net.want.target && net.want.serial!=net.answer[net.room.me].serial;
}

int pvp_car_request(int driver)
{
    if (!cars_active() || driver< -1 || driver>=PVP_MAX) return 0;
    if (driver>=0 && (!(pvp_car_eligible()&(1u<<driver)) || pvp_car_pending())) return 0;
    unsigned serial=net.want.serial+1;
    net.want=(RideRequest){.serial=serial ? serial : 1};
    if (driver>=0) {
        net.want.target=driver+1;
        net.want.epoch=net.cars[driver].epoch;
        net.want.generation=net.motion[driver].generation;
    } else net.cars[net.room.me].seat=0;
    net.car_next=0;
    return 1;
}

static void answer_door(unsigned i,RideRequest request)
{
    if (!request.serial || (int32_t)(request.serial-net.answer[i].serial)<=0) return;
    net.answer[i]=request;
    net.cars[i].seat=0;
    unsigned driver=request.target-1;
    if (!can_share(i,driver) || !car_current(i,net.cars+i) || (net.cars[i].flags&CAR_SEATED) ||
        request.epoch!=net.cars[driver].epoch || request.generation!=net.motion[driver].generation ||
        !car_near(i,net.cars+driver,6*256+128)) return;
    net.cars[i].seat=free_seat(driver);
}

/* Never carry a seat across a respawn, car replacement or lost driver.
 * Bind each accepted seat to its original driver's life and car. */
static void release_invalid_seats(void)
{
    for (unsigned i=0;i<PVP_MAX;i++) if (net.cars[i].seat) {
        unsigned d=match_driver(net.cars[i].seat);
        const RideRequest *a=net.answer+i;
        if (!can_share(i,d) || !car_current(i,net.cars+i) || a->target!=d+1 ||
            a->epoch!=net.cars[d].epoch || a->generation!=net.motion[d].generation)
            net.cars[i].seat=0;
    }
}

static void driver_update(unsigned i,const MatchCar *car,const MatchMotion *motion)
{
    unsigned seat=net.cars[i].epoch==car->epoch && !(car->flags&CAR_SEATED) ? net.cars[i].seat : 0;
    net.cars[i]=*car;
    net.cars[i].seat=seat;
    net.motion[i]=*motion;
}

void pvp_cars(const MatchCar *local,const MatchMotion *drive,MatchCar cars[MATCH_CARS],
              MatchMotion motion[MATCH_CARS],uint64_t now)
{
    int me=net.room.me;
    if (!cars_active()) {
        memset(cars,0,sizeof net.cars);
        memset(motion,0,sizeof net.motion);
        return;
    }
    if (net.want.target && (net.room.players[me].dead || (local->flags&CAR_SEATED) ||
        (net.cars[me].epoch && net.cars[me].epoch!=local->epoch))) pvp_car_request(-1);
    driver_update(me,local,drive);
    for (int i=0;i<PVP_MAX;i++) {
        if (!car_current(i,net.cars+i) || (i!=me && now-net.car_seen[i]>750)) {
            SDL_zero(net.cars[i]);
            SDL_zero(net.motion[i]);
        }
    }
    release_invalid_seats();
    if (net.host) answer_door(me,net.want);
    memcpy(cars,net.cars,sizeof net.cars);
    memcpy(motion,net.motion,sizeof net.motion);
    if (now<net.car_next) return;
    net.car_next=now+33;
    int count=net.host ? PVP_MAX : 1;
    uint32_t w[WORDS];
    for (int j=0;j<count;j++) {
        int i=net.host ? j : me;
        CarPacket packet={net.cars[i],net.motion[i],net.host ? net.answer[i] : net.want,net.ram[i]};
        /* Explicitly retract timed-out poses for pilots still connected.
         * The current life tag lets peers accept the empty replacement. */
        if (net.host && !packet.car.flags) packet.car.epoch=net.room.players[i].epoch;
        if (!net.host) packet.car.seat=0;
        memcpy((uint8_t *)(w+HEADER)+j*sizeof packet,&packet,sizeof packet);
    }
    for (int i=0;i<PVP_MAX;i++) if (connected(i)) {
        Peer *p=net.link+i;
        header(p,w,CARS);
        transmit(p,w,HEADER,HEADER*4+count*sizeof(CarPacket));
    }
}

static int valid_car_packet(const CarPacket *p)
{
    return match_car_valid(&p->car) && (!(p->car.flags&CAR_PRESENT) || p->motion.generation) &&
           p->motion.grounded<=1 && !p->motion.reserved && p->ride.target<=PVP_MAX;
}

static void receive_cars(int id,const uint32_t *w,int n,uint64_t now)
{
    if (!cars_active() || !connected(id) || w[ROUND]!=net.room.round ||
        (int32_t)(w[SERIAL]-net.car_received[id])<=0 ||
        n!=HEADER*4+(net.host ? 1 : PVP_MAX)*sizeof(CarPacket)) return;
    CarPacket packets[PVP_MAX];
    memcpy(packets,w+HEADER,n-HEADER*4);
    if (net.host) {
        CarPacket *p=packets;
        if (!valid_car_packet(p) || p->car.seat) return;
        accept_receipt(id,p->ram); /* a lethal impact can arrive after the death state */
        if (!car_current(id,&p->car) ||
            ((p->car.flags&CAR_SEATED) && !car_near(id,&p->car,12*256))) return;
        driver_update(id,&p->car,&p->motion);
        net.car_seen[id]=now;
        release_invalid_seats();
        answer_door(id,p->ride);
    } else {
        MatchCar table[PVP_MAX];
        for (unsigned i=0;i<PVP_MAX;i++) {
            if (!valid_car_packet(packets+i)) return;
            table[i]=packets[i].car;
        }
        if (!match_seats_valid(table)) return;
        for (unsigned i=0;i<PVP_MAX;i++) {
            CarPacket *p=packets+i;
            if (!car_current(i,&p->car)) continue;
            if (i==net.room.me) {
                /* Do not undo a local exit while its acknowledgement is
                 * in flight, or replace the local driver's physics. */
                if (p->ride.serial!=net.want.serial) continue;
                net.cars[i].seat=net.want.target && !(net.cars[i].flags&CAR_SEATED) ?
                                  p->car.seat : 0;
            } else {
                net.cars[i]=p->car;
                net.motion[i]=p->motion;
            }
            net.answer[i]=p->ride;
            net.car_seen[i]=now;
        }
        for (unsigned i=0;i<PVP_MAX;i++)
            if (i!=net.room.me) accept_receipt(i,packets[i].ram);
        release_invalid_seats();
    }
    net.car_received[id]=w[SERIAL];
}

void pvp_send_world(const void *data,int size)
{
    if (!net.host || !data || size<1 || size>WORLD_BYTES) return;
    uint32_t w[WORDS];
    memcpy(w+HEADER,data,size);
    for (int i=1;i<PVP_MAX;i++) if (connected(i)) {
        Peer *p=net.link+i;
        header(p,w,WORLD);
        transmit(p,w,HEADER,HEADER*4+size);
    }
}

int pvp_take_world(void *out,int cap)
{
    int n=net.world_size;
    if (!out || !n || cap<n) return 0;
    memcpy(out,net.world,n);
    net.world_size=0;
    return n;
}

void pvp_disconnect(void)
{
    if (!net.active) return;
    for (int i=0;i<PVP_MAX;i++) if (net.link[i].host_id)
        for (int j=0;j<3;j++) control(net.link+i,LEAVE);
    if (net.fd!=BAD_SOCKET) closesocket(net.fd);
#ifdef _WIN32
    WSACleanup();
#endif
    SDL_zero(net);
}

int pvp_open(const char *ip,int port,uint64_t now)
{
    pvp_disconnect();
    if (port<1 || port>65535 || (ip && !pvp_address(ip))) return 0;
#ifdef _WIN32
    WSADATA data;
    if (WSAStartup(MAKEWORD(2,2),&data)) return 0;
#endif
    net.active=1;
    net.fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    if (net.fd==BAD_SOCKET) goto fail;
#ifdef _WIN32
    u_long on=1;
    if (ioctlsocket(net.fd,FIONBIO,&on)) goto fail;
#else
    if (fcntl(net.fd,F_SETFL,O_NONBLOCK)<0) goto fail;
#endif
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(port);
    net.host=!ip;
    if (net.host) {
        if (bind(net.fd,(struct sockaddr *)&addr,sizeof addr)) goto fail;
        net.room.mask=1;
        pvp_configure(1,1,PVP_MAX);
        pvp_rules(0,PVP_ALL,0,0);
    } else {
        if (inet_pton(AF_INET,ip,&addr.sin_addr)!=1) goto fail;
        net.link[0]=(Peer){.addr=addr,.last=now,.client_id=SDL_rand_bits()|1};
    }
    return 1;
fail:
    pvp_disconnect();
    return 0;
}

static int can_configure(void)
{
    if (!net.host || net.room.started || net.room.mask!=1) return 0;
    for (int i=1;i<PVP_MAX;i++) if (net.link[i].client_id) return 0;
    return 1;
}

int pvp_set_name(const char *name)
{
    if (!net.active || !pvp_valid_name(name) ||
        (net.host ? !can_configure() : net.link[0].sent!=0)) return 0;
    SDL_zeroa(net.name);
    SDL_strlcpy(net.name,name,sizeof net.name);
    if (net.host) memcpy(net.room.names[0],net.name,sizeof net.name);
    return 1;
}

void pvp_configure(int mode,int mission,int capacity)
{
    if (!can_configure()) return;
    net.room.mode=SDL_clamp(mode,PVP_DUEL,PVP_LAST_MODE);
    net.room.host_hog=net.room.fixed_hog=0;
    net.room.mission=SDL_clamp(mission,0,47);
    net.capacity=SDL_clamp(capacity,2,PVP_MAX);
}

void pvp_rules(unsigned map,unsigned allowed,int outfit,unsigned fixed)
{
    if (!can_configure()) return;
    if (net.room.mode==PVP_FACTIONS) {
        pvp_faction_rules(map,allowed,outfit,0,fixed,0);
        return;
    }
    if (outfit) fixed=0;
    else if (!fixed) fixed=pvp_default_kit(allowed);
    if (!valid_rules(net.room.mode,map,allowed,outfit,fixed)) return;
    net.room.map=map;
    net.room.allowed=allowed;
    net.room.outfit=outfit;
    net.room.fixed=fixed;
    net.room.players[0].kit=net.room.players[0].ready=0;
}

int pvp_faction_rules(unsigned map,unsigned allowed,int outfit,unsigned host_hog,
                      unsigned centauri,unsigned hog)
{
    if (!can_configure() || net.room.mode!=PVP_FACTIONS) return 0;
    PvpRoom next=net.room;
    next.map=map;
    next.allowed=allowed;
    next.outfit=outfit;
    next.host_hog=host_hog;
    next.fixed=outfit ? 0 : centauri ? centauri : pvp_side_default(allowed,0);
    next.fixed_hog=outfit ? 0 : hog ? hog : pvp_side_default(allowed,1);
    if (!room_rules(&next)) return 0;
    next.players[0].kit=next.players[0].ready=0;
    net.room=next;
    return 1;
}

static void new_round(void)
{
    net.world_size=0;
    SDL_zeroa(net.cars);
    SDL_zeroa(net.motion);
    SDL_zeroa(net.car_seen);
    SDL_zero(net.want);
    SDL_zeroa(net.answer);
    SDL_zeroa(net.ram);
    SDL_zeroa(net.shown);
    SDL_zeroa(net.car_received);
    net.car_sent=0;
    net.car_next=0;
    net.rx.head=net.rx.tail=0;
    for (int i=0;i<PVP_MAX;i++) {
        Peer *p=net.link+i;
        p->next=0;
        p->ack=p->offered=p->tx.head=p->tx.tail=0;
    }
}

void pvp_start(unsigned round)
{
    if (!net.host || round<=net.room.round || round>1000000) return;
    if (!(net.room.mask&~1u) || !room_rules(&net.room)) return;
    if (net.room.mode==PVP_FACTIONS && !pvp_both_sides(net.room.mask)) return;
    for (int i=0;i<PVP_MAX;i++) if (net.room.mask&(1u<<i)) {
        const PvpState *s=net.room.players+i;
        if (!s->ready || !valid_equipment(&net.room,i,s)) return;
    }
    net.room.started=1;
    net.room.round=round;
    new_round();
    for (int i=1;i<PVP_MAX;i++) {
        Peer *p=net.link+i;
        if (connected(i)) send_state(p,NULL);
        else if (p->client_id) { control(p,LEAVE); SDL_zero(*p); }
    }
}

void pvp_score(int index,unsigned score)
{
    if (!net.host || (unsigned)index>=PVP_MAX || !(net.room.mask&(1u<<index)) || score>1000000) return;
    net.room.players[index].score=score;
}

static void set_player(int id,const PvpState *state)
{
    unsigned score=net.room.players[id].score;
    net.room.players[id]=*state;
    net.room.players[id].score=score;
}

static int same_address(const struct sockaddr_in *a,const struct sockaddr_in *b)
{
    return a->sin_addr.s_addr==b->sin_addr.s_addr && a->sin_port==b->sin_port;
}

static void remove_peer(int id)
{
    net.room.mask&=~(1u<<id);
    SDL_zero(net.room.players[id]);
    SDL_zero(net.cars[id]);
    SDL_zero(net.motion[id]);
    SDL_zero(net.answer[id]);
    SDL_zero(net.ram[id]);
    release_invalid_seats();
    SDL_zeroa(net.room.names[id]);
    SDL_zero(net.link[id]);
}

/* Reserve a slot, but do not advertise it until the guest has echoed
 * both session IDs with a valid state from the same address and port. */
static void admit(const struct sockaddr_in *from,const uint32_t *w,uint64_t now)
{
    int slot=0;
    for (int i=1;i<net.capacity;i++) {
        Peer *p=net.link+i;
        if (p->client_id && same_address(&p->addr,from)) return;
        if (!p->client_id && !slot) slot=i;
    }
    Peer candidate={.addr=*from,.client_id=w[CLIENT_ID],.received=w[SERIAL],.last=now};
    if (net.room.started || !slot) {
        control(&candidate,LEAVE);
        return;
    }
    candidate.host_id=SDL_rand_bits()|1;
    candidate.slot=slot;
    net.link[slot]=candidate;
}

static int valid_room(const PvpRoom *room,const Peer *p)
{
    if (room->me!=p->slot || !(room->mask&1) || !(room->mask&(1u<<room->me)) ||
        room->mask>>PVP_MAX || room->mode<PVP_DUEL || room->mode>PVP_LAST_MODE || room->mission>47 ||
        room->round>1000000 || room->started!=(room->round!=0)) return 0;
    if (!room_rules(room)) return 0;
    if (net.room.mask && (net.room.mode!=room->mode || net.room.mission!=room->mission ||
        net.room.map!=room->map || net.room.allowed!=room->allowed || net.room.outfit!=room->outfit ||
        net.room.fixed!=room->fixed || net.room.host_hog!=room->host_hog ||
        net.room.fixed_hog!=room->fixed_hog)) return 0;
    if (net.room.started && (room->mask&~net.room.mask)) return 0;
    for (int i=0;i<PVP_MAX;i++) {
        const PvpState *s=room->players+i;
        if (!valid_state(s) || !pvp_valid_name(room->names[i])) return 0;
        if (room->mask&(1u<<i)) {
            if (!valid_equipment(room,i,s)) return 0;
            if (net.roster_locked && SDL_strcmp(room->names[i],net.room.names[i])) return 0;
        } else if (s->kit || s->ready || room->names[i][0]) return 0;
    }
    return 1;
}

/* Validate a complete datagram before committing any state or ACK.
 * New rounds restart the shot streams. Life changes keep sequence numbers
 * but discard unplayed shots and retransmissions from the expired life. */
static int snapshot(Peer *p,const uint32_t *w)
{
    PvpRoom room;
    PvpState state;
    PvpShot shots[BATCH];
    int advance=w[ROUND]>net.room.round;
    if (w[ROUND]<net.room.round || (net.host && advance) ||
        w[COUNT]>BATCH || (w[LIVE]>>w[COUNT]) || (!w[ROUND] && w[COUNT])) return 0;
    uint32_t skip=(advance ? 0 : p->ack)-w[FIRST];
    if (skip>w[COUNT] || (advance ? w[ACK]!=0 : w[ACK]-p->tx.head>p->offered-p->tx.head)) return 0;
    const char *name=(const char *)(w+UPDATE_WORDS-NAME_WORDS);
    int roster=name_words(ROOM,w[COUNT])!=0;
    if (net.host) {
        memcpy(&state,w+BODY,sizeof state);
        if (!pvp_valid_name(name) ||
            (connected(p->slot) && SDL_strcmp(name,net.room.names[p->slot])) ||
            !valid_state(&state) || !valid_equipment(&net.room,p->slot,&state) ||
            (p->round==w[ROUND] && state.epoch<net.room.players[p->slot].epoch)) return 0;
    } else {
        memcpy(&room,w+BODY,ROOM_WORDS*4);
        if (roster) memcpy(room.names,w+WORDS-ROSTER_WORDS,sizeof room.names);
        else {
            memcpy(room.names,net.room.names,sizeof room.names);
            for (int i=0;i<PVP_MAX;i++) if (!(room.mask&(1u<<i))) SDL_zeroa(room.names[i]);
        }
        if (room.round!=w[ROUND] || !valid_room(&room,p)) return 0;
        if (SDL_strcmp(room.names[p->slot],net.name)) return 0;
    }
    int base=net.host ? BODY+STATE_WORDS : BODY+ROOM_WORDS;
    for (uint32_t i=0;i<w[COUNT];i++) if (w[LIVE]&(1u<<i)) {
        PvpShot *s=shots+i;
        memcpy(s,w+base+i*SHOT_WORDS,sizeof *s);
        if (!valid_shot(s) || (net.host ? s->owner!=p->slot : s->owner==p->slot)) return 0;
    }
    if (advance) new_round();
    if (net.host) {
        net.room.mask|=1u<<p->slot;
        SDL_strlcpy(net.room.names[p->slot],name,PVP_NAME_BYTES);
        set_player(p->slot,&state);
    } else {
        net.room=room;
        if (room.started && roster) net.roster_locked=1;
    }
    p->round=w[ROUND];
    p->tx.head=w[ACK];
    for (uint32_t i=skip;i<w[COUNT];i++) {
        if ((w[LIVE]&(1u<<i)) && current(shots+i) && !enqueue(shots+i,0)) break;
        p->ack++;
    }
    return 1;
}

static int receive(uint64_t now)
{
    /* Bound the amount of work per frame, including unrelated traffic. */
    for (int i=0;i<128;i++) {
        struct sockaddr_in from;
        AddrLen size=sizeof from;
        uint32_t w[WORDS+1];
        int n=recvfrom(net.fd,(char *)w,sizeof w,0,(struct sockaddr *)&from,&size);
        if (n<0) break;
        if (n<HEADER*4 || n>WORDS*4) continue;
        for (int j=0;j<HEADER;j++) w[j]=ntohl(w[j]);
        if (w[TAG]!=MAGIC || !w[CLIENT_ID] || w[SLOT]>=PVP_MAX) continue;
        if (net.host && w[TYPE]==HELLO && n==HEADER*4 && !w[HOST_ID] && !w[SLOT]) {
            admit(&from,w,now);
            continue;
        }
        int id=net.host ? w[SLOT] : 0;
        Peer *p=net.link+id;
        if (w[CLIENT_ID]!=p->client_id || !same_address(&from,&p->addr)) continue;
        if (!net.host && !p->host_id && n==HEADER*4) {
            if (w[TYPE]==LEAVE) return PVP_LEFT_GAME;
            if (w[TYPE]==ACCEPT && w[SLOT] && w[HOST_ID] && !w[ROUND]) {
                p->host_id=w[HOST_ID];
                p->slot=w[SLOT];
                p->received=w[SERIAL];
                p->next=0;
            }
            continue;
        }
        if (!p->host_id || w[HOST_ID]!=p->host_id || w[SLOT]!=p->slot) continue;
        if (w[TYPE]==CARS) {
            receive_cars(id,w,n,now);
            continue;
        }
        if (w[TYPE]==WORLD) {
            int bytes=n-HEADER*4;
            if (!net.host && net.room.mask && bytes>0 && bytes<=WORLD_BYTES &&
                w[ROUND]==net.room.round && (int32_t)(w[SERIAL]-net.world_seq)>0) {
                net.world_seq=w[SERIAL];
                net.world_size=bytes;
                memcpy(net.world,w+HEADER,bytes);
            }
            continue;
        }
        if ((int32_t)(w[SERIAL]-p->received)<=0) continue;
        if (w[TYPE]==LEAVE && n==HEADER*4) {
            if (!net.host) return PVP_LEFT_GAME;
            remove_peer(id);
            continue;
        }
        if (net.host ? (w[TYPE]!=UPDATE || n!=UPDATE_WORDS*4) :
                       (w[TYPE]!=ROOM || n!=WORDS*4)) continue;
        for (int j=HEADER;j<BODY;j++) w[j]=ntohl(w[j]);
        int end=n/4-name_words(w[TYPE],w[COUNT]);
        for (int j=BODY;j<end;j++) w[j]=ntohl(w[j]);
        int joined=connected(id);
        if (!snapshot(p,w)) continue;
        if (!joined) p->next=0;
        p->last=now;
        p->received=w[SERIAL];
    }
    return 0;
}

int pvp_exchange(const PvpState *local,PvpRoom *room,uint64_t now)
{
    if (!net.active || !local || !room) return PVP_LOST;
    uint32_t round=net.room.round;
    int status=receive(now);
    if (status<0) return status;
    /* The guest sampled local before it learned of the new round.
     * Wait one frame for its respawn before transmitting a new epoch. */
    if (!net.host && net.room.round!=round) {
        *room=net.room;
        return PVP_CONNECTED;
    }
    /* Confirm the slot with no kit before the first room snapshot. A
     * previous session's selection cannot prevent learning new rules. */
    const PvpState joining={0};
    if (!net.room.mask) local=&joining;
    int valid=valid_state(local) && valid_equipment(&net.room,net.room.me,local);
    if (net.room.mask && valid) set_player(net.room.me,local);
    for (int i=0;i<PVP_MAX;i++) {
        Peer *p=net.link+i;
        if (!p->client_id) continue;
        int joined=connected(i);
        if (now-p->last>(joined ? 5000 : net.host ? 3000 : 12000)) {
            if (!net.host) return PVP_LOST;
            remove_peer(i);
        }
    }
    for (int i=0;i<PVP_MAX;i++) {
        Peer *p=net.link+i;
        if (!p->client_id || now<p->next) continue;
        if (!p->host_id) control(p,HELLO);
        else if (net.host && !connected(i)) control(p,ACCEPT);
        else if (net.host || valid) send_state(p,local);
        p->next=now+(connected(i) ? 12 : 150);
    }
    *room=net.room;
    return (room->mask&~1u) ? PVP_CONNECTED : PVP_WAITING;
}
