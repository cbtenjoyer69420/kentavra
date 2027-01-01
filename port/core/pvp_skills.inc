/* Co-op U requests ride in the pilot state. Only the host starts timers,
 * checks proximity, spends charges and changes campaign objectives. */
#include "pvp_roles.h"
#include "pvp_demo.inc"
#include "pvp_electronics.inc"
#include <SDL3/SDL_stdinc.h>

/* The two specialist seats are filled in join-slot order. Recurring world
 * updates carry cumulative repairs so packet loss cannot duplicate a charge. */
typedef struct {
    uint16_t fixes[PVP_MAX];  /* life within round and repair count */
    uint8_t pilot[2], charges, shock;
    char hint[2][44];
} SkillState;
static SkillState skills;
static struct {
    uint64_t due, hide;
    unsigned epoch;
    int role, target;
    uint8_t serial;
    char text[44];
} job[PVP_MAX];
static char skill_prompt[64];
static unsigned seen_fixes;
static uint64_t repair_notice;
enum { DAMAGED=1u<<29, REPAIR_SUIT=PVP_MAX };

static void reset_skills(void)
{
    memset(&skills,0,sizeof skills);
    memset(job,0,sizeof job);
    skills.charges=5;
    skill_prompt[0]=0;
    repair_notice=seen_fixes=0;
    coop_demo_reset();
    coop_electronics_reset();
}

/* The lower 16 bits of aux carry the host's end-of-round result. The
 * request serial, locked pilot + 1 and damage flag occupy the upper bits. */
unsigned pvp_coop_input(unsigned prev,int press,int target)
{
    unsigned state=prev & ~DAMAGED;
    if (press)
        state=((((prev>>16)+1)&255u)<<16) | ((unsigned)(target+1)<<24);
    uchar *sys=(uchar *)game_pba[game_player_slot].f09c;
    if (sys) for (int i=1;i<8;i++)
        if (*(ushort *)(sys+i*5+3)<*(ushort *)(sys+i*5+1)) state|=DAMAGED;
    return state;
}

const char *pvp_coop_prompt(void) { return skill_prompt; }

static int in_repair_range(const PvpState *a,const PvpState *b)
{
    int64_t dx=(int64_t)a->x-b->x, dy=(int64_t)a->y-b->y;
    return dx*dx + dy*dy <= (int64_t)(48<<16)*(48<<16);
}

static const char *repair(const PvpRoom *r,const short *actors,int i,int commit)
{
    const PvpState *pilot=r->players+i;
    if (!skills.charges) return "No repair charges left";
    if (!commit) {
        int target=(int)((pilot->aux>>24)&31)-1;
        if (target<0 && !coop_repair_objective(actors[i],0)) target=REPAIR_SUIT;
        else if (target<0) {
            /* Lock a teammate to select them. Without a lock, help a
             * damaged nearby pilot, falling back to your own suit. */
            target=i;
            for (int k=0;k<PVP_MAX;k++) {
                const PvpState *s=r->players+k;
                if (k!=i && (r->mask&(1u<<k)) && !s->dead &&
                    (s->aux&DAMAGED) && in_repair_range(pilot,s)) { target=k; break; }
            }
        } else if (target>=PVP_MAX) return "Invalid repair target";
        job[i].target=target;
    }
    int target=job[i].target;
    if (target==REPAIR_SUIT) {
        const char *err=coop_repair_objective(actors[i],commit);
        if (err) return err;
    } else {
        const PvpState *s=r->players+target;
        if (!(r->mask&(1u<<target)) || s->dead) return "Pilot unavailable";
        if (!in_repair_range(pilot,s)) return "Move within 48 m of your teammate";
        if (!(s->aux&DAMAGED)) return pvp_mission==5 ?
            "Move within 48 m of the disabled suit" : "No damaged systems in range";
        if (commit) {
            unsigned life=(s->epoch%1000)*8, last=skills.fixes[target];
            skills.fixes[target]=(last&~7u)==life ? last+1 : life+1;
        }
    }
    if (commit) skills.charges--;
    return NULL;
}

static void host_skills(uint64_t now,const PvpRoom *r,const short *actors)
{
    coop_demo_tick(now);
    int seat=0;
    memset(skills.pilot,0,sizeof skills.pilot);
    for (int i=0;i<PVP_MAX;i++) {
        const PvpState *s=r->players+i;
        int role=pvp_role(pvp_mission,r->mask,i);
        uint8_t serial=s->aux>>16;
        int press=serial!=job[i].serial;
        job[i].serial=serial;
        if (!role || s->dead || !actors[i] || job[i].epoch!=s->epoch || job[i].role!=role) {
            job[i].due=job[i].hide=0;
            job[i].epoch=s->epoch;
            job[i].role=role;
            press=0;
        }
        if (!role || seat>=2) continue;
        skills.pilot[seat]=i+1;
        char *out=skills.hint[seat++];
        out[0]=0;
        if (s->dead || !actors[i]) continue;
        int commit=job[i].due && now>=job[i].due;
        if (commit || (press && !job[i].due)) {
            const char *err=role==PVP_REPAIR ? repair(r,actors,i,commit) :
                role==PVP_ELECTRONICS ? coop_electronics_action(actors[i],i,commit) :
                                        coop_demo_action(actors[i],i,commit);
            if (coop_shock_pending) { skills.shock=i+1; coop_shock_pending=0; }
            if (!commit && !err) job[i].due=now+3000;
            else {
                job[i].due=0;
                job[i].hide=now+3500;
                const char *msg=err ? err : role==PVP_REPAIR ? "Repair complete" :
                    role==PVP_ELECTRONICS ? "Electronics complete" :
                    pvp_mission==30 ? "Aircraft launched" :
                    pvp_mission==31 ? "Fuel dome armed" : "Charge armed    Clear area in 5 sec";
                SDL_snprintf(job[i].text,sizeof job[i].text,"%s",msg);
                port_log("Co-op: P%d %s - %s\n",i+1,pvp_role_name(role),msg);
            }
        }
        if (job[i].due)
            SDL_snprintf(out,sizeof skills.hint[0],"%s    Stay in range    %d",pvp_role_name(role),
                     (int)((job[i].due-now+999)/1000));
        else if (now<job[i].hide)
            SDL_snprintf(out,sizeof skills.hint[0],"%s",job[i].text);
    }
}

static void local_skills(uint64_t now,const PvpRoom *r)
{
    unsigned me=r->me, role=pvp_role(pvp_mission,r->mask,me);
    const PvpState *s=r->players+me;
    if (skills.shock==me+1) coop_electronics_shock();
    unsigned count=skills.fixes[me];
    if ((count>>3)==s->epoch%1000 && (count&7)<=5 && count>seen_fixes) {
        unsigned n=(count&7)-((seen_fixes>>3)==(count>>3) ? seen_fixes&7 : 0);
        seen_fixes=count;
        uchar *sys=(uchar *)game_pba[game_player_slot].f09c;
        if (!s->dead && sys && n) {
            /* Same 30% system repair as mfd_26FF38. Leave pilot HP alone. */
            for (int j=1;j<8;j++) {
                uchar *p=sys+j*5;
                unsigned max=*(ushort *)(p+1), v=*(ushort *)(p+3)+n*(max*30/100);
                *(ushort *)(p+3)=v<max ? v : max;
            }
            objdmg_hit_flag=1;
            repair_notice=now+2500;
            port_log("Co-op: P%u repaired %u time(s)\n",me+1,n);
        }
    }
    skill_prompt[0]=0;
    if (now<repair_notice) {
        SDL_snprintf(skill_prompt,sizeof skill_prompt,"Suit systems repaired");
        return;
    }
    for (int j=0;j<2;j++) if (skills.pilot[j]==me+1 && skills.hint[j][0]) {
        unsigned k=0;
        while (k<sizeof skills.hint[j] && skills.hint[j][k]>=32 && skills.hint[j][k]<127) {
            skill_prompt[k]=skills.hint[j][k];
            k++;
        }
        skill_prompt[k]=0;
        return;
    }
    if (role==PVP_REPAIR)
        SDL_snprintf(skill_prompt,sizeof skill_prompt,"Repair   %u left   [U] Repair nearby suit",skills.charges);
    else if (role==PVP_ELECTRONICS)
        SDL_snprintf(skill_prompt,sizeof skill_prompt,"Electronics   [U] Use within 48 m");
    else if (role==PVP_DEMO || role==PVP_FLIGHT)
        SDL_snprintf(skill_prompt,sizeof skill_prompt,"%s",pvp_mission==30 ?
            "Pilot   [U] Launch repaired aircraft" : "Demolitions   [U] Plant within 48 m");
}
